/**
 * @file QtWebView.cpp
 * @brief WebView on Qt WebEngine.
 */
#include "engine/qtwebengine/QtWebView.h"

#include "boxes/Box.h"
#include "boxes/SecurityKeyBox.h"
#include "core/UrlPolicy.h"
#include "engine/common/SignInDialog.h"
#include "engine/qtwebengine/GuestQuery.h"
#include "engine/qtwebengine/LivePage.h"
#include "engine/qtwebengine/PrintJob.h"
#include "engine/qtwebengine/ProfileHost.h"
#include "engine/qtwebengine/ScreenPicker.h"
#include "engine/qtwebengine/SecurityKeyRequest.h"
#include "platform/UserHere.h"

#include <QAction>
#include <QAuthenticator>
#include <QGuiApplication>
#include <QStyleHints>
#include <QTimer>
#include <QWebEngineCertificateError>
#include <QWebEngineClientCertificateSelection>
#include <QWebEngineDesktopMediaRequest>
#include <QWebEngineFileSystemAccessRequest>
#include <QWebEngineFindTextResult>
#include <QWebEngineFullScreenRequest>
#include <QWebEngineHistory>
#include <QWebEngineLoadingInfo>
#include <QWebEngineNavigationRequest>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePermission>
#include <QWebEngineProfile>
#include <QWebEngineRegisterProtocolHandlerRequest>
#include <QWebEngineScript>
#include <QWebEngineSettings>
#include <QWebEngineWebAuthUxRequest>

#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr double MinimumZoom = 0.5;
constexpr double MaximumZoom = 2.0;
constexpr int MaxFindLength = 500;
constexpr int MaxTitleLength = 1000;

std::optional<Permission> permissionFor(QWebEnginePermission::PermissionType type)
{
    using Type = QWebEnginePermission::PermissionType;
    switch (type)
    {
    case Type::MediaAudioCapture: return Permission::Microphone;
    case Type::MediaVideoCapture: return Permission::Camera;
    case Type::MediaAudioVideoCapture: return Permission::CameraAndMicrophone;
    case Type::Notifications: return Permission::Notifications;
    case Type::ClipboardReadWrite: return Permission::ClipboardRead;
    case Type::DesktopVideoCapture: // Not a question: see handlePermission().
    case Type::DesktopAudioVideoCapture:
    case Type::Geolocation:
    case Type::MouseLock:
    case Type::LocalFontsAccess:
    case Type::Unsupported: break;
    }
    return std::nullopt;
}

/** Chromium's ERR_ABORTED: replaced by another load, stopped, or turned into a download. Not a failure to report. */
bool wasAborted(const QWebEngineLoadingInfo& info)
{
    return info.status() == QWebEngineLoadingInfo::LoadStoppedStatus || info.errorCode() == -3;
}

LoadFailure failureKind(const QWebEngineLoadingInfo& info)
{
    // Chromium's net_error_list.h: these are about the connection too, though they are numbered as general or as HTTP errors.
    // Timed out, socket not connected, network changed; then empty response, I/O suspended, and connections that broke off:
    // HTTP/2 protocol, refused stream and ping, QUIC protocol.
    constexpr std::array NetworkCodes { -7, -15, -21, -324, -331, -337, -351, -352, -356 };
    constexpr int TooManyRedirects = -310;

    switch (info.errorDomain())
    {
    case QWebEngineLoadingInfo::CertificateErrorDomain: return LoadFailure::Certificate;
    case QWebEngineLoadingInfo::ConnectionErrorDomain:
    case QWebEngineLoadingInfo::DnsErrorDomain: return LoadFailure::Network;
    default: break;
    }
    if (info.errorCode() == TooManyRedirects) { return LoadFailure::Redirects; }
    return std::ranges::find(NetworkCodes, info.errorCode()) != NetworkCodes.end() ? LoadFailure::Network : LoadFailure::Other;
}

QString describe(QWebEnginePage::RenderProcessTerminationStatus status, int exitCode)
{
    switch (status)
    {
    case QWebEnginePage::NormalTerminationStatus: return u"The page's process ended."_s;
    case QWebEnginePage::AbnormalTerminationStatus: return u"The page's process ended with code %1."_s.arg(exitCode);
    case QWebEnginePage::CrashedTerminationStatus: return u"The page crashed (code %1)."_s.arg(exitCode);
    case QWebEnginePage::KilledTerminationStatus: return u"The page's process was stopped, perhaps to free memory (code %1)."_s.arg(exitCode);
    }
    return u"The page's process is gone."_s;
}

/**
 * What a window.open() needs until it is answered. The engine's request exists only while its signal is delivered, so
 * only an answer given then can keep window.opener.
 */
struct WindowOffer
{
    QWebEngineNewWindowRequest* request = nullptr;
    bool used = false;
};

/**
 * One permission question. Destroying it unanswered is a no. The view owns it and not whoever has to answer: the engine's
 * request to share the screen reaches for its page when its last copy goes, so no copy may outlive the page.
 */
class Answer final : public QObject
{
public:
    Answer(QObject& owner, std::function<void(bool)> settle) : QObject(&owner), m_settle(std::move(settle)) {}
    ~Answer() override { give(false); }

    void give(bool allow)
    {
        if (const std::function<void(bool)> settle = std::exchange(m_settle, nullptr)) { settle(allow); }
    }

private:
    std::function<void(bool)> m_settle;
};

/** Whether the engine will find no screen to share. It judges by the same two variables, whatever Qt itself draws with. */
bool sharingNeedsPipeWire()
{
#ifdef COMMSHUB_NO_PIPEWIRE
    return qgetenv("XDG_SESSION_TYPE").startsWith("wayland") && qEnvironmentVariableIsSet("WAYLAND_DISPLAY");
#else
    return false;
#endif
}

void explainMissingPipeWire(QWidget& parent, const QString& serviceName)
{
    if (parent.findChild<Box*>(u"noPipeWire"_s)) { return; }
    auto* box = new Box(u"Share your screen"_s, u"%1 can't share your screen here"_s.arg(serviceName),
                        u"This desktop uses Wayland, where sharing needs PipeWire, and the browser engine in this copy of "
                         "Comms Hub was built without it. To share your screen, open the app in your web browser."_s, { u"OK"_s }, &parent);
    box->setObjectName(u"noPipeWire"_s);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::WindowModal);
    box->setAskedByPage();
    box->show();
}

/** The engine's first pictures are black, whatever ground it was given. Until the page has drawn, this lies over them in the colour of that ground. */
class Cover final : public QWidget
{
public:
    explicit Cover(QWidget& container) : QWidget(&container)
    {
        setObjectName(u"cover"_s);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAutoFillBackground(true);
        container.installEventFilter(this);
    }

    void setShown(bool shown)
    {
        setGeometry(parentWidget()->rect());
        setVisible(shown);
        raise();                                            // The view may have been away, in a window of its own.
    }

protected:
    bool eventFilter(QObject* container, QEvent* event) override
    {
        if (event->type() == QEvent::Resize) { setGeometry(parentWidget()->rect()); }
        return QWidget::eventFilter(container, event);
    }
};

/** For scripts that end with a number. */
auto askerOf(LivePage& live)
{
    return [&live](const QString& script, std::function<void(int)> answer)
    {
        live.page().runJavaScript(script, QWebEngineScript::ApplicationWorld, [answer = std::move(answer)](const QVariant& number) { answer(number.toInt()); });
    };
}

} // namespace

QtWebView::QtWebView(std::shared_ptr<ProfileHost> profile, const Service& service, WebViewDelegate& delegate)
    : m_delegate(delegate),
      m_live(std::make_unique<LivePage>(std::move(profile), *this, delegate, service.name)),
      m_async(std::make_unique<QObject>()), m_ground(makeGround()), m_refusal(makeRefusalWatch()), m_signInWatch(service)
{
    m_clock.start();
    connectPage();
    setZoom(service.zoom);
}

QtWebView::~QtWebView()
{
    // Nothing that is still under way may call back from here on, not even while the page is being destroyed. Questions
    // that are still open end here with a no.
    m_async.reset();
    if (m_signInWatch.hasLeft()) { m_live->profile().signInLeft(); }
    LivePage::retire(std::move(m_live));
}

/** Connects a page signal. While the handler runs, the app may destroy this view: nothing here is touched after it. */
template <typename Signal, typename Handler>
void QtWebView::onPage(Signal signal, Handler handler)
{
    connect(&m_live->page(), signal, m_async.get(), [live = m_live.get(), handler](auto&&... arguments)
    {
        const LivePage::Busy busy(*live);
        handler(std::forward<decltype(arguments)>(arguments)...);
    });
}

PageGround* QtWebView::makeGround()
{
    PageGround::Page page;
    page.setGround = [live = m_live.get(), cover = new Cover(m_live->container())](const QColor& ground, bool drawn)
    {
        live->setGround(ground);
        cover->setShown(!drawn);
    };
    page.ask = askerOf(*m_live);
    auto* ground = new PageGround(std::move(page), m_async.get());
    ground->setVisible(m_live->page().isVisible());
    connect(&m_live->page(), &QWebEnginePage::visibleChanged, ground, [ground, live = m_live.get()](bool visible)
    {
        // Hidden without having been hidden itself, and not by us. Qt keeps the picture of a page that gave way to
        // another one, or whose window is there but can't be seen.
        if (!visible && !live->container().isHidden() && live->view().gate().pace() != Pace::Hidden) { ground->setWindowGone(); }
        ground->setVisible(visible);
        if (visible && live->view().gate().repaint()) { ground->setKept(); }
    });
    return ground;
}

RefusalWatch* QtWebView::makeRefusalWatch()
{
    auto* watch = new RefusalWatch(askerOf(*m_live), m_async.get());
    connect(watch, &RefusalWatch::refused, this, &WebView::refused);
    return watch;
}

void QtWebView::connectPage()
{
    using Page = QWebEnginePage;

    onPage(&Page::titleChanged, [this](const QString& title) { emit titleChanged(title.left(MaxTitleLength)); });
    onPage(&Page::urlChanged, [this](const QUrl& url)
    {
        if (m_signInWatch.hasLeft(url)) { m_live->profile().signInLeft(); }
        const QPointer<QtWebView> self(this);
        emit urlChanged(url);
        if (self) { commitAfterRefusal(); }
    });
    onPage(&Page::loadingChanged, [this](const QWebEngineLoadingInfo& info) { handleLoading(info); });
    onPage(&Page::loadProgress, [this](int progress)
    {
        // The engine has no signal for a new document. Its progress goes from 0 to something only once there is one, and
        // straight to 100 when there will be none. After a refusal it can stop on its way there.
        if (progress > 0 && progress < 100 && !m_live->page().wasRefused()) { commit(); }
    });
    onPage(&GuestPage::formHeld, [this] { handleFormHeld(); });
    onPage(&Page::recentlyAudibleChanged, [this](bool audible) { emit audibleChanged(audible); });
    onPage(&Page::zoomFactorChanged, [this](qreal factor) { handleZoom(factor); });
    onPage(&Page::findTextFinished, [this](const QWebEngineFindTextResult& result)
    {
        emit findResult(result.activeMatch(), result.numberOfMatches());
    });

    onPage(&Page::newWindowRequested, [this](QWebEngineNewWindowRequest& request) { handleNewWindow(request); });
    onPage(&Page::permissionRequested, [this](const QWebEnginePermission& permission) { handlePermission(permission); });
    onPage(&Page::desktopMediaRequested, [this](const QWebEngineDesktopMediaRequest& request) { handleScreenShare(request); });
    onPage(&Page::fullScreenRequested, [this](const QWebEngineFullScreenRequest& request) { handleFullScreen(request); });
    onPage(&Page::printRequested, [this] { handlePrint(); });
    onPage(&Page::printRequestedByFrame, [this](const QWebEngineFrame& frame) { handlePrint(frame); });
    onPage(&Page::webAuthUxRequested, [this](QWebEngineWebAuthUxRequest* request) { handleSecurityKey(*request); });
    onPage(&Page::certificateError, [this](const QWebEngineCertificateError& error) { handleCertificateError(error); });
    onPage(&Page::authenticationRequired, [this](const QUrl& url, QAuthenticator* answer) { handleSignIn(url, *answer, QString()); });
    onPage(&Page::proxyAuthenticationRequired, [this](const QUrl& url, QAuthenticator* answer, const QString& proxy)
    {
        handleSignIn(url, *answer, proxy);
    });
    onPage(&Page::navigationRequested, [this](const QWebEngineNavigationRequest& request)
    {
        if (!request.isMainFrame()) { return; }
        const QPointer<QtWebView> self(this);
        if (url::isWeb(request.url())) { emit navigating(request.url()); }
        if (self && url::isWeb(request.url())) { offerNotifications(request.url()); }
        if (self) { commitAfterRefusal(); }
    });

    // Never: sending a certificate that names the user, becoming a handler for a scheme, writing to the user's files.
    onPage(&Page::selectClientCertificate, [](QWebEngineClientCertificateSelection selection) { selection.selectNone(); });
    onPage(&Page::registerProtocolHandlerRequested, [](QWebEngineRegisterProtocolHandlerRequest request) { request.reject(); });
    onPage(&Page::fileSystemAccessRequested, [](QWebEngineFileSystemAccessRequest request) { request.reject(); });

    // The app destroys the view in answer to these two, so they wait until the engine is done with the page. A timer for the
    // first, because the engine takes one for a request to print, and "print(); close()" has to arrive in that order.
    connect(&m_live->page(), &Page::windowCloseRequested, m_async.get(), [this] { QTimer::singleShot(0, m_async.get(), [this] { handleClose(); }); });
    connect(m_live.get(), &LivePage::printed, m_async.get(), [this] { if (m_closeAfterPrint) { handleClose(); } }, Qt::QueuedConnection);
    connect(&m_live->page(), &Page::renderProcessTerminated, m_async.get(),
        [this](Page::RenderProcessTerminationStatus status, int exitCode)
        {
            m_live->setFullScreen(false);
            emit rendererGone(describe(status, exitCode));
        }, Qt::QueuedConnection);

    // Light or dark: a page asks once, when it is made. Setting anything on it, even what it is already set to, makes the
    // engine ask again. It has to be after the engine's own handling of the same signal, which is why this one waits.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, m_async.get(), [live = m_live.get()]
    {
        live->page().settings()->resetAttribute(QWebEngineSettings::LinksIncludedInFocusChain);
    }, Qt::QueuedConnection);

    for (const Page::WebAction action : { Page::Back, Page::Forward })
    {
        connect(m_live->page().action(action), &QAction::enabledChanged, m_async.get(), [this, live = m_live.get()]
        {
            const LivePage::Busy busy(*live);
            emit historyChanged();
        });
    }
}

// --- Loading ---------------------------------------------------------------------------------------------------------

QWidget* QtWebView::widget()
{
    return &m_live->container();
}

void QtWebView::load(const QUrl& url)
{
    if (!url::isWeb(url)) { return; }
    // With a part after '#' the engine takes the same address for a jump within a page, though there may be none.
    const bool looksLikeAJump = m_failure && url.hasFragment() && url.matches(m_live->page().url(), QUrl::RemoveFragment);
    m_live->page().appNavigates();
    if (!looksLikeAJump) { m_live->page().load(url); }
    else if (m_live->page().isRepeatable() && url == m_live->page().url()) { reload(false); }
    else { m_live->page().load(url.adjusted(QUrl::RemoveFragment)); }
}

void QtWebView::reload(bool bypassCache)
{
    startReload(bypassCache, false);
}

void QtWebView::reloadWithForm(bool bypassCache)
{
    startReload(bypassCache, true);
}

void QtWebView::startReload(bool bypassCache, bool withForm)
{
    m_bypassesCache = bypassCache;
    m_live->page().appReloads(withForm);
    m_live->page().triggerAction(bypassCache ? QWebEnginePage::ReloadAndBypassCache : QWebEnginePage::Reload);
}

void QtWebView::handleFormHeld()
{
    m_failureHeld = m_failure;
    // Later, because this comes from the middle of the engine's own work, and whoever hears of it asks the user.
    QTimer::singleShot(0, m_async.get(), [this, bypassCache = m_bypassesCache] { emit formHeld(bypassCache); });
}

void QtWebView::back()
{
    m_live->page().appNavigates();
    m_live->page().history()->back();
}

void QtWebView::forward()
{
    m_live->page().appNavigates();
    m_live->page().history()->forward();
}

bool QtWebView::canGoBack() const
{
    return m_live->page().history()->canGoBack();
}

bool QtWebView::canGoForward() const
{
    return m_live->page().history()->canGoForward();
}

QUrl QtWebView::url() const
{
    return m_live->page().url();
}

QString QtWebView::title() const
{
    return m_live->page().title().left(MaxTitleLength);
}

bool QtWebView::isAudible() const
{
    return m_live->page().recentlyAudible();
}

void QtWebView::handleLoading(const QWebEngineLoadingInfo& info)
{
    const QPointer<QtWebView> self(this);
    if (info.status() == QWebEngineLoadingInfo::LoadStartedStatus)
    {
        m_loading = true;
        m_failure.reset();
        m_commitPending = true;
        m_certificateRefused = false;
        m_refusal->setLoading();
        emit loadingChanged(true);
        return;
    }

    m_loading = false;
    // A server's error page is a page like any other: only its status says "failed".
    const bool answered = info.status() == QWebEngineLoadingInfo::LoadSucceededStatus
                       || info.errorDomain() == QWebEngineLoadingInfo::HttpStatusCodeDomain;
    if (answered || wasAborted(info))
    {
        const int status = !answered ? 0 : info.status() == QWebEngineLoadingInfo::LoadFailedStatus ? info.errorCode() : 200;
        if (answered) { m_ground->setLoaded(); commit(); }
        else { m_commitPending = false; } // The old page stays.
        if (self) { m_refusal->setLoaded(status); }
        const std::optional<Failure> stays = self ? std::exchange(m_failureHeld, std::nullopt) : std::nullopt;
        if (self) { emit loadingChanged(false); }
        if (self && stays) { fail(*stays); }
        if (self && status >= 400) { checkErrorPage(status); }
        return;
    }
    m_commitPending = false;
    m_refusal->forget();
    const LoadFailure kind = m_certificateRefused ? LoadFailure::Certificate : failureKind(info);
    const QString message = info.errorString();
    emit loadingChanged(false);
    if (self) { fail({ kind, message }); }
}

void QtWebView::fail(const Failure& failure)
{
    m_failure = failure;
    emit loadFailed(failure.kind, failure.message);
}

/** A server can send an error without a page. A browser then shows one of its own, but this engine an empty white one. */
void QtWebView::checkErrorPage(int status)
{
    const QString nothing = u"document.documentElement.textContent.trim() === '' && !document.querySelector(':not(html, head, meta, body, pre)')"_s;
    m_live->page().runJavaScript(nothing, QWebEngineScript::ApplicationWorld,
        [context = QPointer(m_async.get()), this, status, document = m_document](const QVariant& isEmpty)
        {
            if (!context || m_document != document || m_loading || !isEmpty.toBool()) { return; }
            const LoadFailure kind = status == RefusalWatch::Refused ? LoadFailure::Refused : LoadFailure::Other;
            m_refusal->forget();
            fail({ kind, u"The site answered with error %1 and nothing else."_s.arg(status) });
        });
}

/**
 * For a page that calls another program, or wants to leave, while it loads. The engine ends its load as well and says
 * nothing more of it. The page has the address that it was on its way to by then, or gets it right after.
 */
void QtWebView::commitAfterRefusal()
{
    if (m_live->page().wasRefused() && m_live->page().hasArrived()) { commit(); }
}

void QtWebView::commit()
{
    if (!m_commitPending) { return; }
    m_commitPending = false;
    ++m_document;
    m_refusal->forget();
    m_live->noteCommit();
    // No signal tells it of a page that a site has opened in a window already on screen: the engine makes that one visible itself.
    m_ground->setVisible(m_live->page().isVisible());
    m_ground->setCommitted();
    m_live->page().documentChanged();
    m_live->setFullScreen(false);
    // The engine would carry them over to the next page of the same site.
    for (const QWebEnginePermission& permission : std::exchange(m_capturesOnce, {})) { permission.reset(); }
    // Older engines forget the zoom when the page changes to another site.
    if (!qFuzzyCompare(m_live->page().zoomFactor(), m_zoom)) { m_live->page().setZoomFactor(m_zoom); }
    emit navigationCommitted(url());
}

// --- View ------------------------------------------------------------------------------------------------------------

void QtWebView::setZoom(double factor)
{
    m_zoom = std::clamp(qIsFinite(factor) ? factor : 1.0, MinimumZoom, MaximumZoom);
    m_live->page().setZoomFactor(m_zoom);
}

void QtWebView::handleZoom(double factor)
{
    if (qFuzzyCompare(factor, m_zoom)) { return; }
    if (m_loading)
    {
        // Not the user: the engine starts a new site at 100 %.
        m_live->page().setZoomFactor(m_zoom);
        return;
    }
    setZoom(factor);
    emit zoomChanged(m_zoom);
}

void QtWebView::pressFind()
{
    m_live->view().pressFind();
}

void QtWebView::find(const QString& text, bool forward)
{
    m_live->page().findText(text.left(MaxFindLength), forward ? QWebEnginePage::FindFlags() : QWebEnginePage::FindBackward);
}

void QtWebView::openDevTools()
{
    m_live->openDevTools();
}

void QtWebView::focusPage()
{
    m_live->view().setFocus(Qt::OtherFocusReason);
}

void QtWebView::leaveFullScreen()
{
    m_live->leaveFullScreen();
}

void QtWebView::setPace(Pace pace)
{
    // Who looks into a page with the developer tools has the keyboard there, and wants to see it as it is.
    m_live->view().gate().setPace(pace == Pace::Slow && m_live->isInspected() ? Pace::Full : pace);
    // Hidden, not frozen: timers slow down, drawing and its memory go, but sockets and notifications keep working. Qt does
    // the same when the widget is hidden, and nothing else here may undo that.
    if (pace == Pace::Hidden) { m_live->page().setVisible(false); }
    else if (m_pace == Pace::Hidden) { m_live->page().setVisible(true); }
    m_pace = pace;
}

void QtWebView::setMuted(bool muted)
{
    m_live->page().setAudioMuted(muted);
}

void QtWebView::queryGuestState(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback)
{
    const PageMessages& messages = m_live->page().messages();
    const auto answer = [&messages, mark = messages.mark(), callback = std::move(callback)](GuestState state)
    {
        state.heldByBox = messages.wasOpenSince(mark);
        callback(state);
    };
    new GuestQuery(m_live->page(), askUnload, timeoutMs, m_backlog, answer, m_async.get()); // Deletes itself.
}

QList<qint64> QtWebView::processIds() const
{
    const qint64 pid = m_live->page().renderProcessPid();
    return pid > 0 ? QList<qint64> { pid } : QList<qint64>();
}

bool QtWebView::isInCall() const
{
    return m_live->isInCall();
}

// --- Requests --------------------------------------------------------------------------------------------------------

void QtWebView::handleNewWindow(QWebEngineNewWindowRequest& request)
{
    const auto offer = std::make_shared<WindowOffer>();
    offer->request = &request;

    const auto question = std::make_shared<NewWindowRequest>();
    question->url = request.requestedUrl();
    question->userInitiated = request.isUserInitiated();
    if (const QRect wanted = request.requestedGeometry(); !wanted.isEmpty()) { question->requestedGeometry = wanted; }
    question->accept = [offer, profile = &m_live->profile(), url = question->url](WebView* popup)
    {
        // Another app's profile would put this site's window in a place where its sign-in does not belong.
        auto* view = qobject_cast<QtWebView*>(popup);
        if (offer->used || !view || &view->m_live->profile() != profile) { return; }
        offer->used = true;
        // Too late for the engine's own window: it opens as an ordinary page, without an opener.
        if (!offer->request || !view->adopt(*offer->request)) { view->load(url); }
    };
    m_delegate.newWindow(*this, question);
    offer->request = nullptr;
}

bool QtWebView::adopt(QWebEngineNewWindowRequest& request)
{
    if (m_document > 0 || m_loading) { return false; } // Already shows something of its own.
    const QUrl url = request.requestedUrl();
    m_live->page().expectFirst(url);
    if (url.isEmpty() || url.scheme() == u"about"_s) { m_ground->setEmpty(); }
    request.openIn(&m_live->page());
    return true;
}

void QtWebView::handleCertificateError(QWebEngineCertificateError error)
{
    if (error.isMainFrame()) { m_certificateRefused = true; }
    error.rejectCertificate();
}

void QtWebView::handleSignIn(const QUrl& url, QAuthenticator& answer, const QString& proxyHost)
{
    // Only for the page itself, and only while someone looks at it: a picture or frame from elsewhere must not be able to
    // ask for a password here, and an app in the background must not put a dialog in front of another one.
    const bool forPage = !proxyHost.isEmpty() || url::originOf(url) == url::originOf(m_live->page().destination());
    if (!m_live->isOnScreen() || !forPage || !m_signIns.take(QString(), m_clock.elapsed()))
    {
        answer = QAuthenticator();
        return;
    }
    SignInDialog::Question question;
    question.serviceName = m_live->serviceName();
    question.host = proxyHost.isEmpty() ? url::originOf(url) : proxyHost;
    question.isProxy = !proxyHost.isEmpty();
    question.isEncrypted = question.isProxy || url.scheme() == "https"_L1;
    SignInDialog::ask(question, answer, m_live->container());
}

void QtWebView::handleFullScreen(QWebEngineFullScreenRequest request)
{
    // A page nobody is looking at has no business covering the screen, and none may take it from another program.
    if (request.toggleOn() && (!m_live->view().isVisible() || !isUserHere()))
    {
        // reject() does not tell the page, and it would wait for ever, also after the next click. So it is let in and sent out
        // again, and all of that in its own place.
        request.accept();
        m_live->page().triggerAction(QWebEnginePage::ExitFullScreen);
        return;
    }
    request.accept();
    m_live->setFullScreen(request.toggleOn(), request.origin());
}

/** guest.js holds back what a page asks for by itself. This is for what gets past it. */
void QtWebView::handleSecurityKey(QWebEngineWebAuthUxRequest& request)
{
    constexpr int SlowServerMs = 30000; // Between the click and the request, a page asks its server what to sign.
    constexpr int RefusalDelayMs = 500; // The same as in guest.js: some pages ask again at once.
    if (!m_live->isOnScreen() || !m_live->view().wasUsedWithin(SlowServerMs) || SecurityKeyBox::isOpen()
        || !m_securityKeys.take(QString(), m_clock.elapsed()))
    {
        QTimer::singleShot(RefusalDelayMs, &request, &QWebEngineWebAuthUxRequest::cancel);
        return;
    }
    showSecurityKeyBox(request, m_live->serviceName(), m_live->container());
}

/** One box at a time, for a page somebody looks at. A page made for printing asks by itself, as soon as it is there. */
void QtWebView::handlePrint(const std::optional<QWebEngineFrame>& frame)
{
    if (!m_live->isOnScreen() || m_live->isPrinting() || PrintJob::isBoxOpen()) { return; }
    if (!m_live->view().takePress() && !m_prints.take(QString(), m_clock.elapsed())) { return; }
    m_live->print(frame);
}

/** Elsewhere print() returns when the box is gone, and pages close their window right after it. */
void QtWebView::handleClose()
{
    m_closeAfterPrint = m_live->isPrinting();
    if (!m_closeAfterPrint) { m_delegate.closeRequested(*this); }
}

void QtWebView::ask(const QUrl& origin, Permission permission, std::function<void(bool)> settle)
{
    const QPointer<Answer> answer(new Answer(*m_async, std::move(settle)));
    // Goes with the last copy of the function below, so forgetting the question answers it.
    const std::shared_ptr<void> dropped(nullptr, [answer](void*) { delete answer; });
    m_delegate.permission(*this, origin, permission, [this, answer, dropped, document = m_document](bool allow)
    {
        // After a navigation the yes was meant for a page that is gone. While there is an Answer, there is a view.
        if (answer) { answer->give(allow && m_document == document); }
    });
}

void QtWebView::handlePermission(const QWebEnginePermission& permission)
{
    using Type = QWebEnginePermission::PermissionType;
    const Type type = permission.permissionType();
    if (type == Type::DesktopVideoCapture || type == Type::DesktopAudioVideoCapture)
    {
        // The engine asks this about a picked source, from within the call that hands it over. At any other time nobody
        // has picked anything.
        if (m_handingOver) { permission.grant(); }
        else { permission.deny(); }
        return;
    }
    const std::optional<Permission> known = permissionFor(type);
    if (!known || !url::isWeb(permission.origin()))
    {
        permission.deny();
        return;
    }
    if (*known == Permission::Notifications || *known == Permission::ClipboardRead)
    {
        ask(permission.origin(), *known, [permission](bool allow)
        {
            if (allow) { permission.grant(); }
            else { permission.deny(); }
        });
        return;
    }
    const auto isRule = std::make_shared<bool>(true);
    ask(permission.origin(), *known, [this, permission, isRule](bool allow) { answerCapture(permission, allow, *isRule); });
    *isRule = false; // Whoever answers from now on answers for the user.
}

/**
 * The engine keeps an answer for as long as the frame exists. That is too long for a no, because the user may want to say
 * yes at the next call, and for a yes the user gave once: after the call the site could start again unseen. So these are
 * taken back at once, and what has begun goes on. Only a capture by the page's own site would end with it, hence the
 * second list. A rule may stay, or the page would lose the names of the devices.
 */
void QtWebView::answerCapture(const QWebEnginePermission& permission, bool allow, bool isRule)
{
    if (allow) { permission.grant(); }
    else { permission.deny(); }

    const QString page = url::originOf(url()); // Empty in a window that has been opened without an address.
    const bool byPage = page.isEmpty() || page == url::originOf(permission.origin());
    if (allow && isRule)
    {
        // Of frames that are gone.
        m_captures.removeIf([](const QWebEnginePermission& one) { return one.state() != QWebEnginePermission::State::Granted; });
        m_captures.append(permission);
    }
    else if (allow && byPage) { m_capturesOnce.append(permission); }
    else { permission.reset(); }
}

void QtWebView::forgetPermissions()
{
    for (const QWebEnginePermission& permission : std::exchange(m_captures, {})) { permission.reset(); }
    for (const QWebEnginePermission& permission : std::exchange(m_capturesOnce, {})) { permission.reset(); }
}

/**
 * Pages read Notification.permission while they load, and nag when it says "default". The engine remembers no answer
 * (AskEveryTime), so the delegate is asked before the page arrives instead of after it has complained. A no changes
 * nothing: the page may still ask.
 */
void QtWebView::offerNotifications(const QUrl& destination)
{
    const QWebEnginePermission permission =
        m_live->profile().profile().queryPermission(destination, QWebEnginePermission::PermissionType::Notifications);
    if (!permission.isValid() || permission.state() != QWebEnginePermission::State::Ask) { return; }
    ask(permission.origin(), Permission::Notifications, [permission](bool allow) { if (allow) { permission.grant(); } });
}

/** Screen capture is possible only in here. No page can use the moment: its requests wait for the event loop. */
void QtWebView::setHandingOver(bool now)
{
    m_handingOver = now;
    m_live->page().settings()->setAttribute(QWebEngineSettings::ScreenCaptureEnabled, now);
}

void QtWebView::handleScreenShare(const QWebEngineDesktopMediaRequest& request)
{
    // The engine does not say which frame asks. A foreign frame can only ask when the page has handed it this right, so
    // the page's own address is the one to name.
    const QUrl origin = url();
    if (!url::isWeb(origin) || ScreenPicker::isOpenIn(*m_live->container().window()) || !m_screenShares.take(QString(), m_clock.elapsed()))
    {
        request.cancel();
        return;
    }
    if (sharingNeedsPipeWire())
    {
        request.cancel();
        if (m_live->isOnScreen()) { explainMissingPipeWire(m_live->container(), m_live->serviceName()); }
        return;
    }
    const QString asker = m_delegate.screenAsker(*this, origin);
    if (asker.isEmpty())
    {
        request.cancel();
        return;
    }
    m_live->leaveFullScreen();                              // The box belongs to the window behind it.
    auto* picker = new ScreenPicker(request, m_live->serviceName(), asker, m_live->container()); // Deletes itself.
    connect(picker, &ScreenPicker::handingOver, m_async.get(), [this](bool now)
    {
        setHandingOver(now);
        if (!now) { m_delegate.screenChosen(*this); }
    });
    connect(this, &WebView::navigationCommitted, picker, &QDialog::reject);
    connect(this, &WebView::rendererGone, picker, &QDialog::reject);
    picker->show();
}

} // namespace hub
