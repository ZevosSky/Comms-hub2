/**
 * @file LivePage.cpp
 * @brief Page rules (navigation, message boxes, file choosers), the page widget, and orderly teardown.
 */
#include "engine/qtwebengine/LivePage.h"

#include "core/UrlPolicy.h"
#include "engine/qtwebengine/DevToolsWindow.h"
#include "engine/qtwebengine/FullScreenWindow.h"
#include "engine/qtwebengine/PageMenu.h"
#include "engine/qtwebengine/ProfileHost.h"

#include <QChildEvent>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QKeyEvent>
#include <QVBoxLayout>
#include <QWebEngineNavigationRequest>
#include <QtWebEngineCoreVersion>

#include <algorithm>
#include <optional>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxMessageLength = 2000;
constexpr int JustUsedMs = 5000;

/** Schemes that mean something inside a browser. They are never handed to the app, let alone to the desktop. */
bool isInternalScheme(const QString& scheme)
{
    static constexpr QLatin1StringView internal[] = {
        "about"_L1, "blob"_L1, "chrome"_L1, "chrome-devtools"_L1, "chrome-error"_L1, "chrome-extension"_L1, "chrome-untrusted"_L1,
        "content"_L1, "data"_L1, "devtools"_L1, "file"_L1, "filesystem"_L1, "http"_L1, "https"_L1, "javascript"_L1, "qrc"_L1,
        "view-source"_L1, "ws"_L1, "wss"_L1,
    };
    return std::ranges::any_of(internal, [&](QLatin1StringView entry) { return scheme == entry; });
}

/** What may load inside the app. A blob: or data: page has no address of its own, so it could pass for any other. */
bool mayLoad(const QUrl& url, bool mainFrame)
{
    if (url::isWeb(url)) { return true; }
    const QString scheme = url.scheme();
    if (scheme == "about"_L1) { return url.path() == "blank"_L1 || (!mainFrame && url.path() == "srcdoc"_L1); }
    return !mainFrame && (scheme == "blob"_L1 || scheme == "data"_L1);
}

/**
 * Asks for the function and not for the version: Qt WebEngine 6.10 writes its own number as 0x0601002, which is larger than
 * that of 6.12. A template, because only there may the missing function be named.
 */
template <typename Request>
std::optional<bool> isUserInitiated(const Request& request)
{
    if constexpr (requires { request.isUserInitiated(); }) { return request.isUserInitiated(); }
    // Older engines do not say. Chromium also calls a script's own navigation a clicked link, so there is no telling.
    else { return std::nullopt; }
}

} // namespace

// --- GuestPage -------------------------------------------------------------------------------------------------------

GuestPage::GuestPage(LivePage& live, QWebEngineProfile& profile) : QWebEnginePage(&profile), m_live(live)
{
    m_clock.start();
    connect(this, &QWebEnginePage::navigationRequested, this, &GuestPage::checkNavigation);
}

void GuestPage::checkNavigation(QWebEngineNavigationRequest& request)
{
    using Request = QWebEngineNavigationRequest;

    const LivePage::Busy busy(m_live);
    const QUrl url = request.url();
    const bool mainFrame = request.isMainFrame();
    const std::optional<bool> known = isUserInitiated(request);
    const bool userInitiated = known.value_or(m_live.view().wasJustUsed());

    if (!mayLoad(url, mainFrame))
    {
        // Rejected before anyone is asked: Qt WebEngine opens an accepted foreign scheme with the desktop's own handler.
        request.reject();
        if (!m_live.delegate() || isInternalScheme(url.scheme())) { return; }
        // A frame, often an advert, gets no say in what the desktop opens unless the user clicked there. That takes the
        // engine's word: the last click may have been anywhere in the page.
        if (mainFrame || known.value_or(false)) { m_live.delegate()->externalLink(*m_live.webView(), url, userInitiated); }
        return;
    }
    if (!mainFrame) { return; }

    // Our own load(), back, forward and reload are not the page's. A redirect may be: location.replace() and a page's own
    // refresh count as one, like a server's.
    const Request::NavigationType type = request.navigationType();
    const bool startedByPage = type == Request::LinkClickedNavigation || type == Request::FormSubmittedNavigation
                            || type == Request::RedirectNavigation || type == Request::OtherNavigation;
    const bool agreedBefore = !m_expected.isEmpty() && url == m_expected;
    m_expected.clear();
    if (startedByPage && !agreedBefore && m_live.delegate() && url::isWeb(url)
        && !m_live.delegate()->allowNavigation(*m_live.webView(), url, userInitiated))
    {
        request.reject();
        return;
    }
    m_destination = url;
}

QWebEnginePage* GuestPage::createWindow(WebWindowType)
{
    // Reached only when newWindowRequested went unanswered, and that means no.
    return nullptr;
}

QStringList GuestPage::chooseFiles(FileSelectionMode mode, const QStringList& oldFiles, const QStringList& acceptedMimeTypes)
{
    const LivePage::Busy busy(m_live);
    const QStringList files = QWebEnginePage::chooseFiles(mode, oldFiles, acceptedMimeTypes);
    return m_live.delegate() ? files : QStringList();
}

/**
 * A page may show a few boxes in a row. One that goes on gets silence until it has loaded something else. A page nobody
 * looks at gets none: its box would lie over another app and look like that app's.
 */
bool GuestPage::mayShowMessage()
{
    if (m_messagesMuted || !m_live.delegate() || !m_live.view().isVisible()) { return false; }
    m_messagesMuted = !m_messages.take(QString(), m_clock.elapsed());
    return !m_messagesMuted;
}

void GuestPage::javaScriptAlert(const QUrl& origin, const QString& message)
{
    const LivePage::Busy busy(m_live);
    if (mayShowMessage()) { QWebEnginePage::javaScriptAlert(origin, message.left(MaxMessageLength)); }
}

bool GuestPage::javaScriptConfirm(const QUrl& origin, const QString& message)
{
    const LivePage::Busy busy(m_live);
    if (mayShowMessage()) { return QWebEnginePage::javaScriptConfirm(origin, message.left(MaxMessageLength)); }
    // "Leave this page?" comes through here as well. A page that has been silenced must not hold the user there.
    static const QString leave = QCoreApplication::translate("QWebEnginePage",
        "Are you sure you want to leave this page? Changes that you made may not be saved.");
    return message == leave;
}

bool GuestPage::javaScriptPrompt(const QUrl& origin, const QString& message, const QString& defaultValue, QString* result)
{
    const LivePage::Busy busy(m_live);
    return mayShowMessage()
        && QWebEnginePage::javaScriptPrompt(origin, message.left(MaxMessageLength), defaultValue.left(MaxMessageLength), result);
}

void GuestPage::javaScriptConsoleMessage(JavaScriptConsoleMessageLevel, const QString&, int, const QString&)
{
    // The default prints it. Pages log private things, and stderr of a desktop app ends up in the system journal.
}

// --- PageView --------------------------------------------------------------------------------------------------------

PageView::PageView(LivePage& live) : m_live(live)
{
    setPage(&live.page());
}

void PageView::childEvent(QChildEvent* event)
{
    // The engine draws in a child widget, which is what gets the keyboard, and may replace it.
    if (event->added() && event->child()->isWidgetType()) { event->child()->installEventFilter(this); }
    QWebEngineView::childEvent(event);
}

bool PageView::wasJustUsed() const
{
    return m_lastInput.isValid() && m_lastInput.elapsed() < JustUsedMs;
}

bool PageView::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type())
    {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::TouchEnd: m_lastInput.start(); break;
    default: break;
    }
    if (event->type() == QEvent::KeyPress && m_live.delegate())
    {
        const LivePage::Busy busy(m_live);
        const auto* press = static_cast<QKeyEvent*>(event);
        if (m_live.delegate()->keyPressed(*m_live.webView(), press->key(), press->modifiers(), press->isAutoRepeat())) { return true; }
        if (press->key() == Qt::Key_Escape && m_live.isFullScreen())
        {
            // The user can always get out; the page is not asked.
            m_live.page().triggerAction(QWebEnginePage::ExitFullScreen);
            m_live.setFullScreen(false);
            return true;
        }
    }
    return QWebEngineView::eventFilter(watched, event);
}

void PageView::contextMenuEvent(QContextMenuEvent* event)
{
    if (m_live.delegate()) { showPageMenu(m_live, event->globalPos()); }
    event->accept();
}

// --- LivePage --------------------------------------------------------------------------------------------------------

LivePage::LivePage(std::shared_ptr<ProfileHost> profile, WebView& webView, WebViewDelegate& delegate, const QString& serviceName)
    : m_profile(std::move(profile)),
      m_page(std::make_unique<GuestPage>(*this, m_profile->profile())),
      m_container(std::make_unique<QWidget>()),
      m_view(std::make_unique<PageView>(*this)),
      m_webView(&webView),
      m_delegate(&delegate),
      m_serviceName(serviceName)
{
    auto* layout = new QVBoxLayout(m_container.get());
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_view.get());
    m_container->setFocusProxy(m_view.get());
    m_profile->addPage(*this);
}

LivePage::~LivePage()
{
    m_profile->removePage(*this); // For a page that never got as far as retire().
    setFullScreen(false);         // The full-screen window would delete the view it holds.
}

LivePage::Busy::~Busy()
{
    // Not deleted here: the engine code that made the call still has to return through its own objects.
    if (--m_page.m_calls == 0 && m_page.m_retired) { m_page.deleteLater(); }
}

void LivePage::retire(std::unique_ptr<LivePage> page)
{
    page->m_webView = nullptr;
    page->m_delegate = nullptr;
    page->m_profile->removePage(*page);
    page->m_devTools.reset();
    page->setFullScreen(false);
    page->m_container->hide();
    page->m_container->setParent(nullptr);
    if (page->m_calls == 0) { return; } // Destroyed with the parameter.

    page->m_retired = true;
    // An open dialog is what keeps the call from returning. All of them belong to the page's widget.
    for (QDialog* dialog : page->m_container->findChildren<QDialog*>()) { dialog->reject(); }
    // Nothing is stopped or loaded here: the engine may be in the middle of just that.
    static_cast<void>(page.release()); // The last Busy deletes it.
}

void LivePage::setFullScreen(bool on)
{
    if (on == isFullScreen()) { return; }
    if (on)
    {
        m_fullScreen = std::make_unique<FullScreenWindow>(*m_view, *m_container, url::originOf(m_page->url()));
        connect(m_fullScreen.get(), &FullScreenWindow::leaveRequested, this, [this]
        {
            m_page->triggerAction(QWebEnginePage::ExitFullScreen);
            setFullScreen(false);
        }, Qt::QueuedConnection);
    }
    else
    {
        m_container->layout()->addWidget(m_view.get());
        m_view->show();
        m_fullScreen.reset();
    }
    m_view->setFocus(Qt::OtherFocusReason);
}

void LivePage::openDevTools()
{
    if (!m_devTools)
    {
        m_devTools = std::make_unique<DevToolsWindow>(*m_page, m_serviceName);
        connect(m_devTools.get(), &DevToolsWindow::closed, this, [this] { m_devTools.reset(); }, Qt::QueuedConnection);
    }
    m_devTools->show();
    m_devTools->raise();
    m_devTools->activateWindow();
}

void LivePage::downloadStarted()
{
    if (m_committed || m_profile->pages().constFirst() == this) { return; }
    // Later: the engine is still in the middle of turning this page's navigation into the download.
    QMetaObject::invokeMethod(this, [this]
    {
        const Busy busy(*this);
        if (m_delegate) { m_delegate->closeRequested(*m_webView); }
    }, Qt::QueuedConnection);
}

} // namespace hub
