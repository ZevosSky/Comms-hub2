/**
 * @file PageFrame.cpp
 * @brief See PageFrame.h. The page is resized once for each change, however long the movement takes: a resize makes a
 *        page lay itself out again, a move costs next to nothing.
 */
#include "ui/window/PageFrame.h"

#include "core/Geometry.h"
#include "platform/FirstGround.h"
#include "platform/NativePage.h"
#include "ui/Format.h"

#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>

#include <algorithm>
#include <utility>

namespace hub
{

// ---- Page area

constexpr int LeavingMs = 600; ///< More than enough for the last picture of a page.
constexpr int PatienceMs = 500; ///< For the first one of the next. After that it is seen without, or a page that hangs would look like the one before it.

PageArea::PageArea(HubActions& actions, const QString& emptyTitle, QWidget* parent)
    : QWidget(parent), m_actions(actions), m_emptyTitle(emptyTitle), m_wings(new QWidget(this))
{
    m_wings->hide();
    setFocusPolicy(Qt::ClickFocus);                         // Not a Tab stop, but the place the focus rests while there is no page.
    m_letGo.setSingleShot(true);
    connect(&m_letGo, &QTimer::timeout, this, &PageArea::letGo);
    m_patience.setSingleShot(true);
    connect(&m_patience, &QTimer::timeout, this, [this]
    {
        layGround(*this, theme::colours().group);
        uncover();
    });
    refresh();
}

/**
 * The words that stood for a page fade away over it. An engine's widget is black until it has drawn for the first time, and
 * this lies over that. A picture, so nothing in it can be pressed: clicks and keys are the page's from the start.
 */
class PageArea::Parting : public QWidget
{
public:
    Parting(const QPixmap& words, QWidget* parent) : QWidget(parent), m_words(words), m_way(new Tween(this, [this](double) { update(); }))
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(parent->rect());
        m_way->jump(1);
        show();
        m_way->go(0, theme::current().motion().move, QEasingCurve::InExpo, [this] { hide(); m_words = {}; });
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setOpacity(m_way->value());
        painter.drawPixmap(0, 0, m_words);
    }

private:
    QPixmap m_words;
    Tween* m_way;                                           // A child.
};

PageArea::~PageArea()
{
    releasePage();
    uncover();
    letGo();
}

/** Only between two pages with windows of their own, and only where somebody sees them. */
bool PageArea::coversNext(const QWidget* next) const
{
    return !m_before && isVisible() && qobject_cast<const NativePage*>(next)
        && qobject_cast<const NativePage*>(m_page) && m_page->parentWidget() == this && m_page->isVisible();
}

/** The page before goes for good. */
void PageArea::uncover()
{
    m_patience.stop();
    const QPointer<QWidget> before = std::exchange(m_before, nullptr);
    if (!before || before->parentWidget() != this) { return; }
    before->hide();                                         // While it is disabled: no click is its own until it has gone.
    before->setEnabled(true);
    before->setParent(nullptr);
}

void PageArea::releasePage()
{
    // Also of one that is elsewhere by now: when it goes, this must not forget the page that is here then.
    if (m_page) { disconnect(m_page, nullptr, this, nullptr); }
    // Another window may already have taken the page; then it is no longer ours to touch.
    if (m_page && m_page->parentWidget() == this)
    {
        hidePage();
        if (m_page && isVisible() && !m_page->testAttribute(Qt::WA_NativeWindow))
        {
            // The engine still has to get rid of the last picture, and Qt can take one only from a widget in a window.
            m_page->setParent(m_wings);
            m_letGo.start(LeavingMs);
        }
        else if (m_page) { m_page->setParent(nullptr); }
    }
    m_page.clear();
}

void PageArea::letGo()
{
    for (QWidget* page : m_wings->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) { page->setParent(nullptr); }
}

/** The keyboard goes from the page to this widget. */
void PageArea::leavePage()
{
    // Qt would hand the focus to the next button, which then shows a focus ring and takes the user's Space key.
    const QWidget* focus = window()->focusWidget();
    const bool hadFocus = focus && (focus == m_page || m_page->isAncestorOf(focus));
    const QPointer<QWidget> page = std::exchange(m_page, nullptr); // Unknown for a moment, or focusInEvent() returns it.
    if (hadFocus) { setFocus(Qt::OtherFocusReason); }
    m_page = page;
}

void PageArea::hidePage()
{
    leavePage();
    if (m_page) { m_page->hide(); }
}

void PageArea::focusInEvent(QFocusEvent* event)
{
    if (m_page && m_page->isVisibleTo(this)) { m_page->setFocus(event->reason()); }
}

void PageArea::takePage(QWidget* page)
{
    if (page == m_page && (!page || page->parentWidget() == this)) { return; }
    const bool isBack = page && page == m_before && page->parentWidget() == this;
    if (page && page == m_before) { m_before.clear(); }     // Also from elsewhere, or uncover() would take it away again.
    if (coversNext(page) && !isBack)
    {
        disconnect(m_page, nullptr, this, nullptr);
        leavePage();
        if (m_page) { m_page->setEnabled(false); }
        m_before = m_page;
    }
    else { releasePage(); }
    m_page = page;
    if (!page) { uncover(); return; }
    if (!isBack)
    {
        page->setParent(this);                              // Which hides it.
        page->setGeometry(rect());
    }
    // The view can die on its own (a crashed renderer): fall back to the empty state, not to a hole.
    connect(page, &QObject::destroyed, this, [this]
    {
        m_page.clear();                                     // A widget says so while this still knows it.
        refresh();
    });
    const auto* const native = qobject_cast<NativePage*>(page);
    if (!native) { uncover(); return; }
    page->setEnabled(true);                                 // It may have been the page before, here or in another window.
    connect(native, &NativePage::drawn, this, &PageArea::uncover);
    if (!m_before) { m_patience.stop(); return; }
    page->lower();
    m_patience.start(PatienceMs);
}

void PageArea::showPage(QWidget* page)
{
    takePage(page);
    m_placeholder.reset();
    refresh();
}

void PageArea::showPlaceholder(const PagePlaceholder& content, QWidget* coming)
{
    takePage(coming);
    m_placeholder = content.title.isEmpty() ? std::nullopt : std::optional(content);
    refresh();
}

void PageArea::render(const HubSnapshot& snapshot)
{
    const auto shown = [](const ServiceRow& row) { return row.service.enabled; };
    const bool hasApps = std::ranges::any_of(snapshot.services, shown);
    const bool hasHidden = !std::ranges::all_of(snapshot.services, shown);
    if (hasApps == m_hasApps && hasHidden == m_hasHiddenApps) { return; }
    m_hasApps = hasApps;
    m_hasHiddenApps = hasHidden;
    refresh();
}

PagePlaceholder PageArea::content() const
{
    if (!m_hasApps)
    {
        PagePlaceholder empty;
        empty.title = m_hasHiddenApps ? QStringLiteral("All apps are hidden") : QStringLiteral("No apps yet");
        empty.body = m_hasHiddenApps ? QStringLiteral("Show one again under Apps in the settings, or add another.")
                                     : QStringLiteral("Add the sites you keep open all day.");
        empty.offer = PagePlaceholder::Offer::Add;
        return empty;
    }
    if (m_placeholder) { return *m_placeholder; }
    PagePlaceholder none;
    none.title = m_emptyTitle;
    return none;
}

void PageArea::refresh()
{
    if (m_page && m_hasApps && !m_placeholder)
    {
        const bool mine = m_page->parentWidget() == this;
        // A native window can't be covered.
        if (mine && m_state && isVisible() && !motion::reduced() && !m_page->testAttribute(Qt::WA_NativeWindow))
        {
            m_parting = std::make_unique<Parting>(m_state->grab(), this);
        }
        retire(m_state);
        if (mine)
        {
            // Nothing of ours reaches the place below such a page any more, so nothing may stand there that must not be seen again.
            if (!m_before && m_page->isHidden() && qobject_cast<const NativePage*>(m_page)) { layGround(*this, theme::colours().group); }
            m_page->show();
            if (window()->focusWidget() == this) { m_page->setFocus(Qt::OtherFocusReason); }
        }
        return;
    }
    if (m_page && m_page->parentWidget() == this && !m_page->isHidden()) { hidePage(); }
    uncover();                                              // Nothing can be painted over that one either.
    m_parting.reset();
    const PagePlaceholder next = content();
    const bool isNew = !m_state;
    if (isNew)
    {
        m_state = theme::current().createPageState(this);
        connect(m_state.get(), &PageStateView::offerTaken, this, [this]
        {
            if (m_shown.offer == PagePlaceholder::Offer::Add) { emit addRequested(); }
            else if (m_shown.offer == PagePlaceholder::Offer::StartAfresh && m_shown.service) { m_actions.startAfresh(m_shown.service->id); }
            else { m_actions.reload(false); }
        });
        connect(m_state.get(), &PageStateView::browserRequested, this, [this]
        {
            if (m_shown.service) { m_actions.openInBrowser(m_shown.service->id); }
        });
        m_state->setGeometry(rect());
    }
    const bool says = isNew || next.title != m_shown.title;
    m_shown = next;
    m_state->show();                                        // Before it has something to say, so that it can fade that in.
    m_state->render(next);
    if (says) { theme::announce(this, format::singleLine(next.title), false); }
}

void PageArea::remake()
{
    if (!m_state) { return; }
    m_state.reset();
    refresh();
}

void PageArea::resizeEvent(QResizeEvent*)
{
    for (QWidget* const page : { m_page.data(), m_before.data() })
    {
        if (page && page->parentWidget() == this) { page->setGeometry(rect()); }
    }
    if (m_state) { m_state->setGeometry(rect()); }
}

// ---- Page frame

/**
 * A corner of the frame's colour above the page, which so looks rounded for the price of four tiny pictures. It takes no
 * clicks, and at 8 px it hides less than three pixels in a corner.
 */
class PageFrame::Corner : public QWidget
{
public:
    Corner(int which, QWidget* parent) : QWidget(parent), m_which(which)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

    void place(const QRect& sheet, int radius)
    {
        const bool right = m_which & 1;
        const bool bottom = m_which & 2;
        setGeometry(right ? sheet.right() + 1 - radius : sheet.left(), bottom ? sheet.bottom() + 1 - radius : sheet.top(), radius, radius);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const bool right = m_which & 1;
        const bool bottom = m_which & 2;
        const double side = width();
        QPainterPath path;
        // Outwards a little more than there is: on a screen at 125 % an edge can lie within a pixel, which would be half painted.
        path.addRect(QRectF(rect()).adjusted(right ? 0 : -1, bottom ? 0 : -1, right ? 1 : 0, bottom ? 1 : 0));
        QPainterPath circle;
        circle.addEllipse(QPointF(right ? 0 : side, bottom ? 0 : side), side, side);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillPath(path.subtracted(circle), theme::colours().frame);
    }

private:
    int m_which;                                            ///< 1: right, 2: bottom.
};

PageFrame::PageFrame(HubActions& actions, const QString& emptyTitle, QWidget* parent)
    : QWidget(parent), m_actions(actions), m_area(new PageArea(actions, emptyTitle, this)), m_spread(new Tween(this, [this](double) { place(); }))
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    for (int which = 0; which < 4; ++which) { m_corners.append(new Corner(which, this)); }
}

void PageFrame::render(const HubSnapshot& snapshot)
{
    const ServiceRow* active = snapshot.find(snapshot.activeId);
    const bool usable = active && active->service.enabled;
    m_activeName = usable ? active->service.name : QString();
    const QString id = usable ? active->service.id : QString();
    if (id != m_activeId)
    {
        m_activeId = id;
        if (m_findOpen) { removeFind(); }                   // Another page is showing already: no highlight of ours is left.
    }
    if (m_find && m_findOpen) { m_find->setAppName(m_activeName); }
    QString elsewhere;
    if (usable && active->pageIsForeign)
    {
        // The same host without encryption is another site as well.
        const QString scheme = active->pageOrigin.scheme() == QLatin1String("https") ? QString() : QStringLiteral("http://");
        elsewhere = QStringLiteral("This page is on %1, which is not part of %2's own site.")
                        .arg(scheme + format::shortHost(active->pageOrigin), format::singleLine(m_activeName));
    }
    if (elsewhere != m_elsewhereText)
    {
        m_elsewhereText = elsewhere;
        makeElsewhere();
    }
    m_area->render(snapshot);
    place();                                                // Which kind of page it is decides about the corners.
}

void PageFrame::makeElsewhere()
{
    // Over the page and not in the panel, which may be closed: a copy of the app's sign-in page must not pass for it.
    m_elsewhere.reset();
    if (m_elsewhereText.isEmpty()) { place(); return; }
    m_elsewhere = std::make_unique<Label>(Text::Body, &Colours::bad, this);
    m_elsewhere->setObjectName(QStringLiteral("elsewhere"));
    m_elsewhere->setContentsMargins(16, 6, 16, 6);
    m_elsewhere->setPlain(m_elsewhereText);
    m_elsewhere->show();
    for (Corner* corner : std::as_const(m_corners)) { corner->raise(); }
    place();
}

void PageFrame::makeFind()
{
    m_find = theme::current().createFindBar(this);
    m_find->setAppName(m_activeName);
    connect(m_find.get(), &FindBarView::searched, this, [this](const QString& text, bool forward)
    {
        if (m_findOpen) { m_actions.find(text, forward); }  // On its way out it may still think of the word typed last.
    });
    connect(m_find.get(), &FindBarView::closed, this, &PageFrame::closeFind);
    m_find->lower();
    m_find->show();
}

bool PageFrame::openFind()
{
    if (m_activeId.isEmpty()) { return true; }
    if (m_findOpen && m_find->hasFocusInside())
    {
        closeFind();
        return false;
    }
    if (!m_findOpen)
    {
        m_find.reset();                                     // One that is still leaving.
        makeFind();
        m_findOpen = true;
        const Motion& motion = theme::current().motion();
        m_spread->go(1, motion.move, motion.out, [this] { place(); });
        place();                                            // After go(): the page takes its new size when the bar has arrived.
        emit findToggled(true);
    }
    m_find->focusText();
    return true;
}

void PageFrame::closeFind()
{
    if (!m_findOpen) { return; }
    removeFind();
    m_actions.find(QString(), true);
}

void PageFrame::removeFind()
{
    m_findOpen = false;
    m_area->setFocus(Qt::OtherFocusReason);                 // Passes it on to the page.
    m_find->setEnabled(false);
    const Motion& motion = theme::current().motion();
    m_spread->go(0, motion.move, motion.out, [this] { retire(m_find); });
    place();
    emit findToggled(false);
}

void PageFrame::setFindResult(int active, int total)
{
    if (m_findOpen) { m_find->setResult(active, total); }
}

void PageFrame::remake()
{
    if (m_findOpen)
    {
        const QString text = m_find->text();
        const bool hadFocus = m_find->hasFocusInside();
        makeFind();                                         // Replaces the old one.
        m_find->setText(text);
        if (hadFocus) { m_find->focusText(); }
    }
    else { m_find.reset(); }
    m_spread->jump(m_findOpen ? 1 : 0);
    makeElsewhere();
    m_area->remake();
    update();
    place();
}

bool PageFrame::event(QEvent* event)
{
    if (event->type() == QEvent::DevicePixelRatioChange) { place(); }
    return QWidget::event(event);
}

void PageFrame::resizeEvent(QResizeEvent*)
{
    place();
}

QRect PageFrame::sheet() const
{
    if (theme::current().findsOnSheet()) { return rect(); }
    return m_elsewhere ? m_area->geometry().united(m_elsewhere->geometry()) : m_area->geometry();
}

void PageFrame::place()
{
    const Theme& theme = theme::current();
    const int bar = theme.findBarHeight();
    const int inset = theme.findsOnSheet() ? 0 : m_findInset;
    if (m_find) { m_find->setGeometry(inset, 0, width() - 2 * inset, bar); }
    const int down = qRound(m_spread->value() * bar);
    // While the bar comes the page keeps its height, and gets the smaller one when the bar has arrived.
    const int taken = m_findOpen && !m_spread->isMoving() ? bar : 0;
    int line = 0;
    if (m_elsewhere)
    {
        line = std::max(m_elsewhere->heightForWidth(width()), m_elsewhere->minimumSizeHint().height());
        m_elsewhere->setGeometry(0, down, width(), line);
    }
    const QRect room(0, taken + line, width(), std::max(0, height() - taken - line));
    m_area->setGeometry(geometry::wholePixels(room, devicePixelRatioF()).translated(0, down - taken));

    // A native window can't be covered: there the page stays square.
    const QWidget* page = m_area->page();
    const bool native = page && page->isVisibleTo(m_area) && page->testAttribute(Qt::WA_NativeWindow);
    for (Corner* corner : std::as_const(m_corners))
    {
        corner->place(sheet(), theme.measures().pageRadius);
        corner->setVisible(!native && theme.measures().pageRadius > 0);
    }
}

void PageFrame::paintEvent(QPaintEvent*)
{
    const QRect sheet = this->sheet();
    QPainter painter(this);
    if (sheet != rect()) { painter.fillRect(rect(), theme::colours().frame); }
    painter.fillRect(sheet, theme::colours().group);
}

} // namespace hub
