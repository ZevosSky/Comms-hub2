/**
 * @file LivePage.cpp
 * @brief Page rules (navigation, message boxes, file choosers), the page widget, and orderly teardown.
 */
#include "engine/qtwebengine/LivePage.h"

#include "boxes/Box.h"
#include "boxes/InputHold.h"
#include "core/UrlPolicy.h"
#include "engine/qtwebengine/DevToolsWindow.h"
#include "engine/qtwebengine/FullScreenWindow.h"
#include "engine/qtwebengine/PageMenu.h"
#include "engine/qtwebengine/PrintJob.h"
#include "engine/qtwebengine/ProfileHost.h"

#include <QApplication>
#include <QChildEvent>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QEventLoop>
#include <QKeyEvent>
#include <QPointer>
#include <QScopedValueRollback>
#include <QTimer>
#include <QVBoxLayout>
#include <QWebEngineNavigationRequest>
#include <QWebEngineSettings>
#include <QtWebEngineCoreVersion>

#include <algorithm>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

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

/** What a page may act upon as the user's wish. The Ctrl of one of the app's shortcuts comes first, by itself, and is none. */
bool isMeantForPage(const QEvent& event)
{
    if (event.type() == QEvent::KeyPress)
    {
        static constexpr int none[] = { Qt::Key_Control, Qt::Key_Shift, Qt::Key_Alt, Qt::Key_AltGr, Qt::Key_Meta };
        return std::ranges::find(none, static_cast<const QKeyEvent&>(event).key()) == std::ranges::end(none);
    }
    return event.type() == QEvent::MouseButtonPress || event.type() == QEvent::MouseButtonRelease || event.type() == QEvent::TouchEnd;
}

/** Somebody is at the page, or it changes its size before somebody's eyes. */
bool isUse(QEvent::Type type)
{
    switch (type)
    {
    case QEvent::KeyPress:
    case QEvent::InputMethod:
    case QEvent::Enter:
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::Wheel:
    case QEvent::NativeGesture:
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::DragEnter:
    case QEvent::DragMove:
    case QEvent::Drop:
    case QEvent::Resize: return true;
    default: return false;
    }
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

GuestPage::GuestPage(LivePage& live, QWebEngineProfile& profile)
    : QWebEnginePage(&profile),
      m_live(live),
      m_messages({ .name = live.serviceName(), .url = [this] { return url(); }, .isInFront = [this] { return m_live.delegate() && m_live.isOnScreen(); },
                   .widget = [this] { return &m_live.container(); }, .leaveFullScreen = [this] { m_live.leaveFullScreen(); },
                   // Each of these waits in a loop inside that of the one before, so the last has to be answered first.
                   .modality = Qt::ApplicationModal },
                 [this] { return m_clock.elapsed(); })
{
    m_clock.start();
    connect(this, &QWebEnginePage::navigationRequested, this, &GuestPage::checkNavigation);
    connect(this, &QWebEnginePage::loadStarted, this, [this] { m_wasRefused = false; });
    // By now the page has arrived, or it never will: a server may answer with nothing or with a download.
    connect(this, &QWebEnginePage::loadFinished, this, [this](bool ok)
    {
        m_destination.clear();
        m_isLeaving = false;
        if (ok || m_givenUp.isEmpty()) { m_givenUp.clear(); return; }
        // Later: the app has yet to hear that nothing came.
        QMetaObject::invokeMethod(this, [this] { if (m_live.delegate() && !m_givenUp.isEmpty()) { load(std::exchange(m_givenUp, {})); } },
                                  Qt::QueuedConnection);
    });
}

void GuestPage::documentChanged()
{
    m_messages.documentChanged();
    m_givenUp.clear();
    m_isLeaving = false;
    m_isRepeatable = m_nextIsRepeatable;
}

void GuestPage::appReloads(bool withForm)
{
    m_messages.appNavigates(withForm);
    m_holdsForm = !withForm;
}

void GuestPage::empty()
{
    m_isEmpty = true;
    setVisible(false); // The engine empties no page that is in view.
    setLifecycleState(LifecycleState::Discarded);
}

bool GuestPage::event(QEvent* event)
{
    // The calls that are queued for the page itself, such as a question to share the screen, are about the site that is gone.
    return (m_isEmpty && event->type() == QEvent::MetaCall) || QWebEnginePage::event(event);
}

void GuestPage::checkNavigation(QWebEngineNavigationRequest& request)
{
    using Request = QWebEngineNavigationRequest;

    const LivePage::Busy busy(m_live);
    const QUrl url = request.url();
    const bool mainFrame = request.isMainFrame();
    const std::optional<bool> known = isUserInitiated(request);
    const bool userInitiated = known.value_or(m_live.view().wasJustUsed());
    if (mainFrame)
    {
        // Until the end of this function says otherwise.
        m_wasRefused = true;
        m_isLeaving = false;
    }

    if (!mayLoad(url, mainFrame))
    {
        // Rejected before anyone is asked: Qt WebEngine opens an accepted foreign scheme with the desktop's own handler.
        request.reject();
        if (!m_live.delegate()) { return; }
        // Pages show documents this way. The app can only say that it is refused, and close a window that stays empty.
        if (mainFrame && url.scheme() == "blob"_L1)
        {
            m_live.delegate()->allowNavigation(*m_live.webView(), url, userInitiated);
            return;
        }
        if (isInternalScheme(url.scheme())) { return; }
        // A frame, often an advert, gets no say in what the desktop opens unless the user clicked there. That takes the
        // engine's word: the last click may have been anywhere in the page.
        if (mainFrame || known.value_or(false)) { m_live.delegate()->externalLink(*m_live.webView(), url, userInitiated); }
        return;
    }
    if (!mainFrame) { return; }

    // Our own load(), back, forward and reload are not the page's. A redirect may be: location.replace() and a page's own
    // refresh count as one, like a server's.
    const Request::NavigationType type = request.navigationType();
    // Only here the engine tells for sure. When a form is sent, one that only searches looks like one that orders something,
    // and one that a server answers with another address like one that it answers itself.
    if (type == Request::ReloadNavigation && std::exchange(m_holdsForm, false) && request.hasFormData())
    {
        request.reject();
        emit formHeld();
        return;
    }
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
    if (type == Request::LinkClickedNavigation && m_live.isNeededForPrint())
    {
        // Elsewhere print() returns when the box is gone, and a script goes on to the next page right after it.
        m_live.goAfterPrint(url);
        // After a press the engine gives up another page that is on its way for this wish. That one was meant, so it is loaded again.
        if (m_live.isPrintOld() && m_nextIsRepeatable) { m_givenUp = m_destination; }
        request.reject();
        return;
    }
    m_live.noteLeaving();
    m_givenUp.clear();
    m_wasRefused = false;
    m_isLeaving = true;
    m_live.view().stopCopying();
    m_destination = url;
    // A reload and a redirect may pass a form on.
    if (type != Request::ReloadNavigation && type != Request::RedirectNavigation)
    {
        m_nextIsRepeatable = type == Request::LinkClickedNavigation || type == Request::TypedNavigation;
    }
}

QWebEnginePage* GuestPage::createWindow(WebWindowType)
{
    // Reached only when newWindowRequested went unanswered, and that means no.
    return nullptr;
}

QStringList GuestPage::chooseFiles(FileSelectionMode mode, const QStringList& oldFiles, const QStringList& acceptedMimeTypes)
{
    const LivePage::Busy busy(m_live);
    m_live.leaveFullScreen();                               // The box belongs to the window behind it.
    // The box is made and run in there.
    QTimer::singleShot(0, &m_live.view(), [] { if (QWidget* box = QApplication::activeModalWidget()) { new InputHold(*box); } });
    const QStringList files = QWebEnginePage::chooseFiles(mode, oldFiles, acceptedMimeTypes);
    if (!m_live.delegate() || files.isEmpty()) { return {}; }
    return mode != FileSelectUploadFolder || mayHaveFolder(files.constFirst()) ? files : QStringList();
}

/** The box for folders opens in one, often the home folder, so a single key press is enough to choose it. */
bool GuestPage::mayHaveFolder(const QString& folder)
{
    Box box(m_live.serviceName(), u"Upload every file in this folder?"_s,
            u"%1\n\nThe page in %2 gets all of them, also hidden ones and those in the folders inside it."_s
                .arg(QDir::toNativeSeparators(folder), m_live.serviceName()), { u"Cancel"_s, u"Upload"_s }, &m_live.container());
    box.setWarning();
    box.setAskedByPage();
    return box.exec() == 1 && m_live.delegate();
}

/** The engine waits for these to return, and the page with it. */
PageMessages::Answer GuestPage::ask(const PageMessages::Message& message)
{
    const LivePage::Busy busy(m_live);
    std::optional<PageMessages::Answer> answer;
    QEventLoop waiting;
    m_messages.ask(message, [&](const PageMessages::Answer& given)
    {
        answer = given;
        waiting.quit();
    });
    if (!answer) { waiting.exec(QEventLoop::DialogExec); }
    if (!answer) { m_messages.withdraw(); }                 // Every loop ends with the program.
    return answer.value_or(PageMessages::Answer());
}

void GuestPage::javaScriptAlert(const QUrl& origin, const QString& message)
{
    ask({ PageMessages::Kind::Alert, origin, message, {} });
}

bool GuestPage::javaScriptConfirm(const QUrl& origin, const QString& message)
{
    // "Leave this page?" comes through here as well.
    static const QString leave = QCoreApplication::translate("QWebEnginePage",
        "Are you sure you want to leave this page? Changes that you made may not be saved.");
    return ask({ message == leave ? PageMessages::Kind::Leave : PageMessages::Kind::Confirm, origin, message, {} }).yes;
}

bool GuestPage::javaScriptPrompt(const QUrl& origin, const QString& message, const QString& defaultValue, QString* result)
{
    const PageMessages::Answer answer = ask({ PageMessages::Kind::Prompt, origin, message, defaultValue });
    if (answer.yes) { *result = answer.text; }
    return answer.yes;
}

void GuestPage::javaScriptConsoleMessage(JavaScriptConsoleMessageLevel, const QString&, int, const QString&)
{
    // The default prints it. Pages log private things, and stderr of a desktop app ends up in the system journal.
}

// --- PageView --------------------------------------------------------------------------------------------------------

PageView::PageView(LivePage& live) : m_live(live)
{
    setPage(&live.page());
    m_copying.setSingleShot(true);
    m_copying.setInterval(JustUsedMs);
    connect(&m_copying, &QTimer::timeout, this, [this] { allowCopying(false); });
    connect(&live.page(), &QWebEnginePage::visibleChanged, this, [this](bool visible) { if (!visible) { stopCopying(); } });
    // Later, because it comes from the middle of the engine's own work.
    connect(&m_gate, &FrameGate::held, this, [this] { if (m_live.webView()) { emit m_live.webView()->pictureHeld(); } }, Qt::QueuedConnection);
}

void PageView::childEvent(QChildEvent* event)
{
    // The engine draws in a child widget, which is what gets the keyboard, and may replace it.
    if (event->added() && event->child()->isWidgetType()) { event->child()->installEventFilter(this); }
    QWebEngineView::childEvent(event);
}

bool PageView::wasUsedWithin(int ms) const
{
    return m_lastInput.isValid() && m_lastInput.elapsed() < ms;
}

bool PageView::wasJustUsed() const
{
    return wasUsedWithin(JustUsedMs);
}

bool PageView::takePress()
{
    return std::exchange(m_isPressed, false) && wasJustUsed();
}

void PageView::noteInput(const QEvent& event)
{
    m_lastInput.start();
    const bool isRepeated = event.type() == QEvent::KeyPress && static_cast<const QKeyEvent&>(event).isAutoRepeat();
    if (event.type() != QEvent::MouseButtonRelease && !isRepeated) { m_isPressed = true; }
    // "Copy link" and the like. The engine does not ask for a click itself, so a page gets this only for as long as a browser
    // would let it. Not set again while it is on: each time the engine sends all settings to the page.
    if (m_live.page().isLeaving()) { return; }
    if (!m_copying.isActive()) { allowCopying(true); }
    m_copying.start();
}

/** More than isMeantForPage(): a pointer that moves over the page is somebody who looks at it. */
void PageView::noteUse()
{
    constexpr int OftenMs = 200;
    if ((m_lastUse.isValid() && m_lastUse.elapsed() < OftenMs) || !m_live.webView()) { return; }
    m_lastUse.start();
    emit m_live.webView()->used();
}

void PageView::stopCopying()
{
    if (!m_copying.isActive()) { return; }
    m_copying.stop();
    allowCopying(false);
}

void PageView::allowCopying(bool allow)
{
    m_live.page().settings()->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard, allow);
}

bool PageView::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == &m_live.container())
    {
        // The engine passes on what the page has no use for. The app has had this one before the page, see pressFind().
        const bool returned = event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->keyCombination() == (Qt::CTRL | Qt::Key_F);
        if (returned) { event->accept(); }
        return returned;
    }
    if (event->type() == QEvent::KeyPress && m_live.delegate() && !m_forPageOnly)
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
    // Not a key that the app has just kept for itself, and there may be no page any more.
    if (m_live.delegate() && isMeantForPage(*event)) { noteInput(*event); }
    if (isUse(event->type())) { noteUse(); }                // Before the page gets it, so that its answer is quick already.
    return QWebEngineView::eventFilter(watched, event);
}

void PageView::pressFind()
{
    constexpr quint32 PlaceOnKeyboard = 41; // What X11 and Wayland call the key marked F. Some pages go by it.
    const QPointer<QWidget> target(focusProxy());
    const QScopedValueRollback forPageOnly(m_forPageOnly, true);
    for (const QEvent::Type type : { QEvent::KeyPress, QEvent::KeyRelease })
    {
        QKeyEvent key(type, Qt::Key_F, Qt::ControlModifier, PlaceOnKeyboard, 0, 0, u"\x06"_s);
        if (target) { QCoreApplication::sendEvent(target, &key); }
    }
}

void PageView::contextMenuEvent(QContextMenuEvent* event)
{
    if (m_live.delegate()) { showPageMenu(m_live, event->globalPos()); }
    event->accept();
}

// --- LivePage --------------------------------------------------------------------------------------------------------

LivePage::LivePage(std::shared_ptr<ProfileHost> profile, WebView& webView, WebViewDelegate& delegate, const QString& serviceName)
    : m_serviceName(serviceName),
      m_profile(std::move(profile)),
      m_page(std::make_unique<GuestPage>(*this, m_profile->profile())),
      m_container(std::make_unique<QWidget>()),
      m_view(std::make_unique<PageView>(*this)),
      m_webView(&webView),
      m_delegate(&delegate)
{
    m_container->installEventFilter(m_view.get());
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
    emit m_profile->pageGone();
}

LivePage::Busy::~Busy()
{
    if (--m_page.m_calls > 0 || !std::exchange(m_page.m_retired, false)) { return; } // Once: another call may still come.
    // Not ended here: the engine code that made the call still has to return through its own objects. With deleteLater(),
    // because that works even when the program is ending and no other queued call would arrive.
    auto* returned = new QObject;
    connect(returned, &QObject::destroyed, [page = &m_page] { end(std::unique_ptr<LivePage>(page)); });
    returned->deleteLater();
}

void LivePage::retire(std::unique_ptr<LivePage> page)
{
    page->m_webView = nullptr;
    page->m_delegate = nullptr;
    page->m_profile->removePage(*page);
    page->m_devTools.reset();
    if (page->m_print && !page->m_print->isRunning()) { page->m_print.reset(); }
    if (page->m_print) { page->m_print->pageClosed(); }
    page->setFullScreen(false);
    page->m_container->hide();
    page->m_container->setParent(nullptr);
    if (page->m_calls == 0)
    {
        end(std::move(page));
        return;
    }

    page->m_retired = true;
    // An open dialog is what keeps the call from returning. All of them belong to the page's widget.
    for (QDialog* dialog : page->m_container->findChildren<QDialog*>()) { dialog->reject(); }
    // Nothing is stopped or loaded here: the engine may be in the middle of just that.
    static_cast<void>(page.release()); // The last Busy ends it.
}

/**
 * Qt WebEngine announces a download with a queued call that uses the page without asking whether it still exists. So the
 * page is emptied first, so that nothing new can be queued, and destroyed after such a call has arrived. When the program
 * ends, that is in the engine's destructor.
 */
void LivePage::end(std::unique_ptr<LivePage> page)
{
    // Dialogs and menus go with these, and with them the engine's requests, which need the page as it is.
    page->m_view.reset();
    page->m_container.reset();
    page->m_page->empty();
    page.release()->deleteLater();
}

bool LivePage::isOnScreen() const
{
    return isInFront(*m_container, m_fullScreen ? m_view.get() : nullptr);
}

void LivePage::setFullScreen(bool on, const QUrl& origin)
{
    if (on == isFullScreen()) { return; }
    if (on)
    {
        m_fullScreen = std::make_unique<FullScreenWindow>(*m_view, *m_container, url::originOf(origin));
        connect(m_fullScreen.get(), &FullScreenWindow::leaveRequested, this, &LivePage::leaveFullScreen, Qt::QueuedConnection);
        if (m_webView) { emit m_webView->fullScreenChanged(true); }
    }
    else
    {
        m_container->layout()->addWidget(m_view.get());
        m_view->show();
        m_fullScreen->disconnect(this);
        // While that window is still there, so that the keyboard goes from it to the page's host and not to another program.
        if (m_webView) { emit m_webView->fullScreenChanged(false); }
        m_fullScreen.reset();
    }
    m_view->setFocus(Qt::OtherFocusReason);
}

void LivePage::leaveFullScreen()
{
    if (!isFullScreen()) { return; }
    m_page->triggerAction(QWebEnginePage::ExitFullScreen);
    setFullScreen(false);
}

void LivePage::setGround(const QColor& ground)
{
    m_ground = ground;
    if (!m_isOnPaper) { m_page->setBackgroundColor(ground); }
}

void LivePage::setOnPaper(bool on)
{
    m_isOnPaper = on;
    m_page->setBackgroundColor(on ? QColor(Qt::white) : m_ground);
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

void LivePage::print(const std::optional<QWebEngineFrame>& frame)
{
    if (m_print) { return; }
    m_print = std::make_unique<PrintJob>(*this, frame);
    m_isPrintOld = false; // This document may have come just now, before anyone was told.
    connect(m_print.get(), &PrintJob::finished, this, [this]
    {
        const Busy busy(*this); // The job may be all that keeps this page.
        m_print.reset();
        if (const QUrl next = std::exchange(m_afterPrint, {}); m_delegate && !next.isEmpty()) { m_page->load(next); }
        emit printed();
    }, Qt::QueuedConnection);
}

bool LivePage::isNeededForPrint() const
{
    return m_print && !m_print->isHandedOver();
}

void LivePage::noteCommit()
{
    m_committed = true;
    if (!m_print || !m_isPrintOld) { return; }
    m_afterPrint.clear();                                   // The old page may have wanted to go on up to now.
    m_print->pageReplaced();
}

void LivePage::noteLeaving()
{
    m_afterPrint.clear();
    m_isPrintOld = m_print != nullptr;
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
