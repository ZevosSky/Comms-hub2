/**
 * @file PaceKeeper.cpp
 * @brief See PaceKeeper.h. Nothing here runs by the clock while no page draws.
 */
#include "app/PaceKeeper.h"

#include "engine/WebView.h"

#include <QEvent>
#include <QGuiApplication>
#include <QPointer>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>

namespace hub
{

namespace
{

using Word = PageSituation::Word;

constexpr int AnswerMs = 2000;
constexpr qint64 AskAgainMs = 3000;                         ///< While a slowed page goes on drawing: a film may have begun.
constexpr qint64 BusyAgainMs = 10000;                       ///< While only its own word keeps a page at full speed.
constexpr qint64 NewsMs = 400;                              ///< Some pages show a message only two or three pictures after it came.
constexpr qint64 NewsAgainMs = 1000;                        ///< Titles blink, all day if nobody comes.

/** The keyboard is in this window, or in a dialog or menu that belongs to it. */
bool isInUse(const QWindow& window)
{
    for (const QWindow* one = QGuiApplication::focusWindow(); one; one = one->transientParent()) { if (one == &window) { return true; } }
    return false;
}

/** Null: it is on its way into one, and nothing is known yet. */
const QWidget* windowOf(const QWidget* page)
{
    return page && page->parentWidget() ? page->window() : nullptr;
}

} // namespace

struct PaceKeeper::Page
{
    WebView* view = nullptr;                                ///< This entry goes with it.
    QPointer<QWidget> widget;                               ///< Its own, which goes a little earlier.
    PageSituation now;
    std::optional<Pace> told;
    qint64 usedAt = 0;
    qint64 newsAt = -NewsAgainMs;                           ///< In the future when there was news only a moment ago.
    std::optional<qint64> unseenAt;
    std::optional<qint64> askedAt;
    int question = 0;                                       ///< An answer counts only for the last one, and none for a document that has gone.
    bool isAsking = false;
    bool isShownAnew = false;                               ///< Qt has made it visible, whatever it was told before.
    bool drew = false;                                      ///< It has wanted to draw more than it may since it was asked.
    QPointer<QWindow> window;
};

PaceKeeper::PaceKeeper(IsSelected isSelected, Clock clock, QObject* parent)
    : QObject(parent), m_isSelected(std::move(isSelected)), m_clock(std::move(clock))
{
    m_next.setSingleShot(true);
    connect(&m_next, &QTimer::timeout, this, qOverload<>(&PaceKeeper::review));
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &PaceKeeper::reviewSoon);
}

PaceKeeper::~PaceKeeper() = default;

void PaceKeeper::add(WebView& view)
{
    Page* const page = m_pages.emplace_back(std::make_unique<Page>()).get();
    page->view = &view;
    page->widget = view.widget();
    page->usedAt = m_clock();
    page->now.loading = true;
    page->now.audible = view.isAudible();
    const auto changed = [this, page]
    {
        review(*page);
        arm();
    };
    connect(&view, &WebView::loadingChanged, this, [page, changed](bool on)
    {
        page->now.loading = on;
        page->now.word = Word::Unknown;                     // Another document: what the last one said is void, and so is its answer on the way.
        page->askedAt.reset();
        page->isAsking = false;
        ++page->question;
        changed();
    });
    connect(&view, &WebView::audibleChanged, this, [page, changed](bool on) { page->now.audible = on; changed(); });
    connect(&view, &WebView::fullScreenChanged, this, [page, changed](bool on) { page->now.fullScreen = on; changed(); });
    connect(&view, &WebView::titleChanged, this, [this, page] { hurry(*page); });
    connect(&view, &WebView::used, this, [this, page, changed]
    {
        page->usedAt = m_clock();
        page->unseenAt.reset();                             // Whoever types or clicks there sees it, whatever the desktop says.
        changed();
    });
    connect(&view, &WebView::pictureHeld, this, [page, changed] { page->drew = true; changed(); });
    connect(&view, &QObject::destroyed, this, [this, page] { std::erase_if(m_pages, [page](const auto& one) { return one.get() == page; }); });
    if (page->widget) { page->widget->installEventFilter(this); }
    changed();
}

void PaceKeeper::setMaySlow(bool may)
{
    if (std::exchange(m_maySlow, may) != may) { review(); }
}

void PaceKeeper::hasNews(const WebView& view)
{
    const auto page = std::ranges::find_if(m_pages, [&](const auto& one) { return one->view == &view; });
    if (page != m_pages.end()) { hurry(**page); }
}

void PaceKeeper::hurry(Page& page)
{
    const qint64 clock = m_clock();
    if (page.newsAt > clock) { return; }                    // What comes meanwhile is seen together with it.
    page.newsAt = std::max(clock, page.newsAt + NewsAgainMs);
    review(page);
    arm();
}

bool PaceKeeper::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type())
    {
    case QEvent::Expose: review(); break;                   // At once: before the window is painted, so that a page that comes back is in it.
    case QEvent::Show:
        for (const auto& page : m_pages) { page->isShownAnew |= page->widget == watched; }
        [[fallthrough]];
    case QEvent::Hide:
    case QEvent::ParentChange:
    case QEvent::WindowStateChange: reviewSoon(); break;    // What changes is not done yet.
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

void PaceKeeper::reviewSoon()
{
    if (std::exchange(m_isDue, true)) { return; }
    QMetaObject::invokeMethod(this, qOverload<>(&PaceKeeper::review), Qt::QueuedConnection);
}

void PaceKeeper::review()
{
    m_isDue = false;
    for (const auto& page : m_pages) { review(*page); }
    arm();
}

/** What can be seen from here. The rest has come by signals. */
void PaceKeeper::look(Page& page) const
{
    const qint64 clock = m_clock();
    PageSituation& now = page.now;
    now.maySlow = m_maySlow;
    now.selected = m_isSelected(*page.view);
    const QWidget* const top = windowOf(page.widget);
    now.windowOpen = !top || (top->isVisible() && !top->isMinimized());
    now.windowActive = !top || top->isActiveWindow() || (page.window && isInUse(*page.window));
    if (!page.window || page.window->isExposed()) { page.unseenAt.reset(); }
    else if (!page.unseenAt) { page.unseenAt = clock; }
    now.unseenMs = page.unseenAt ? clock - *page.unseenAt : 0;
    now.restMs = clock - page.usedAt;
}

void PaceKeeper::review(Page& page)
{
    // Qt replaces the window of a widget when the first web page comes into it, and a page moves between windows.
    const QWidget* const top = windowOf(page.widget);
    QWindow* const window = top ? top->windowHandle() : nullptr;
    if (window != page.window)
    {
        const bool isShared = std::ranges::any_of(m_pages, [&](const auto& one) { return one.get() != &page && one->window == page.window; });
        if (page.window && !isShared) { page.window->removeEventFilter(this); }
        if (window) { window->installEventFilter(this); }
        page.window = window;
        page.unseenAt.reset();
    }
    if (page.newsAt <= m_clock()) { page.usedAt = std::max(page.usedAt, page.newsAt + NewsMs - UseGraceMs); }
    look(page);
    PageSituation& now = page.now;
    if (page.told == Pace::Hidden && paceOf(now) != Pace::Hidden)
    {
        page.usedAt = m_clock();                            // Somebody has just brought it up, perhaps with a click on the dock's strip beside it.
        look(page);
    }

    // Would it be slowed if it had no objection? Only then is it asked.
    PageSituation resting = now;
    resting.word = Word::Rests;
    if (!now.selected || !now.windowOpen || paceOf(resting) == Pace::Full)
    {
        now.word = Word::Unknown;
        page.askedAt.reset();
    }
    else if (!page.isAsking)
    {
        const qint64 again = now.word == Word::Busy ? BusyAgainMs : AskAgainMs;
        const bool isDue = !page.askedAt || (m_clock() - *page.askedAt >= again && (page.drew || now.word == Word::Busy));
        if (isDue) { ask(page); }
    }

    const Pace pace = paceOf(now);
    if (page.told == pace && !(std::exchange(page.isShownAnew, false) && pace == Pace::Hidden)) { return; }
    page.told = pace;
    page.view->setPace(pace);
}

void PaceKeeper::ask(Page& page)
{
    page.isAsking = true;
    page.drew = false;
    page.askedAt = m_clock();
    page.view->queryGuestState(false, AnswerMs, [keeper = QPointer<PaceKeeper>(this), view = page.view, question = ++page.question](const GuestState& guest)
    {
        if (keeper) { keeper->answered(view, question, !guest.answered || guest.captures > 0 || guest.watching || guest.draft); }
    });
}

void PaceKeeper::answered(const WebView* view, int question, bool busy)
{
    const auto page = std::ranges::find_if(m_pages, [&](const auto& one) { return one->view == view; });
    if (page == m_pages.end() || (*page)->question != question) { return; }
    (*page)->isAsking = false;
    (*page)->now.word = busy ? Word::Busy : Word::Rests;
    reviewSoon();                                           // Not now: the answer may have come from within a review.
}

void PaceKeeper::arm()
{
    qint64 next = std::numeric_limits<qint64>::max();
    for (const auto& page : m_pages)
    {
        const PageSituation& now = page->now;
        if (!now.selected || !now.windowOpen) { continue; }
        if (page->unseenAt && now.unseenMs < UnseenGraceMs) { next = std::min(next, *page->unseenAt + UnseenGraceMs); }
        if (page->newsAt > m_clock()) { next = std::min(next, page->newsAt); }
        if (now.maySlow && !now.windowActive && now.restMs < UseGraceMs) { next = std::min(next, page->usedAt + UseGraceMs); }
        if (!page->askedAt || page->isAsking) { continue; }
        if (now.word == Word::Busy) { next = std::min(next, *page->askedAt + BusyAgainMs); }
        else if (page->drew) { next = std::min(next, *page->askedAt + AskAgainMs); }
    }
    if (next == std::numeric_limits<qint64>::max()) { m_next.stop(); }
    else { m_next.start(static_cast<int>(std::clamp<qint64>(next - m_clock(), 1, 60000))); }
}

} // namespace hub
