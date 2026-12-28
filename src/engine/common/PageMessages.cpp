/**
 * @file PageMessages.cpp
 * @brief See PageMessages.h.
 */
#include "engine/common/PageMessages.h"

#include "boxes/Box.h"
#include "core/UrlPolicy.h"

#include <QEvent>

#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Tells when a page may have gone out of sight, for as long as its box is open. Belongs to the box. */
class Sight final : public QObject
{
public:
    Sight(QWidget& page, QWidget& box, std::function<void()> look) : QObject(&box), m_box(box), m_look(std::move(look))
    {
        for (QWidget* one = &page; one; one = one->parentWidget()) { one->installEventFilter(this); }
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        switch (event->type())
        {
        case QEvent::Hide:
        case QEvent::ParentChange:
        case QEvent::WindowStateChange:
            // Later: a page also changes its place without going, and comes back within the same turn.
            QMetaObject::invokeMethod(this, [this] { if (!m_box.isHidden()) { m_look(); } }, Qt::QueuedConnection);
            break;
        default: break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    const QWidget& m_box;
    const std::function<void()> m_look;
};

} // namespace

bool isInFront(const QWidget& page, const QWidget* fullScreen)
{
    // The window an app is shown in holds its page, and lets go of it when another app comes to the front.
    const QWidget* const host = page.parentWidget();
    const QWidget& place = fullScreen ? *fullScreen : host ? *host : page;
    return place.isVisible() && !place.window()->isMinimized();
}

PageMessages::PageMessages(Page page, std::function<qint64()> clock) : m_page(std::move(page)), m_clock(std::move(clock)) {}

PageMessages::~PageMessages()
{
    withdraw();
}

void PageMessages::documentChanged()
{
    m_muted = false;
    m_appNavigates.reset();
}

void PageMessages::appNavigates()
{
    m_appNavigates = m_clock();
}

/**
 * A page may show a few boxes in a row. One that goes on gets silence until it has loaded something else. A page nobody looks
 * at gets none: its box would lie over another app and look like that app's. One box at a time: other frames may ask as well.
 */
std::optional<bool> PageMessages::decide(Kind kind)
{
    const bool canAsk = !m_box && m_page.isInFront();
    if (kind == Kind::Leave)
    {
        const std::optional<qint64> since = std::exchange(m_appNavigates, std::nullopt);
        const bool byApp = since && m_clock() - *since < AppNavigationMs;
        if (!canAsk) { return byApp; }
        // Never silent for good, or the next click on a link would do nothing for ever. The app's own way out always asks.
        if (!byApp && !m_leaves.take(QString(), m_clock())) { return false; }
        return std::nullopt;
    }
    if (m_muted || !canAsk) { return false; }
    m_muted = !m_messages.take(QString(), m_clock());
    if (m_muted) { return false; }
    return std::nullopt;
}

void PageMessages::ask(const Message& message, std::function<void(const Answer&)> reply)
{
    if (const std::optional<bool> decided = decide(message.kind))
    {
        reply({ *decided, {} });
        return;
    }

    m_page.leaveFullScreen();
    Box* const box = makeBox(message);
    m_box = box;
    ++m_changes;
    m_reply = std::move(reply);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setAskedByPage();
    box->setWindowModality(m_page.modality);
    QObject::connect(box, &Box::finished, box, [this, box](int button)
    {
        box->disconnect(box);                               // By the time it is destroyed another one may be open.
        const auto* const field = qobject_cast<const TextBox*>(box);
        settle({ button == 1, button == 1 && field ? field->value() : QString() });
    });
    // One that goes down with the window it belongs to does not say that it has finished.
    QObject::connect(box, &QObject::destroyed, box, [this] { settle({}); });
    new Sight(*m_page.widget(), *box, [this] { if (!m_page.isInFront()) { withdraw(); } }); // Its child.
    box->show();
    box->raise();
}

void PageMessages::withdraw()
{
    Box* const box = m_box;
    if (!box) { return; }
    box->disconnect(box);                                   // Neither of its signals is an answer any more.
    box->hide();
    box->deleteLater();
    settle({});
}

void PageMessages::settle(const Answer& answer)
{
    m_box.clear();
    ++m_changes;
    // Last: whoever gets the answer may let the page go, and this object with it.
    if (const auto reply = std::exchange(m_reply, nullptr)) { reply(answer); }
}

bool PageMessages::isOwnOrigin(const QUrl& origin) const
{
    const QString site = url::originOf(origin);
    return !site.isEmpty() && site == url::originOf(m_page.url());
}

/** First line of a box. A foreign frame, often an advert, must not pass for the app the user is signed in to. */
QString PageMessages::speaker(const QUrl& origin) const
{
    const QString site = url::originOf(origin);
    if (isOwnOrigin(origin)) { return u"%1 (%2)"_s.arg(m_page.name, site); }
    return site.isEmpty() ? u"A page inside %1"_s.arg(m_page.name) : u"%1, a page inside %2,"_s.arg(site, m_page.name);
}

Box* PageMessages::makeBox(const Message& message) const
{
    QWidget* const parent = m_page.widget();
    const QString text = message.text.left(MaxLength);
    switch (message.kind)
    {
    case Kind::Alert:
        break;
    case Kind::Confirm:
    {
        auto* box = new Box(m_page.name, u"%1 asks:"_s.arg(speaker(message.origin)), text, { u"Cancel"_s, u"OK"_s }, parent);
        box->setDefault(1);
        return box;
    }
    case Kind::Prompt:
    {
        if (!isOwnOrigin(message.origin))
        {
            // What is typed goes to whoever asks, and "Session expired. Password:" is easily asked.
            return new Box(m_page.name, u"%1 asked you to type something."_s.arg(speaker(message.origin)),
                           u"Comms Hub refused, because the answer might not go to %1."_s.arg(m_page.name), { u"OK"_s }, parent);
        }
        auto* box = new TextBox(m_page.name, u"%1 asks:"_s.arg(speaker(message.origin)), text, message.suggestion.left(MaxLength),
                                { u"Cancel"_s, u"OK"_s }, parent);
        box->setDefault(1);
        return box;
    }
    case Kind::Leave:
        // The words are ours, as in every browser. Enter stays: what was typed is the thing that cannot be had back.
        return new Box(m_page.name, u"Leave this page?"_s, u"%1 says that you have changes there that may not be saved."_s.arg(m_page.name),
                       { u"Stay"_s, u"Leave"_s }, parent);
    }
    return new Box(m_page.name, u"%1 says:"_s.arg(speaker(message.origin)), text, { u"OK"_s }, parent);
}

} // namespace hub
