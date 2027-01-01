/**
 * @file HubAppPages.cpp
 * @brief The pages' side of HubApp: windows, permissions, notifications, links, downloads and keys that pages ask for.
 *
 * Everything here may run inside an engine callback. Nothing in this file destroys a view or a window directly, and
 * `source` is not used again after anything that can run a nested event loop.
 */
#include "app/HubApp.h"

#include "app/Downloads.h"
#include "app/LinkOpener.h"
#include "app/MonotonicClock.h"
#include "app/Notifier.h"
#include "app/PaceKeeper.h"
#include "app/PermissionBroker.h"
#include "core/Badges.h"
#include "core/Catalog.h"
#include "core/ConfigStore.h"
#include "core/Geometry.h"
#include "core/Shortcuts.h"
#include "core/UrlPolicy.h"
#include "platform/UserHere.h"
#include "ui/Format.h"
#include "ui/Words.h"
#include "ui/window/BringForward.h"
#include "ui/window/WindowHome.h"

#include <QCursor>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>

#include <algorithm>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxUnseen = 999;
constexpr qint64 RefusedQuietMs = 15000;
constexpr qint64 EmptyWindowMs = 60000;
constexpr qsizetype MaxHeldDownloads = 20;

/** window.open() without an address: the page that opened the window fills it in itself. */
bool isBlank(const QUrl& url)
{
    return url.isEmpty() || url.scheme() == "about"_L1;
}

/** Where a file comes from. What a page has made itself ("blob:") comes from the site of that page. */
QUrl originOfFile(const QUrl& file)
{
    return file.scheme() == "blob"_L1 ? QUrl(file.path(QUrl::FullyEncoded)) : file;
}

/** For DownloadGate. All hosts of a site are one, or somebody could take a new one for each file. */
QString senderOf(const QUrl& origin, bool isOwn)
{
    if (isOwn) { return {}; }
    return origin.host().isEmpty() ? origin.scheme() + u':' : url::siteOf(origin.host(QUrl::FullyEncoded));
}

QRect cursorWorkArea()
{
    const QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) { screen = QGuiApplication::primaryScreen(); }
    return screen ? screen->availableGeometry() : QRect();
}

} // namespace

// ------------------------------------------------------------------------------------------------------------ lookup

HubApp::Popup* HubApp::popupFor(const WebView& view)
{
    const auto it = std::find_if(m_popups.begin(), m_popups.end(), [&](const Popup& popup) { return popup.view == &view; });
    return it == m_popups.end() ? nullptr : &*it;
}

bool HubApp::isClosedPopup(const WebView& view) const
{
    // A closed window lives on until Qt has deleted it. Its page gets no more favours.
    const auto open = [&](const Popup& popup) { return popup.view == &view; };
    return std::none_of(m_popups.cbegin(), m_popups.cend(), open)
        && std::any_of(m_popupWindows.cbegin(), m_popupWindows.cend(),
                       [&](const QPointer<PopupWindow>& window) { return window && window->view() == &view; });
}

QString HubApp::serviceIdFor(const WebView& view) const
{
    if (const Popup* popup = popupFor(view)) { return popup->serviceId; }
    // While the manager destroys its pages, one of them may still be asking for something.
    return m_manager ? m_manager->serviceIdFor(&view) : QString();
}

bool HubApp::isOnScreen(const WebView& view) const
{
    const Popup* popup = popupFor(view);
    if (!popup) { return hostWindow() && m_manager->activeView() == &view; }
    // A window of an app that is not showing would put its questions over another app's page. No page shows while the dock is
    // folded or the main window away, and a call goes on.
    return popup->window && popup->window->isVisible() && !popup->window->isMinimized()
        && m_config->config().settings.activeServiceId == popup->serviceId;
}

bool HubApp::isOwnSite(const QUrl& url, const Service& service) const
{
    return url::isOwned(url, service, m_manager->landingUrl(service.id));
}

bool HubApp::isDownloading(const QString& serviceId) const
{
    return std::any_of(m_running.cbegin(), m_running.cend(), [&](const Download& one) { return one.serviceId == serviceId; });
}

// ------------------------------------------------------------------------------------------------------ service views

void HubApp::onViewCreated(const QString& id, WebView* view)
{
    // Slots of a view end with it: `view` is the sender and this object the context.
    connect(view, &WebView::titleChanged, this, [this, id, view](const QString& title) { readTitle(id, *view, title); });
    // A page that signs somebody in may write its title first and take the address that belongs to it after that. While a page
    // loads, the title can still be the last one's.
    const auto loading = std::make_shared<bool>(true);
    connect(view, &WebView::loadingChanged, this, [this, id, view, loading](bool now)
    {
        *loading = now;
        m_looks.loading(id, now, monotonicMs());
        if (!now) { readTitle(id, *view, view->title()); }
    });
    connect(view, &WebView::urlChanged, this, [this, id, view, loading] { if (!*loading) { readTitle(id, *view, view->title()); } });
    connect(view, &WebView::zoomChanged, this, [this, id](double factor) { setZoom(id, factor); });
    connect(view, &WebView::formHeld, this, [this, view](bool bypassCache) { askToSendAgain(*view, bypassCache); });
    followFullScreen(*view);
    m_pace->add(*view);
    connect(view, &WebView::urlChanged, this, &HubApp::scheduleRender);
    connect(view, &WebView::navigationCommitted, this, [this, id, view](const QUrl& address)
    {
        m_refused.remove(id);
        dropHeldDownloads(id);
        // Away from the mailbox, on a page about cookies or a company's sign-in, nobody knows what is unread.
        const Service* owner = service(id);
        const catalog::App* const app = owner ? catalog::forAddress(owner->url) : nullptr;
        if (owner) { m_looks.wentTo(*owner, address); }
        if (app && !catalog::isHome(address, *app) && !isLook(*view)) { setUnread(id, 0); }
    });
    connect(view, &WebView::findResult, this, [this, view](int active, int total)
    {
        if (view == m_manager->activeView() && host()) { host()->setFindResult(active, total); }
    });
    if (const Service* owner = service(id); owner && !owner->badgeFromTitle) { m_attention[id].unreadInTitle = 0; }
}

void HubApp::readTitle(const QString& id, const WebView& view, const QString& title)
{
    const Service* owner = service(id);
    if (!owner) { return; }
    m_looks.wentTo(*owner, view.url());
    // A sign-in page counts nothing.
    if (url::isSignInPage(view.url(), *owner)) { return; }
    // A provider's rule reads that provider's titles only: not those of a company's sign-in page on the way there.
    const catalog::App* const app = owner->builtIn ? nullptr : catalog::forAddress(owner->url);
    if (app && !catalog::isHome(view.url(), *app)) { return; }
    // No count in this title (a thread, a flashing "X messaged you"): keep the last one.
    const std::optional<int> count = badges::parseTitle(title, *owner);
    if (!count) { return; }
    m_looks.counted(id, *count, monotonicMs());
    // What a check has read is worth nothing before its end.
    if (!isLook(view)) { setUnread(id, *count); }
}

void HubApp::setUnread(const QString& id, int count)
{
    if (m_attention.value(id).unreadInTitle == count) { return; }
    m_attention[id].unreadInTitle = count;
    updateAttention();
}

void HubApp::onViewClosing(const QString& id, WebView* view)
{
    if (isLook(*view))
    {
        view->disconnect(this);                             // It lives on for a moment, and by then whatever it says would be the app's own word.
        m_looks.drop(id);
        followChecks();
        return;
    }
    m_looks.pageClosed(id, monotonicMs());
    if (PageHost* page = host(); page && view->widget() && view->widget()->parentWidget())
    {
        // One that gave way to another page a moment ago is still in the window as well, out of sight.
        if (view == m_presented || id == m_config->config().settings.activeServiceId) { page->showPage(nullptr); }
        else { view->widget()->setParent(nullptr); }
    }
    // The page takes its count with it, unless somebody goes on counting; alerts nobody has looked at stay.
    if (const Service* const owner = service(id); !owner || !isChecked(*owner)) { setUnread(id, 0); }
    m_refused.remove(id);
    dropHeldDownloads(id);
    // Its pop-outs lose their opener. Queued because the manager is in the middle of its own work.
    QMetaObject::invokeMethod(this, [this, id]() { closePopups(id); }, Qt::QueuedConnection);
    presentPage();
}

// ------------------------------------------------------------------------------------------------------------ popups

void HubApp::newWindow(WebView& source, std::shared_ptr<NewWindowRequest> request)
{
    const QString id = serviceIdFor(source);
    const Service* owner = service(id);
    if (m_closing || !request || !owner || !owner->enabled) { return; }
    // A pop-out's own window.open() is judged against the service page that owns it, never against the pop-out's address.
    const WebView* page = m_manager->view(id);
    const url::WindowDecision decision = url::decideNewWindow(request->url, page ? page->url() : QUrl(), *owner);
    if (decision == url::WindowDecision::Block)
    {
        // Opens nothing, but says so to somebody who has clicked and waits.
        if (request->userInitiated && isOnScreen(source)) { openLink(request->url, id, owner->name); }
        return;
    }

    // Without a click only what stays inside the app may open, and only for somebody who is looking at the app.
    const bool blank = isBlank(request->url);
    const bool onScreen = isOnScreen(source);
    bool clicked = request->userInitiated;
    if (!clicked && blank && onScreen) { clicked = m_emptyWindowUntil.take(id) > monotonicMs(); }
    if (!clicked && (!onScreen || blank || decision != url::WindowDecision::Popup))
    {
        refuseUnasked(source, *owner, request->url);
        return;
    }
    if (decision == url::WindowDecision::Popup)
    {
        if (page && m_popupGate.admit(id, monotonicMs())) { addPopup(*owner, *request, clicked); return; }
        // Past the limit an empty window is refused; a page is still reachable in the browser.
        if (blank)
        {
            showStatus(m_popupGate.openCount(id) >= PopupGate::MaxOpen ? u"%1 has too many windows open. Close a window first."_s.arg(owner->name)
                                                                       : u"Too many windows at once. Try again in a moment."_s, Tone::Error);
            return;
        }
        if (!clicked) { refuseUnasked(source, *owner, request->url); return; }
        // One click can open many windows, so this is not the room that a clicked link gets.
        openLink(request->url, id, owner->name, false);
        return;
    }
    openLink(request->url, id, owner->name);
}

void HubApp::refuseUnasked(const WebView& source, const Service& owner, const QUrl& url)
{
    const qint64 now = monotonicMs();
    Refused& refused = m_refused[owner.id];
    ++refused.count;
    if (!isOnScreen(source) || now < std::exchange(refused.quietUntil, now + RefusedQuietMs)) { return; }

    const QString id = owner.id;
    const QString name = owner.name;
    const bool blank = isBlank(url);
    // An address that may never leave the app gets the usual message, and no button.
    if (!blank && url::classifyExternal(url).action == url::ExternalAction::Block) { openLink(url, id, name); return; }
    if (!m_refusedNotices.take(id, now)) { return; }

    const QString what = blank          ? u"an empty window"_s
                       : url::isWeb(url) ? url.host(QUrl::FullyEncoded).right(60)
                                         : u"a \"%1:\" link"_s.arg(url.scheme().left(40));
    QString text = u"%1 tried to open %2 without a click."_s.arg(name, what);
    if (refused.count > 1) { text += u" (%1 so far)"_s.arg(refused.count); }
    if (blank)
    {
        // It cannot be opened afterwards: the page that would fill it has already been told no.
        showStatus(text, Tone::Info, { u"Allow once"_s, [this, id, name]()
        {
            m_emptyWindowUntil.insert(id, monotonicMs() + EmptyWindowMs);
            showStatus(u"%1 may open one now. Repeat what you did there."_s.arg(name));
        } });
        return;
    }
    showStatus(text, Tone::Info, { u"Open"_s, [this, url, id, name]() { openLink(url, id, name); } });
}

void HubApp::addPopup(const Service& owner, NewWindowRequest& request, bool clicked)
{
    const QString id = owner.id;
    std::unique_ptr<WebView> view = m_engine->createView(owner, *this);
    if (!view || !request.accept)
    {
        m_popupGate.release(id);
        return;
    }

    WebView* page = view.get();
    const QRect screen = cursorWorkArea();
    QRect bounds = geometry::clampPopup(request.requestedGeometry, screen);
    // The dock lies above all other windows. What it opens stands beside it if there is room for its size.
    const QWidget* dock = dockMode() ? hostWindow() : nullptr;
    if (const QRect free = dock ? geometry::beside(screen, dock->geometry()) : screen; free != screen && free.width() >= bounds.width())
    {
        bounds = geometry::clampPopup(request.requestedGeometry, free);
    }
    auto* window = new PopupWindow(std::move(view), owner.name, serviceIcon(owner, m_config->iconsFolder()), bounds);
    // Listed before the page may load anything, so that its first request already finds its rules.
    m_popups.push_back({ window, page, id, isBlank(request.url) ? Popup::Stage::Blank : Popup::Stage::Opening, clicked });
    m_popupWindows.removeIf([](const QPointer<PopupWindow>& one) { return one.isNull(); });
    m_popupWindows.append(window);
    connect(window, &PopupWindow::closeRequested, this, [this, window]() { askToClose(*window); });
    connect(window, &PopupWindow::closed, this, [this, window]() { popupGone(window); });
    connect(window, &QObject::destroyed, this, [this]() { popupGone(nullptr); });
    connect(page, &WebView::navigationCommitted, this, [this, page](const QUrl& url)
    {
        if (Popup* popup = popupFor(*page); popup && !isBlank(url)) { popup->stage = Popup::Stage::Settled; }
    });
    connect(page, &WebView::rendererGone, this, [this, page]() { closePopupSoon(*page); });
    connect(page, &WebView::formHeld, this, [this, page](bool bypassCache) { askToSendAgain(*page, bypassCache); });
    followFullScreen(*page);
    m_pace->add(*page);

    request.accept(page);
    m_manager->popupOpened(id);
    new WindowHome(*window, *m_screens, WindowPlacement { bounds, false });
    // The keyboard and the dock's place go only to a window that somebody clicked for and still waits for.
    if (clicked && isUserHere()) { showPopup(*window); return; }
    window->setAttribute(Qt::WA_ShowWithoutActivating);
    window->show();
    window->raise();
    if (!isCoveredByDock(window->geometry())) { return; }
    showStatus(u"%1 opened a window."_s.arg(owner.name), Tone::Info, { u"Show"_s, [this, made = QPointer<PopupWindow>(window)]()
    {
        if (made) { showPopup(*made); }
    } });
}

bool HubApp::isCoveredByDock(const QRect& window) const
{
    const QWidget* dock = dockMode() ? hostWindow() : nullptr;
    // On Wayland nobody knows where a window is.
    return dock && (QGuiApplication::platformName().startsWith("wayland"_L1) || dock->geometry().intersects(window));
}

void HubApp::showPopup(PopupWindow& window)
{
    if (isCoveredByDock(window.geometry())) { m_dock->collapse(); }
    bringForward(window);
}

void HubApp::popupGone(const PopupWindow* window)
{
    // Closed windows, and any that were destroyed without a word (their pointer is null by now).
    QStringList gone;
    std::erase_if(m_popups, [&](const Popup& popup)
    {
        if (popup.window && popup.window != window) { return false; }
        gone.append(popup.serviceId);
        return true;
    });
    for (const QString& id : std::as_const(gone))
    {
        m_popupGate.release(id);
        m_manager->popupClosed(id);
    }
}

void HubApp::closePopupSoon(const WebView& view)
{
    if (const Popup* popup = popupFor(view); popup && popup->window)
    {
        QMetaObject::invokeMethod(popup->window, &PopupWindow::closeNow, Qt::QueuedConnection);
    }
}

void HubApp::closePopups(const QString& serviceId)
{
    QList<QPointer<PopupWindow>> windows;
    for (const Popup& popup : m_popups) { if (popup.serviceId == serviceId) { windows.append(popup.window); } }
    for (const QPointer<PopupWindow>& window : std::as_const(windows)) { if (window) { window->closeNow(); } }
}

bool HubApp::allowNavigation(WebView& source, const QUrl& url, bool userInitiated)
{
    if (m_closing || isClosedPopup(source)) { return false; }
    if (!url::isWeb(url) && !isBlank(url)) { externalLink(source, url, userInitiated); return false; }
    Popup* popup = popupFor(source);
    // Links inside an app stay in the app.
    if (!popup || isBlank(url)) { return true; }
    // A pop-out may follow its own links and sign-in steps, which often go on without a click. One that nobody has clicked
    // for or in may not: the page that opened it could take it anywhere.
    popup->clicked = popup->clicked || userInitiated;
    const bool first = popup->stage == Popup::Stage::Blank;
    if (!first && popup->clicked) { return true; }

    // The first address of an empty window is the window.open() it stands for, and is judged like one.
    const QString id = popup->serviceId;
    const Service* owner = service(id);
    if (!owner) { return false; }
    const WebView* page = m_manager->view(id);
    const url::WindowDecision decision = url::decideNewWindow(url, page ? page->url() : QUrl(), *owner);
    if (decision == url::WindowDecision::Popup)
    {
        if (first) { popup->stage = Popup::Stage::Opening; }
        return true;
    }
    // A window without a page has nothing left to show.
    if (popup->stage != Popup::Stage::Settled) { closePopupSoon(source); }
    if (!popup->clicked) { refuseUnasked(source, *owner, url); }
    else if (decision == url::WindowDecision::External) { openLink(url, id, owner->name); }
    return false;
}

void HubApp::closeRequested(WebView& source)
{
    // Only windows a page opened may close themselves; an app's own page stays.
    closePopupSoon(source);
}

// ------------------------------------------------------------------------------------------------------------- links

void HubApp::openLink(const QUrl& url, const QString& source, const QString& appName, bool clicked)
{
    if (m_links->open(url, { source, appName, hostWindow(), clicked }) == LinkOpener::Outcome::Failed)
    {
        showStatus(u"The link could not be opened. Is a default browser set?"_s, Tone::Error);
    }
}

void HubApp::externalLink(WebView& source, const QUrl& url, bool userInitiated)
{
    const QString id = serviceIdFor(source);
    const Service* owner = service(id);
    if (m_closing || !owner) { return; }
    bool clicked = userInitiated;
    if (Popup* popup = popupFor(source); popup && popup->stage != Popup::Stage::Settled)
    {
        // Opened only to hold a mailto: or app link, so the click that opened it was for this link. It has nothing left to show.
        clicked = std::exchange(popup->clicked, false) || clicked;
        closePopupSoon(source);
    }
    if (clicked) { openLink(url, id, owner->name); }
    else { refuseUnasked(source, *owner, url); }
}

// ------------------------------------------------------------------------------------------------------- permissions

void HubApp::permission(WebView& source, const QUrl& origin, Permission permission, std::function<void(bool)> answer)
{
    if (const auto request = requestOf(source, origin, permission)) { m_permissions->request(*request, std::move(answer)); }
    else { answer(false); }
}

QString HubApp::screenAsker(WebView& source, const QUrl& origin)
{
    const auto request = requestOf(source, origin, Permission::ScreenCapture);
    return request ? m_permissions->screenAsker(*request) : QString();
}

void HubApp::screenChosen(WebView& source)
{
    m_manager->protectCapture(serviceIdFor(source));
}

std::optional<PermissionBroker::Request> HubApp::requestOf(WebView& source, const QUrl& origin, Permission permission)
{
    const QString id = serviceIdFor(source);
    const Service* owner = service(id);
    if (m_closing || !owner || !owner->enabled) { return std::nullopt; }
    // Nobody knows that a check is going on. Alerts are another matter: a refusal would be news to the page.
    if (isLook(source) && permission != Permission::Notifications) { return std::nullopt; }
    const Popup* popup = popupFor(source);
    PermissionBroker::Request request;
    request.serviceId = id;
    request.serviceName = owner->name;
    request.page = &source;
    request.parent = popup ? static_cast<QWidget*>(popup->window.data()) : hostWindow();
    request.origin = origin;
    request.owned = isOwnSite(origin, *owner);
    request.onScreen = isOnScreen(source);
    request.permission = permission;
    return request;
}

void HubApp::onQuestionRefused(const QString& id, const QWidget* window)
{
    // Only for somebody who works in a pop-out while its app is out of sight, and would wonder why nothing happens there.
    const Service* owner = service(id);
    if (!owner || !window || window == hostWindow() || !window->isActiveWindow() || !m_refusedNotices.take(id, monotonicMs())) { return; }
    showStatus(u"%1 may ask for that only while it is open in Comms Hub as well."_s.arg(owner->name), Tone::Error,
               { u"Show %1"_s.arg(owner->name), [this, id]() { activate(id); } });
}

// ----------------------------------------------------------------------------------------------------- notifications

void HubApp::notification(WebView& source, WebNotification notification)
{
    const QString id = serviceIdFor(source);
    const Service* owner = service(id);
    // Only the app's own site may speak in its name: not an embedded page, not a site the app has moved to.
    if (m_closing || !owner || !owner->enabled || !isOwnSite(notification.origin, *owner)) { return; }
    m_looks.alerted(id, monotonicMs());
    // Counted before the limits on what pops up: what is held back is the last that one hears of it.
    if (!isViewing(id) && m_attention.value(id).unseenAlerts < MaxUnseen)
    {
        ++m_attention[id].unseenAlerts;
        updateAttention();
    }
    m_pace->hasNews(source);
    const ToastThrottle::Verdict verdict = m_throttle.offer(id, monotonicMs());
    if (verdict == ToastThrottle::Verdict::Ignored) { return; }
    if (verdict == ToastThrottle::Verdict::Folded)
    {
        showFoldedToasts();
        return;
    }
    if (!owner->notifications.desktopEnabled) { return; }

    const ToastText text = cleanToast(owner->name, notification.title, notification.body);
    const Popup* popup = popupFor(source);
    Toast toast;
    toast.group = id;
    toast.tag = notification.tag.left(200);
    toast.title = text.title;
    toast.body = text.body;
    toast.silent = notification.silent;
    toast.closed = std::move(notification.close);
    toast.clicked = [this, id, window = popup ? popup->window : QPointer<PopupWindow>(), click = std::move(notification.click)]()
    {
        activate(id);
        // The dock would come up over the window.
        if (window && dockMode()) { markSeen(id); }
        else { reveal(); }
        if (window) { showPopup(*window); }
        if (click) { click(); }
    };
    showToast(std::move(toast));
}

void HubApp::showFoldedToasts()
{
    const qint64 now = monotonicMs();
    for (const ToastThrottle::Fold& fold : m_throttle.takeDueFolds(now))
    {
        const Service* owner = service(fold.serviceId);
        if (!owner || !owner->enabled || !owner->notifications.desktopEnabled) { continue; }
        const QString body = fold.count == 1 ? u"1 more notification"_s : u"%1 more notifications"_s.arg(fold.count);
        const QString id = owner->id;
        showToast({ id, u"folded"_s, cleanToast(owner->name, {}, {}).title, body, true, [this, id]() { activate(id); reveal(); }, {} });
    }
    if (const std::optional<qint64> due = m_throttle.nextDue())
    {
        m_foldTimer.start(static_cast<int>(std::clamp<qint64>(*due - now, 0, 60000)));
    }
}

// --------------------------------------------------------------------------------------------------------- downloads

QString HubApp::downloadPath(WebView& source, const QString& suggestedName, const DownloadOrigin& from)
{
    const QString id = serviceIdFor(source);
    const Service* const owner = service(id);
    if (m_closing || !owner || isLook(source)) { return {}; }
    const QUrl origin = originOfFile(from.url);
    const QString site = format::shortHost(origin);
    if (const QString sender = senderOf(origin, isOwnSite(origin, *owner)); !m_downloadGate.admit(id, sender, from.isUnasked, monotonicMs()))
    {
        HeldFile file { sender, site, {} };
        if (from.again) { file.answer = [again = from.again](bool yes) { if (yes) { again(); } }; }
        holdDownload(source, *owner, std::move(file));
        return {};
    }
    const QPointer<HubApp> self(this);
    const QPointer<WebView> page(&source);
    // Held like an open window: the app must not fall asleep under a Save As box or a running download.
    m_manager->popupOpened(id);
    // No box for an app that is not on screen: it would lie over another app and look like that app's.
    const bool ask = m_config->config().settings.askWhereToSave && isOnScreen(source);
    if (ask) { leaveFullScreen(); }                         // The box belongs to the window behind it.
    const QString name = service(id)->name;
    QString problem;
    const QString path = m_downloads->choosePath(&source, { id, name }, suggestedName, ask, hostWindow(), &problem);
    if (!self) { return {}; }
    // A page can start any number of them by itself.
    if (!problem.isEmpty() && m_downloadNotices.take(id, monotonicMs())) { showStatus(u"A download from %1 was refused. "_s.arg(name) + problem, Tone::Error); }
    if (path.isEmpty() || !page)
    {
        m_manager->popupClosed(id);
        return {};
    }
    m_running.append({ path, id, page, site });
    connect(page, &QObject::destroyed, this, &HubApp::dropLostDownloads, Qt::UniqueConnection);
    return path;
}

void HubApp::moreDownloads(WebView& source, const QUrl& origin, std::function<void(bool)> answer)
{
    const Service* const owner = service(serviceIdFor(source));
    if (m_closing || !owner || isLook(source)) { answer(false); return; }
    // Several files after one click look the same to Edge, so the app itself is not asked about.
    const QString sender = senderOf(origin, isOwnSite(origin, *owner));
    if (sender.isEmpty() || m_downloadGate.isAllowed(owner->id, sender)) { answer(true); return; }
    holdDownload(source, *owner, { sender, format::shortHost(origin), std::move(answer) });
}

void HubApp::holdDownload(const WebView& source, const Service& owner, HeldFile file)
{
    Held& held = m_held[owner.id];
    held.isMissed = true;                                   // Until it is said, see below.
    const bool isOwn = file.sender.isEmpty();
    const auto waiting = std::ranges::count_if(held.files, [isOwn](const HeldFile& one) { return one.sender.isEmpty() == isOwn; });
    if (waiting < MaxHeldDownloads) { held.files.append(std::move(file)); }
    else if (file.answer) { file.answer(false); }
    // One that is not on screen says it when it is.
    if (isOnScreen(source)) { offerHeldDownloads(owner); }
}

void HubApp::offerHeldDownloads(const Service& owner)
{
    const auto held = m_held.find(owner.id);
    if (held == m_held.end()) { return; }
    const QWidget* const window = hostWindow();
    held->isMissed = !window || !window->isActiveWindow();
    const qint64 now = monotonicMs();
    QStringList offered;
    for (const HeldFile& file : std::as_const(held->files))
    {
        const QString& sender = file.sender;
        if (offered.contains(sender)) { continue; }
        offered.append(sender);
        if (now < std::exchange(held->quietUntil[sender], now + RefusedQuietMs)) { continue; }
        // A stranger who has worn out our patience does not silence the app itself.
        if (!m_refusedNotices.take(sender.isEmpty() ? owner.id + "/own"_L1 : owner.id, now)) { continue; }
        showStatus(words::moreFiles(owner.name, file.site), Tone::Info, { u"Save"_s, [this, id = owner.id, sender]() { saveHeldDownloads(id, sender); } });
    }
}

void HubApp::saveHeldDownloads(const QString& id, const QString& sender)
{
    const auto held = m_held.find(id);
    const Service* const owner = service(id);
    if (held == m_held.end() || !owner) { return; }         // The page has gone on meanwhile.
    const QString name = owner->name;
    QList<HeldFile> wanted;
    held->files.removeIf([&](const HeldFile& file)
    {
        if (file.sender != sender) { return false; }
        wanted.append(file);
        return true;
    });
    if (wanted.isEmpty()) { return; }
    m_downloadGate.allow(id, sender);
    for (const HeldFile& file : std::as_const(wanted)) { if (file.answer) { file.answer(true); } }
    const bool isLost = std::ranges::any_of(wanted, [](const HeldFile& file) { return !file.answer; });
    if (isLost) { showStatus(u"%1 may save files now. Repeat what you did there."_s.arg(name)); }
}

void HubApp::dropHeldDownloads(const QString& id)
{
    m_downloadGate.newPage(id);
    const Held gone = m_held.take(id);
    for (const HeldFile& file : gone.files) { if (file.answer) { file.answer(false); } }
}

void HubApp::dropLostDownloads()
{
    if (m_closing) { return; }
    // A window that was opened only for the download closes long before its end. The app's own page stands in for it, unless
    // nobody would ever hear of the end: that would keep the app awake for good.
    for (Download& one : m_running)
    {
        if (!one.source && m_engine->reportsOrphanedDownloads()) { one.source = m_manager->view(one.serviceId); }
        if (one.source) { connect(one.source, &QObject::destroyed, this, &HubApp::dropLostDownloads, Qt::UniqueConnection); }
    }
    QStringList released;
    m_running.removeIf([&](const Download& one)
    {
        if (one.source) { return false; }
        released.append(one.serviceId);
        return true;
    });
    for (const QString& id : std::as_const(released)) { m_manager->popupClosed(id); }
}

void HubApp::downloadFinished(WebView& source, const QString& path, bool ok, DownloadProblem problem)
{
    m_downloads->finished(path);
    const auto known = std::find_if(m_running.begin(), m_running.end(), [&](const Download& one) { return one.path == path; });
    if (known == m_running.end()) { return; }
    const QString id = known->serviceId;
    const QString site = known->site;
    m_running.erase(known);
    if (m_closing) { return; }
    m_manager->popupClosed(id);

    // A window that was opened only to start this download never got a page of its own.
    if (const Popup* popup = popupFor(source); popup && popup->stage != Popup::Stage::Settled) { closePopupSoon(source); }

    const QString name = QFileInfo(path).fileName();
    if (!ok)
    {
        const QString why = words::downloadProblem(problem);
        if (hostWindow()) { showStatus((u"The download of %1 failed. "_s.arg(name) + why).trimmed(), Tone::Error); }
        showToast({ {}, {}, u"Download failed"_s, why.isEmpty() ? name : name + u'\n' + why, false, {}, {} }, true);
        return;
    }
    showStatus(words::downloaded(name, site));
    showToast({ {}, {}, u"Download complete"_s, words::savedFile(name, site), false,
                [this, path]() { revealInFolder(path, this); }, {} }, true);
}

// -------------------------------------------------------------------------------------------------------------- keys

bool HubApp::keyPressed(WebView& source, int qtKey, Qt::KeyboardModifiers modifiers, bool autoRepeat)
{
    if (m_closing) { return false; }
    if (!popupFor(source))
    {
        return m_manager->activeView() == &source && runShortcut(qtKey, modifiers, autoRepeat);
    }

    // A pop-out answers for itself. Shortcuts that belong to the main window go to the page.
    const std::optional<Shortcut> shortcut = resolveShortcut(qtKey, modifiers, autoRepeat);
    if (!shortcut) { return false; }
    const auto later = [&source](auto action) { QMetaObject::invokeMethod(&source, [&source, action]() { action(source); }, Qt::QueuedConnection); };
    switch (shortcut->action)
    {
    case Shortcut::Action::Reload: later([](WebView& view) { view.reload(false); }); return true;
    case Shortcut::Action::HardReload: later([](WebView& view) { view.reload(true); }); return true;
    case Shortcut::Action::Back: later([](WebView& view) { view.back(); }); return true;
    case Shortcut::Action::Forward: later([](WebView& view) { view.forward(); }); return true;
    case Shortcut::Action::DevTools: later([](WebView& view) { view.openDevTools(); }); return true;
    case Shortcut::Action::Swallow: return true;
    default: return false;
    }
}

} // namespace hub
