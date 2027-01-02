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

/** Looks for its box whether somebody can still see it. Belongs to the box. */
class Sight final : public QObject
{
public:
    Sight(QWidget& page, QWidget& box, std::function<bool()> stays, std::function<void()> end)
        : QObject(&box), m_page(page), m_box(box), m_home(page.window()), m_stays(std::move(stays)), m_end(std::move(end))
    {
        for (QWidget* one = &page; one; one = one->parentWidget()) { one->installEventFilter(this); }
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        switch (event->type())
        {
        case QEvent::Hide:
        case QEvent::EnabledChange:
        case QEvent::ParentChange:
        case QEvent::WindowStateChange:
        case QEvent::DynamicPropertyChange:                 // DockStage::MakesWay: folded behind a film, the dock does not come back.
            // Later: a page also changes its place without going, and comes back within the same turn.
            QMetaObject::invokeMethod(this, &Sight::look, Qt::QueuedConnection);
            break;
        default: break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    void look()
    {
        // Answered already, or not on the screen yet (Sheet::setVisible()): then it comes up where the page is by that time.
        if (m_box.isHidden()) { m_home = m_page.window(); }
        else if (m_page.window() != m_home || !m_stays()) { m_end(); }
    }

    const QWidget& m_page;
    const QWidget& m_box;
    QPointer<QWidget> m_home;                               ///< The dock's window goes before the next one is made, which can get its address.
    const std::function<bool()> m_stays;
    const std::function<void()> m_end;
};

} // namespace

bool isInFront(const QWidget& page, const QWidget* fullScreen)
{
    // The window an app is shown in holds its page, and lets go of it when another app comes to the front. Until that has drawn, this one may
    // still be seen, but it is disabled.
    const QWidget* const host = page.parentWidget();
    const QWidget& place = fullScreen ? *fullScreen : host ? *host : page;
    return page.isEnabled() && place.isVisible() && !place.window()->isMinimized();
}

void watchSight(QWidget& page, QWidget& box, std::function<bool()> stays, std::function<void()> end)
{
    new Sight(page, box, std::move(stays), std::move(end)); // Its child.
}

PageMessages::PageMessages(Page page, std::function<qint64()> clock) : m_page(std::move(page)), m_clock(std::move(clock)) {}

PageMessages::~PageMessages()
{
    withdraw();
}

void PageMessages::documentChanged()
{
    m_own.muted = false;
    m_strangers.muted = false;
    m_appNavigates.reset();
    m_hasAgreed = false;
}

void PageMessages::appNavigates(bool again)
{
    m_appNavigates = m_clock();
    m_isAgain = again;
    m_hasAgreed = m_hasAgreed && again;
}

/** A few boxes in a row are fine. Whoever goes on gets silence until the page has loaded something else. */
bool PageMessages::Asker::mayShow(qint64 now)
{
    muted = muted || !shown.take(QString(), now);
    return !muted;
}

/**
 * A page nobody looks at gets no box: it would lie over another app and look like that app's. One box at a time: other frames
 * may ask as well.
 */
std::optional<bool> PageMessages::decide(const Message& message)
{
    const bool canAsk = !m_box && m_page.isInFront();
    const bool isOwn = isOwnOrigin(message.origin);
    Asker& asker = isOwn ? m_own : m_strangers;
    if (message.kind != Kind::Leave)
    {
        if (!canAsk || !asker.mayShow(m_clock())) { return false; }
        return std::nullopt;
    }
    const bool byApp = m_appNavigates && m_clock() - *m_appNavigates < AppNavigationMs;
    if (isOwn) { m_appNavigates.reset(); }                  // A stranger leaves it to the page that it was meant for.
    if (!canAsk || (byApp && m_isAgain && m_hasAgreed)) { return byApp; }
    // Let go, for "stay" would hold the app: a link in it does nothing as long as a frame objects.
    if (!isOwn && !asker.mayShow(m_clock())) { return true; }
    // Never silent for good, or the next click on a link would do nothing for ever. The app's own way out always asks.
    if (isOwn && !byApp && !m_leaves.take(QString(), m_clock())) { return false; }
    return std::nullopt;
}

void PageMessages::ask(const Message& message, std::function<void(const Answer&)> reply)
{
    if (const std::optional<bool> decided = decide(message))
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
    QObject::connect(box, &Box::finished, box, [this, box, isLeave = message.kind == Kind::Leave](int button)
    {
        box->disconnect(box);                               // By the time it is destroyed another one may be open.
        if (isLeave) { m_hasAgreed = button == 1; }
        const auto* const field = qobject_cast<const TextBox*>(box);
        settle({ button == 1, button == 1 && field ? field->value() : QString() });
    });
    // One that goes down with the window it belongs to does not say that it has finished.
    QObject::connect(box, &QObject::destroyed, box, [this] { settle({}); });
    watchSight(*m_page.widget(), *box, m_page.isInFront, [this] { withdraw(); });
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
        return new Box(m_page.name, u"Leave this page?"_s,
                       u"%1 says that you have changes there that may not be saved."_s.arg(isOwnOrigin(message.origin) ? m_page.name : speaker(message.origin)),
                       { u"Stay"_s, u"Leave"_s }, parent);
    }
    return new Box(m_page.name, u"%1 says:"_s.arg(speaker(message.origin)), text, { u"OK"_s }, parent);
}

} // namespace hub
