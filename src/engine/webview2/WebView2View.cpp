/**
 * @file WebView2View.cpp
 * @brief One page on Microsoft Edge WebView2.
 *
 * OPTIONAL INTERFACES. The code never compares version numbers: it asks each object for the interface and acts on the
 * answer. The runtime column is a guide only, written from memory of the SDK release notes, not checked.
 *
 *  Interface                     Runtime  Gives                                 Without it
 *  ----------------------------  -------  ------------------------------------  -----------------------------------------
 *  Environment10                 ~101     Named profiles                        Engine::create refuses to start
 *  ControllerOptions2            ~110     Profile options, script locale        Engine::create refuses to start
 *  CoreWebView2_14               ~102     Downloads, sign-in and certificate    The page refuses to open
 *                                         events, the profile's name
 *  Controller3                   ~88      Rasterization scale                   The page refuses to open
 *  Settings2 / 3 / 4             ~86-92   User agent / browser shortcuts off /  Edge's default for that one setting
 *                                         password saving and autofill off
 *  Environment8 / 13             ~99/115  Process list / pages per process      No memory figures / shared ones only
 *  CoreWebView2_18               ~113     App links started by any frame        Frames: every app link is cancelled, and
 *                                                                               only a clicked one reaches the app
 *  CoreWebView2_19               ~114     Low memory target in the background   Background pages keep their memory
 *  CoreWebView2_20               ~116     Main frame id                         No memory figure for the page
 *  CoreWebView2_24               ~124     Notifications shown by the app        Pages may not show notifications at all:
 *                                                                               Edge's own would ignore the app's rules
 *  CoreWebView2_27               ~132     Screen capture asked of the app       Only Edge's own picker asks
 *  CoreWebView2_28, Environment15 ~135    Find in page                          Find reports no matches
 *  Frame7                        ~137     Tells of frames inside frames         One that could not be asked for unsent text
 *                                                                               is not missed
 *  PermissionRequestedEventArgs3 ~112     Answers not stored in the profile     Edge may remember an answer
 *  Profile4                      ~110     Stores a notification answer          A page may ask on every load
 *  Profile8 / Profile2           ~120/104 Deleting a profile / its contents     Only its contents go / deletion fails
 *
 * DEFERRALS. Every request that waits for the app is refused in its arguments first, then wrapped in a PendingDecision,
 * which completes the deferral exactly once: on the answer, when the app drops the request, or when this view goes.
 *
 * CLICKS. No ExecuteScript anywhere in here: to Edge that is a click in the page, and a click opens windows, other programs,
 * the clipboard and file boxes. Scripts go by GuestFrames::run() and guest.js is asked by GuestFrames::query().
 * pressFind() does give the page a click, and may: somebody has pressed that key.
 *
 * DESTRUCTION. ~View cancels the callback scope, silences every event, settles what Edge waits for, moves the controller out of
 * the host window, and gives it back with Runtime::closeSoon. Of a page that went with its browser it only lets go: forgetPage().
 */
#include "engine/webview2/WebView2View.h"

#include "core/UrlPolicy.h"
#include "platform/UserHere.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QGuiApplication>
#include <QLabel>
#include <QLocale>
#include <QScreen>
#include <QStyleHints>
#include <QWindow>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace hub::webview2
{

namespace
{

/** For the browser process, the profile and the page together, on a slow PC. */
constexpr int CreationTimeoutMs = 60000;
constexpr qsizetype MaxTitleLength = 1000;
constexpr qsizetype MaxFindLength = 500;
/** Requests one page may have waiting at a time. More than a person could answer means the page is misbehaving. */
constexpr std::size_t MaxOpenDecisions = 32;
/** A page that wants camera and microphone makes Edge ask twice in a row; the person should be asked once. */
constexpr int MediaRequestsMs = 60;
/** So long Edge may take to ask for a password after its empty page has come. Both together took up to 1.5 s on a busy PC. */
constexpr int QuestionMs = 3000;
/** A quiet page has had three frames by then. One that took longer gets this much on top for its picture, see awaitPicture(). */
constexpr int QuickFramesMs = 100;
constexpr int PictureMs = 50;
/** Edge restores a site's own zoom right after a new document starts; later changes come from Ctrl and the wheel. */
constexpr qint64 ZoomSettleMs = 250;
constexpr double ZoomTolerance = 0.001;
constexpr int FullScreenNoticeMs = 5000;
constexpr int FullScreenNoticeMargin = 24;

/** What a page may show in the main frame. Everything else is a link to another program, or an attempt at one. */
bool isPageAddress(const QString& address)
{
    // By prefix, since Chromium accepts a few addresses that QUrl does not.
    constexpr QLatin1StringView prefixes[] = { "https://"_L1, "http://"_L1, "blob:http"_L1, "about:blank"_L1,
                                               "about:srcdoc"_L1 };
    return std::ranges::any_of(prefixes, [&](QLatin1StringView prefix)
                               { return address.startsWith(prefix, Qt::CaseInsensitive); });
}

/** Edge announces "https://host" as "https://host/". */
QUrl withRootPath(QUrl url)
{
    if (url.path().isEmpty()) { url.setPath(u"/"_s); }
    return url;
}

/** Scheme and host only, for questions put to the person. */
QUrl originUrl(const QString& address)
{
    return QUrl(url::originOf(QUrl(address)));
}

/** The Windows accessibility setting "text size", which the page's scale has to include. */
double textScale()
{
    DWORD percent = 100;
    DWORD size = sizeof(percent);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Accessibility", L"TextScaleFactor", RRF_RT_REG_DWORD,
                     nullptr, &percent, &size) != ERROR_SUCCESS)
    {
        return 1.0;
    }
    return std::clamp(static_cast<double>(percent) / 100.0, 1.0, 2.25);
}

bool isHeld(int virtualKey)
{
    return (GetKeyState(virtualKey) & 0x8000) != 0;
}

/** Same key numbers as Qt's own key events, so that one shortcut map serves the shell and the pages. 0: none. */
int qtKeyFor(UINT virtualKey, UINT scanCode, bool shift)
{
    // Letters by position code: on a Cyrillic or Greek keyboard Ctrl+F is still the key marked F.
    if (virtualKey >= 'A' && virtualKey <= 'Z') { return Qt::Key_A + static_cast<int>(virtualKey - 'A'); }
    if (virtualKey >= VK_F1 && virtualKey <= VK_F24) { return Qt::Key_F1 + static_cast<int>(virtualKey - VK_F1); }
    if (virtualKey >= VK_NUMPAD0 && virtualKey <= VK_NUMPAD9)
    {
        return Qt::Key_0 + static_cast<int>(virtualKey - VK_NUMPAD0);
    }
    switch (virtualKey)
    {
    case VK_TAB: return shift ? Qt::Key_Backtab : Qt::Key_Tab;
    case VK_RETURN: return Qt::Key_Return;
    case VK_ESCAPE: return Qt::Key_Escape;
    case VK_SPACE: return Qt::Key_Space;
    case VK_BACK: return Qt::Key_Backspace;
    case VK_INSERT: return Qt::Key_Insert;
    case VK_DELETE: return Qt::Key_Delete;
    case VK_HOME: return Qt::Key_Home;
    case VK_END: return Qt::Key_End;
    case VK_PRIOR: return Qt::Key_PageUp;
    case VK_NEXT: return Qt::Key_PageDown;
    case VK_LEFT: return Qt::Key_Left;
    case VK_RIGHT: return Qt::Key_Right;
    case VK_UP: return Qt::Key_Up;
    case VK_DOWN: return Qt::Key_Down;
    case VK_ADD: return Qt::Key_Plus;
    case VK_SUBTRACT: return Qt::Key_Minus;
    case VK_BROWSER_BACK: return Qt::Key_Back;
    case VK_BROWSER_FORWARD: return Qt::Key_Forward;
    case VK_BROWSER_REFRESH: return Qt::Key_Refresh;
    case VK_SHIFT:
    case VK_CONTROL:
    case VK_MENU:
    case VK_LWIN:
    case VK_RWIN: return 0;
    default: break;
    }

    // Digits and punctuation by the character they type, as Qt does it.
    BYTE keys[256] {};
    if (shift) { keys[VK_SHIFT] = 0x80; }
    wchar_t typed[4] {};
    constexpr UINT LeaveKeyboardStateAlone = 1U << 2;
    if (ToUnicodeEx(virtualKey, scanCode, keys, typed, 4, LeaveKeyboardStateAlone, GetKeyboardLayout(0)) == 0) { return 0; }
    const char16_t character = QChar(static_cast<char16_t>(typed[0])).toUpper().unicode();
    return character > 0x20 ? character : 0;
}

/** What the server answered the page with, or 0. */
int httpStatusOf(ICoreWebView2NavigationCompletedEventArgs* args)
{
    return readValue(queryAs<ICoreWebView2NavigationCompletedEventArgs2>(args).get(), &ICoreWebView2NavigationCompletedEventArgs2::get_HttpStatusCode, 0);
}

QString readGuestScript()
{
    QFile file(u":/guest.js"_s);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

} // namespace

// ---- Life of the controller -------------------------------------------------------------------------------------------

View::View(std::shared_ptr<Runtime> runtime, QString profile, const Service& service, WebViewDelegate& delegate)
    : m_runtime(std::move(runtime)), m_profile(std::move(profile)), m_name(service.name), m_userAgent(service.userAgent), m_builtIn(service.builtIn),
      m_delegate(delegate), m_host(new Host(Host::Kind::Embedded)), m_signIn(service),
      m_messages(messagePage(service.name), [] { return static_cast<qint64>(GetTickCount64()); }), m_ground(makeGround()),
      m_refusal(new RefusalWatch(asker(), this))
{
    watch(m_host);
    connect(m_refusal, &RefusalWatch::refused, this, &WebView::refused);
    m_creationTimer.setSingleShot(true);
    m_creationTimer.setInterval(CreationTimeoutMs);
    // A controller that still arrives after this is closed by ProfileKeeper.
    connect(&m_creationTimer, &QTimer::timeout, this, [this]
    {
        if (m_runtime->profiles().isWithStore(m_profile)) { m_creationTimer.start(); } // It is not Edge that takes so long.
        else { creationFailed(u"The Microsoft Edge WebView2 Runtime did not open the page in time."_s); }
    });
    m_mediaTimer.setSingleShot(true);
    m_mediaTimer.setInterval(MediaRequestsMs);
    connect(&m_mediaTimer, &QTimer::timeout, this, &View::askMediaRequests);
    m_questionTimer.setSingleShot(true);
    m_questionTimer.setInterval(QuestionMs);
    connect(&m_questionTimer, &QTimer::timeout, this, [this]
    {
        if (m_untold && !m_passwordBox) { endLoading(std::exchange(m_untold, std::nullopt)); }
    });
    connect(&m_downloads, &DownloadList::finished, this,
            [this](const QString& path, bool ok, DownloadProblem problem) { m_delegate.downloadFinished(*this, path, ok, problem); });
    connect(m_runtime.get(), &Runtime::environmentReady, this, [this]
    {
        if (m_stage == Stage::Waiting) { createController(); }
    });
    connect(m_runtime.get(), &Runtime::environmentFailed, this, [this](const QString& message, bool isFolderTaken)
    {
        if (m_stage == Stage::Waiting) { creationFailed(message, isFolderTaken ? LoadFailure::InUse : LoadFailure::Other); }
    });
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &View::followColourScheme);
    // Later, so that whoever creates the view can connect to it before anything is reported.
    later([this] { start(); });
}

View::~View()
{
    m_scope.cancel();
    m_events.clear();
    if (m_end == ProfileKeeper::End::Lost) { forgetPage(); }
    m_messages.withdraw();
    m_heldWindow.reset();
    m_mediaRequests.clear();
    for (const auto& waiting : std::exchange(m_decisions, {}))
    {
        if (const auto decision = waiting.lock()) { decision->answer(false); }
    }
    m_notifications.closeAll();
    m_downloads.releaseAll();
    closePage();
    m_fullScreen.reset();
    delete m_host;
}

void View::closePage()
{
    m_events.clear();
    withdrawPasswordBox();
    m_frames.clear();
    m_find.reset();
    m_page.reset();
    // Out of the host window first: Windows destroys child windows with their parent, and Edge's must not be one. Not a page
    // that Edge has closed by itself, which takes no calls any more.
    if (m_end != ProfileKeeper::End::Lost) { park(); }
    m_controller.reset();
    if (m_signIn.hasLeft()) { m_runtime->profiles().signInLeft(m_profile); }
    m_runtime->closeSoon(std::exchange(m_opened, 0), m_end);
}

/** It has gone with its browser, and all that was in it too. Microsoft's own controls make no more calls to such a page either. */
void View::forgetPage()
{
    for (const auto& waiting : std::exchange(m_decisions, {}))
    {
        if (const auto decision = waiting.lock()) { decision->drop(); }
    }
    m_notifications.forget();
    m_downloads.forget();
    closePage();
}

void View::start()
{
    if (m_stage != Stage::Idle && m_stage != Stage::Failed) { return; }
    m_stage = Stage::Waiting;
    m_creationTimer.start();
    if (m_heldWindow || m_runtime->hasEnvironment()) { createController(); }
    else { m_runtime->requestEnvironment(); }
}

void View::createController()
{
    m_stage = Stage::Creating;
    m_browser = m_heldWindow ? m_heldWindow->browser : m_runtime->browser();
    m_opened = m_runtime->open(m_browser, m_profile, ProfileKeeper::Purpose::Page,
                               [this](HRESULT result, ICoreWebView2Controller* controller) { onController(result, controller); });
}

void View::onController(HRESULT result, ICoreWebView2Controller* controller)
{
    if (FAILED(result) || !controller)
    {
        if (result == ProfileKeeper::NotBack)
        {
            creationFailed(m_runtime->profiles().trouble(m_profile));
            return;
        }
        if (isFolderTaken(result) && waitsForFolder()) { return; }
        const bool isInUse = result == ProfileKeeper::InUse || isFolderTaken(result);
        const bool hopeless = isInUse || result == HRESULT_FROM_WIN32(ERROR_DELETE_PENDING) || result == E_ABORT;
        if (m_retried || hopeless)
        {
            creationFailed(describeError(FAILED(result) ? result : E_FAIL), isInUse ? LoadFailure::InUse : LoadFailure::Other);
            return;
        }
        // The browser process may have gone since the environment was made. Microsoft's advice is a new one, once.
        m_retried = true;
        m_browser.reset();
        m_runtime->discardUnusedEnvironment();
        m_stage = Stage::Failed;
        start();
        return;
    }

    const ComPtr<ICoreWebView2Controller> opened(controller);
    ComPtr<ICoreWebView2> page;
    m_controller = opened.as<ICoreWebView2Controller3>();
    if (SUCCEEDED(opened->get_CoreWebView2(page.put()))) { m_page = page.as<ICoreWebView2_14>(); }
    if (!m_controller || !m_page || !lockDown())
    {
        m_controller.reset();
        m_page.reset();
        creationFailed(u"The Microsoft Edge WebView2 Runtime on this PC is too old to show pages safely. Update it from "
                       "https://developer.microsoft.com/microsoft-edge/webview2/."_s);
        return;
    }

    m_controller->put_IsVisible(FALSE);
    m_controller->put_ShouldDetectMonitorScaleChanges(FALSE);
    m_controller->put_BoundsMode(COREWEBVIEW2_BOUNDS_MODE_USE_RAW_PIXELS);
    m_ground->apply();
    m_frames.setPage(m_page);
    subscribe();
    followColourScheme();

    // The first page may load only after Edge has confirmed the script, or its first frames would run without it.
    const auto registered = makeCallback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
        m_scope, [this, page = m_page.get()](HRESULT, LPCWSTR)
        {
            // After a timeout and a new attempt this may still be the answer about the first page.
            if (page == m_page.get()) { onReady(); }
        });
    const HRESULT adding = m_page->AddScriptToExecuteOnDocumentCreated(wide(readGuestScript()), registered.get());
    // Without the script a page never answers queryGuestState(), so it is only kept awake. That is no reason to fail.
    if (FAILED(adding)) { later([this] { onReady(); }); }
}

/** Starts anew in a moment, with a new environment. False: that has gone on for long enough. */
bool View::waitsForFolder()
{
    if (!m_folderAsked.isValid()) { m_folderAsked.start(); }
    if (m_folderAsked.elapsed() >= m_runtime->folderPatienceMs()) { return false; }
    m_browser.reset();
    m_runtime->discardUnusedEnvironment();
    m_stage = Stage::Failed;
    QTimer::singleShot(FolderAgainMs, this, &View::start);
    return true;
}

/** Closes everything this app does not use. False: a protection that must hold does not, so the page may not open. */
bool View::lockDown() const
{
    ComPtr<ICoreWebView2Settings> settings;
    if (FAILED(m_page->get_Settings(settings.put())) || !settings) { return false; }
    if (FAILED(settings->put_AreHostObjectsAllowed(FALSE)) || FAILED(settings->put_IsWebMessageEnabled(FALSE)))
    {
        return false;
    }
    // Edge's boxes for alert() and the like cannot be seen while the page is hidden or its window minimised, and the page would
    // stand still for ever. See onScriptDialog().
    if (FAILED(settings->put_AreDefaultScriptDialogsEnabled(FALSE))) { return false; }
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_AreDevToolsEnabled(TRUE);
    // SmartScreen (ICoreWebView2Settings8) is on by default and stays that way.
    if (const auto agent = settings.as<ICoreWebView2Settings2>(); agent && !m_userAgent.isEmpty())
    {
        agent->put_UserAgent(wide(m_userAgent));
    }
    if (const auto keys = settings.as<ICoreWebView2Settings3>()) { keys->put_AreBrowserAcceleratorKeysEnabled(FALSE); }
    if (const auto autofill = settings.as<ICoreWebView2Settings4>())
    {
        autofill->put_IsPasswordAutosaveEnabled(FALSE);
        autofill->put_IsGeneralAutofillEnabled(FALSE);
    }

    // The one promise that everything else rests on: this page is in its own app's profile and in no other.
    ComPtr<ICoreWebView2Profile> profile;
    return SUCCEEDED(m_page->get_Profile(profile.put())) && profile &&
           readText(profile.get(), &ICoreWebView2Profile::get_ProfileName).compare(m_profile, Qt::CaseInsensitive) == 0;
}

/** Pages that offer a light and a dark look use the one Comms Hub has, which need not be the system's. */
void View::followColourScheme()
{
    ComPtr<ICoreWebView2Profile> profile;
    if (!m_page || FAILED(m_page->get_Profile(profile.put())) || !profile) { return; }
    const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
    profile->put_PreferredColorScheme(scheme == Qt::ColorScheme::Dark    ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK
                                      : scheme == Qt::ColorScheme::Light ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT
                                                                         : COREWEBVIEW2_PREFERRED_COLOR_SCHEME_AUTO);
}

void View::subscribe()
{
    // Page
    m_events.add(m_page, &ICoreWebView2::add_NavigationStarting,
        [this](ICoreWebView2*, auto* args) { onNavigationStarting(args); });
    m_events.add(m_page, &ICoreWebView2::add_ContentLoading, [this](ICoreWebView2*, auto* args) { onContentLoading(args); });
    m_events.add(m_page, &ICoreWebView2::add_NavigationCompleted,
        [this](ICoreWebView2*, auto* args) { onNavigationCompleted(args); });
    m_events.add(m_page, &ICoreWebView2::add_SourceChanged, [this](ICoreWebView2*, auto*) { updateUrl(); });
    m_events.add(m_page, &ICoreWebView2::add_HistoryChanged, [this](ICoreWebView2*, IUnknown*) { updateHistory(); });
    m_events.add(m_page, &ICoreWebView2::add_DocumentTitleChanged, [this](ICoreWebView2*, IUnknown*)
    {
        const QString title = readText(m_page.get(), &ICoreWebView2::get_DocumentTitle, MaxTitleLength);
        if (title == m_title) { return; }
        m_title = title;
        emit titleChanged(title);
    });
    m_events.add(m_page, &ICoreWebView2::add_NewWindowRequested, [this](ICoreWebView2*, auto* args) { onNewWindow(args); });
    m_events.add(m_page, &ICoreWebView2::add_PermissionRequested, [this](ICoreWebView2*, auto* args) { onPermission(args); });
    m_events.add(m_page, &ICoreWebView2::add_ScriptDialogOpening, [this](ICoreWebView2*, auto* args) { onScriptDialog(args); });
    m_events.add(m_page, &ICoreWebView2::add_ProcessFailed, [this](ICoreWebView2*, auto* args) { onProcessFailed(args); });
    m_events.add(m_page, &ICoreWebView2::add_WindowCloseRequested,
        [this](ICoreWebView2*, IUnknown*) { later([this] { m_delegate.closeRequested(*this); }); });
    m_events.add(m_page, &ICoreWebView2::add_ContainsFullScreenElementChanged,
        [this](ICoreWebView2*, IUnknown*) { onFullScreenChanged(); });
    m_events.add(m_page, &ICoreWebView2_4::add_FrameCreated, [this](ICoreWebView2*, ICoreWebView2FrameCreatedEventArgs* args)
    {
        ComPtr<ICoreWebView2Frame> frame;
        if (SUCCEEDED(args->get_Frame(frame.put()))) { m_frames.add(frame.get()); }
    });
    m_events.add(m_page, &ICoreWebView2_4::add_DownloadStarting, [this](ICoreWebView2*, auto* args) { onDownload(args); });
    m_events.add(m_page, &ICoreWebView2_8::add_IsDocumentPlayingAudioChanged, [this](ICoreWebView2*, IUnknown*)
    {
        const bool audible = readFlag(m_page.get(), &ICoreWebView2_8::get_IsDocumentPlayingAudio);
        if (audible == m_audible) { return; }
        m_audible = audible;
        emit audibleChanged(audible);
    });
    m_events.add(m_page, &ICoreWebView2_10::add_BasicAuthenticationRequested,
        [this](ICoreWebView2*, auto* args) { onPasswordRequest(args); });
    // Edge would show its own picker. A certificate names the user, so none is ever sent: the site gets "none".
    m_events.add(m_page, &ICoreWebView2_5::add_ClientCertificateRequested,
        [](ICoreWebView2*, auto* args) { args->put_Handled(TRUE); });
    // No "continue anyway": a broken certificate ends the request.
    m_events.add(m_page, &ICoreWebView2_14::add_ServerCertificateErrorDetected,
        [](ICoreWebView2*, auto* args) { args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL); });

    if (!m_events.add(m_page.as<ICoreWebView2_18>(), &ICoreWebView2_18::add_LaunchingExternalUriScheme,
                      [this](ICoreWebView2*, auto* args) { onExternalScheme(args); }))
    {
        m_events.add(m_page, &ICoreWebView2::add_FrameNavigationStarting,
            [this](ICoreWebView2*, auto* args) { onFrameNavigationStarting(args); });
    }
    m_events.add(m_page.as<ICoreWebView2_24>(), &ICoreWebView2_24::add_NotificationReceived,
        [this](ICoreWebView2*, auto* args) { onNotification(args); });
    m_events.add(m_page.as<ICoreWebView2_27>(), &ICoreWebView2_27::add_ScreenCaptureStarting,
        [this](ICoreWebView2*, auto* args) { onScreenCapture(args); });

    // Find in page needs both halves.
    const auto finder = m_page.as<ICoreWebView2_28>();
    if (finder && m_browser->environment.as<ICoreWebView2Environment15>() && SUCCEEDED(finder->get_Find(m_find.put())))
    {
        m_events.add(m_find, &ICoreWebView2Find::add_MatchCountChanged, [this](ICoreWebView2Find*, IUnknown*) { onFindChanged(); });
        m_events.add(m_find, &ICoreWebView2Find::add_ActiveMatchIndexChanged,
            [this](ICoreWebView2Find*, IUnknown*) { onFindChanged(); });
    }

    // Controller
    m_events.add(m_controller, &ICoreWebView2Controller::add_ZoomFactorChanged,
        [this](ICoreWebView2Controller*, IUnknown*) { onZoomChanged(); });
    m_events.add(m_controller, &ICoreWebView2Controller::add_AcceleratorKeyPressed,
        [this](ICoreWebView2Controller*, auto* args) { onKey(args); });
    m_events.add(m_controller, &ICoreWebView2Controller::add_GotFocus,
        [this](ICoreWebView2Controller*, IUnknown*) { onGotFocus(); });
    m_events.add(m_controller, &ICoreWebView2Controller::add_MoveFocusRequested,
        [this](ICoreWebView2Controller*, ICoreWebView2MoveFocusRequestedEventArgs* args)
        {
            const auto reason = readValue(args, &ICoreWebView2MoveFocusRequestedEventArgs::get_Reason,
                                          COREWEBVIEW2_MOVE_FOCUS_REASON_NEXT);
            args->put_Handled(TRUE);
            if (Host* const host = activeHost()) { host->leaveBy(reason != COREWEBVIEW2_MOVE_FOCUS_REASON_PREVIOUS); }
        });
}

void View::onReady()
{
    if (m_stage != Stage::Creating || !m_page) { return; }
    m_stage = Stage::Ready;
    m_retried = false;
    m_folderAsked.invalidate();
    m_creationTimer.stop();
    if (m_zoom) { m_controller->put_ZoomFactor(*m_zoom); }
    applyPace();
    if (m_muted) { m_page->put_IsMuted(TRUE); }
    attach();
    if (m_heldWindow) { openHeldWindow(); }
    if (!m_pendingUrl.isEmpty()) { navigate(std::exchange(m_pendingUrl, {})); }
}

void View::becomeWindow(HeldWindow held)
{
    // Refused by letting go of it: Edge accepts only a page that has never been anywhere.
    if (m_heldWindow || !m_pendingUrl.isEmpty() || !m_url.isEmpty() || m_stage == Stage::Gone) { return; }
    m_heldWindow = std::move(held);
    if (m_stage == Stage::Ready) { openHeldWindow(); }
    else if (m_stage == Stage::Failed) { start(); }
}

void View::openHeldWindow()
{
    const HeldWindow held = *std::exchange(m_heldWindow, std::nullopt);
    const QUrl url(readText(held.args.get(), &ICoreWebView2NewWindowRequestedEventArgs::get_Uri));
    if (url.isEmpty() || url.scheme() == u"about"_s) { m_ground->setEmpty(); }
    // The opener may have gone meanwhile, and its window.open() with it.
    if (held.decision->isOpen() && SUCCEEDED(held.args->put_NewWindow(m_page.get())))
    {
        held.decision->answer(true);
        return;
    }
    later([this] { m_delegate.closeRequested(*this); });
}

PageGround* View::makeGround()
{
    PageGround::Page page;
    page.setGround = [this](const QColor& ground, bool)
    {
        if (!m_controller) { return; }                      // It is applied again once there is one.
        const auto part = [](int value) { return static_cast<BYTE>(value); };
        m_controller->put_DefaultBackgroundColor({ 255, part(ground.red()), part(ground.green()), part(ground.blue()) });
    };
    page.ask = asker();
    return new PageGround(std::move(page), this);
}

RefusalWatch::Ask View::asker()
{
    return [this](const QString& script, std::function<void(int)> answer)
    {
        m_frames.run(script, [answer = std::move(answer)](const QJsonValue& value) { answer(value.toInt()); });
    };
}

/** The profile did not come back from where it is kept encrypted. */
void View::creationFailed(const StoreResult& trouble)
{
    using Outcome = StoreResult::Outcome;
    switch (trouble.outcome)
    {
    case Outcome::NoRoom:
        creationFailed(QLocale().formattedDataSize(static_cast<qint64>(trouble.needed), 1, QLocale::DataSizeTraditionalFormat), LoadFailure::NoRoom);
        break;
    case Outcome::Damaged: creationFailed({}, LoadFailure::Damaged); break;
    case Outcome::NoKey: creationFailed({}, LoadFailure::NoKey); break;
    // Tried again soon, because most of it passes by itself: a virus scanner, a backup.
    default:
        creationFailed(u"What it has stored cannot be opened (%1). Comms Hub keeps trying. If that does not help, quit Comms Hub and start it "
                       "again."_s.arg(trouble.why), LoadFailure::InUse);
        break;
    }
}

void View::creationFailed(const QString& message, LoadFailure kind)
{
    m_stage = Stage::Failed;
    m_creationTimer.stop();
    m_folderAsked.invalidate();
    m_loading = false;
    // A new attempt starts with a new page.
    closePage();
    m_browser.reset();
    const bool wasPopup = m_heldWindow.has_value();
    m_heldWindow.reset(); // Refuses the window, which lets the page that asked for it run on.
    if (wasPopup) { later([this] { m_delegate.closeRequested(*this); }); }

    const QPointer<View> self(this);
    emit loadingChanged(false);
    if (self) { emit loadFailed(kind, message); }
}

// ---- Host window -------------------------------------------------------------------------------------------------------

void View::watch(Host* host)
{
    connect(host, &Host::nativeWindowChanged, this, [this, host] { if (host == activeHost()) { attach(); } });
    connect(host, &Host::nativeWindowClosing, this, [this, host] { if (host == activeHost()) { park(); } });
    connect(host, &Host::boundsChanged, this, [this, host] { if (host == activeHost()) { updateBounds(); } });
    connect(host, &Host::positionChanged, this, [this, host]
    {
        if (host == activeHost() && m_controller) { m_controller->NotifyParentWindowPositionChanged(); }
    });
    connect(host, &Host::shownChanged, this, [this, host](bool shown)
    {
        // Hidden without having been hidden itself. The engine keeps the picture of a page that gave way to another one.
        if (host == m_host && !shown && !host->isHidden()) { m_ground->setWindowGone(); }
        // The app switched to another page or hid its window: full screen must not stay behind.
        if (host == m_host && !shown && !m_hostSteppedAside) { leaveFullScreen(); }
        if (host == activeHost()) { updateVisibility(); }
    });
    connect(host, &Host::keyboardEntered, this, [this, host](Qt::FocusReason reason)
    {
        if (host == activeHost()) { enterPage(reason); }
    });
    connect(host, &Host::closeRequested, this, &View::leaveFullScreen);
    connect(host, &Host::enabledChanged, this, [this] { if (m_stage == Stage::Ready) { applyPace(); } });
}

Host* View::activeHost() const
{
    return m_fullScreen ? m_fullScreen.get() : m_host.data();
}

void View::attach()
{
    if (!m_controller) { return; }
    const Host* const host = activeHost();
    const HWND window = host ? host->nativeWindow() : nullptr;
    if (!window)
    {
        park();
        return;
    }
    HWND current = nullptr;
    m_controller->get_ParentWindow(&current);
    if (current != window)
    {
        m_controller->put_ParentWindow(window);
        m_toldBounds = {};
    }
    updateBounds();
    updateVisibility();
}

void View::park()
{
    if (!m_controller) { return; }
    m_visible = false;
    m_ground->setVisible(false);
    m_controller->put_IsVisible(FALSE);
    m_controller->put_ParentWindow(m_runtime->parkingWindow());
}

void View::updateBounds()
{
    const Host* const host = activeHost();
    if (!m_controller || !host || !host->nativeWindow()) { return; }
    const double scale = host->devicePixelRatioF() * textScale();
    if (std::abs(readValue(m_controller.get(), &ICoreWebView2Controller3::get_RasterizationScale, 0.0) - scale) > ZoomTolerance)
    {
        m_controller->put_RasterizationScale(scale);
    }
    // Windows, Qt and the shell each report one change of scale. The page lays itself out anew only for one that is one.
    const QRect area = host->physicalBounds();
    if (area == std::exchange(m_toldBounds, area)) { return; }
    m_controller->put_Bounds(RECT { 0, 0, area.width(), area.height() });
}

void View::updateVisibility()
{
    if (!m_controller) { return; }
    const Host* const host = activeHost();
    const bool visible = host && host->nativeWindow() && host->isShown();
    if (visible == m_visible) { return; }
    m_visible = visible;
    m_controller->put_IsVisible(visible ? TRUE : FALSE);
    m_ground->setVisible(visible);
    if (visible) { awaitPicture(); }
    if (visible && host->hasFocus()) { enterPage(Qt::OtherFocusReason); }
}

/**
 * Edge tells nobody when it has drawn. By the time it asks the page for a third frame, the first one should be on the screen. That only says that
 * time has passed: frames that change nothing do not wait for the picture of the first one, which other processes finish. After a busy start that
 * has taken up to 60 ms more. Not all of them are waited for: every change to a busy page pays for it, and what is left is less than one picture
 * on the screen.
 */
void View::awaitPicture()
{
    QElapsedTimer asked;
    asked.start();
    const QString script = u"new Promise(done => { let left = 3; "
                           "const next = () => { if (left-- > 0) { requestAnimationFrame(next); } else { done(1); } }; next(); })"_s;
    m_frames.run(script, [this, asked, now = ++m_timesShown](const QJsonValue& drawn)
    {
        if (drawn.toInt() != 1) { return; }
        const auto tell = [this, now] { if (now == m_timesShown && m_visible && m_host) { emit m_host->drawn(); } };
        if (asked.elapsed() > QuickFramesMs) { QTimer::singleShot(PictureMs, this, tell); }
        else { tell(); }
    });
}

bool View::isInFront() const
{
    return m_host && hub::isInFront(*m_host, m_fullScreen.get());
}

void View::enterPage(Qt::FocusReason reason)
{
    const Host* const host = activeHost();
    if (!m_controller || !m_visible || !host) { return; }
    // Already typing into the page: this focus change is only Qt catching up with it.
    const HWND window = host->nativeWindow();
    const HWND focus = GetFocus();
    if (focus && window && IsChild(window, focus)) { return; }
    m_controller->MoveFocus(reason == Qt::TabFocusReason       ? COREWEBVIEW2_MOVE_FOCUS_REASON_NEXT
                            : reason == Qt::BacktabFocusReason ? COREWEBVIEW2_MOVE_FOCUS_REASON_PREVIOUS
                                                               : COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

void View::onGotFocus()
{
    // The event can be late: by now the person may be typing somewhere else.
    Host* const host = activeHost();
    if (host && host->holdsKeyboard() && !host->hasFocus()) { host->setFocus(Qt::OtherFocusReason); }
}

void View::focusPage()
{
    Host* const host = activeHost();
    if (!host) { return; }
    if (host->hasFocus()) { enterPage(Qt::OtherFocusReason); }
    else { host->setFocus(Qt::OtherFocusReason); }
}

void View::onFullScreenChanged()
{
    const bool wanted = readFlag(m_page.get(), &ICoreWebView2::get_ContainsFullScreenElement);
    if (!wanted)
    {
        closeFullScreen();
        return;
    }
    if (m_fullScreen) { return; }
    if (!m_host || !m_host->isShown() || !m_host->isEnabled() || !isUserHere()) // Nor may it take the screen from another program.
    {
        leaveFullScreen();
        return;
    }
    m_fullScreen = std::make_unique<Host>(Host::Kind::FullScreen);
    watch(m_fullScreen.get());
    const QString site = url::originOf(url());
    m_fullScreen->setWindowTitle(site);
    m_fullScreen->setGeometry(m_host->screen()->geometry());
    m_fullScreen->showFullScreen();
    m_fullScreen->activateWindow();
    m_fullScreen->setFocus(Qt::OtherFocusReason);

    // So that a page cannot quietly draw a fake desktop. The notice is a window, since Edge's own covers any widget in
    // this one. Edge does not say which frame asked.
    const QString who = site.isEmpty() ? u"This page"_s : u"The page at %1, or a page inside it,"_s.arg(site);
    auto* const notice = new QLabel(m_fullScreen.get(), Qt::ToolTip | Qt::WindowTransparentForInput);
    notice->setTextFormat(Qt::PlainText);
    notice->setText(u"%1 is now full screen. Press Esc to leave."_s.arg(who));
    notice->setObjectName(u"fullScreenNotice"_s); // For the style sheet of the program.
    notice->setAttribute(Qt::WA_TranslucentBackground);
    notice->adjustSize();
    const QRect screen = m_fullScreen->geometry();
    notice->move(screen.center().x() - notice->width() / 2, screen.top() + FullScreenNoticeMargin);
    notice->show();
    QTimer::singleShot(FullScreenNoticeMs, notice, &QObject::deleteLater);

    // A question belongs to the window behind this one, and that gets the keyboard back after the answer. Esc would then
    // do nothing in here. Only a box counts, because Edge moves the keyboard between its windows by itself.
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, m_fullScreen.get(), [this, own = m_fullScreen.get()](const QWindow* now)
    {
        if (!now || now->type() != Qt::Dialog || own->windowHandle()->isAncestorOf(now, QWindow::IncludeTransients)) { return; }
        later([this] { leaveFullScreen(); });
    });
    m_hostSteppedAside = true;
    emit fullScreenChanged(true);
    m_hostSteppedAside = false;
}

void View::leaveFullScreen()
{
    if (m_page && readFlag(m_page.get(), &ICoreWebView2::get_ContainsFullScreenElement))
    {
        m_frames.run(u"void document.exitFullscreen().catch(() => {})"_s, [](const QJsonValue&) {});
    }
    closeFullScreen();
}

void View::closeFullScreen()
{
    if (!m_fullScreen) { return; }
    // Moved out of the window first; only then may Windows destroy it. deleteLater: this may be the window's own event.
    Host* const old = m_fullScreen.release();
    old->disconnect(this);
    attach();
    emit fullScreenChanged(false);                          // Before that window goes, so that the keyboard stays with this program.
    old->hide();
    old->deleteLater();
    focusPage();
}

// ---- Navigation --------------------------------------------------------------------------------------------------------

void View::load(const QUrl& url)
{
    if (!url::isWeb(url) || m_stage == Stage::Gone) { return; }
    if (m_stage == Stage::Ready)
    {
        navigate(url);
        return;
    }
    m_pendingUrl = url;
    if (m_stage == Stage::Failed) { start(); }
}

void View::navigate(const QUrl& url)
{
    m_appTarget = withRootPath(url);
    m_messages.appNavigates();
    const HRESULT started = m_page->Navigate(wide(url.toString(QUrl::FullyEncoded)));
    if (SUCCEEDED(started)) { return; }
    m_appTarget.clear();
    m_failedUrl = url;
    later([this, started] { emit loadFailed(LoadFailure::Other, describeError(started)); });
}

void View::reload(bool bypassCache)
{
    if (m_stage == Stage::Failed) { start(); }
    if (m_stage != Stage::Ready) { return; }
    if (!m_failedUrl.isEmpty())
    {
        navigate(std::exchange(m_failedUrl, {}));
        return;
    }
    startReload(bypassCache, false);
}

void View::reloadWithForm(bool bypassCache)
{
    if (m_stage == Stage::Ready) { startReload(bypassCache, true); }
}

/** Over DevTools: before a form is sent again, Reload() may ask with a box of Edge's own, and a page in the background would wait for it. */
void View::startReload(bool bypassCache, bool withForm)
{
    m_messages.appNavigates(withForm);
    m_holdsForm = !withForm;
    m_bypassesCache = bypassCache;
    const auto completed = makeCallback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
        m_scope, [this](HRESULT result, LPCWSTR) { if (FAILED(result) && m_page) { m_page->Reload(); } });
    const wchar_t* const how = bypassCache ? L"{\"ignoreCache\":true}" : L"{\"ignoreCache\":false}";
    if (FAILED(m_page->CallDevToolsProtocolMethod(L"Page.reload", how, completed.get()))) { m_page->Reload(); }
}

/** Whether this is a reload of ours that would send a form again. Only a request that sends something names its type. */
bool View::holdsForm(ICoreWebView2NavigationStartingEventArgs* args)
{
    if (!m_holdsForm) { return false; }
    const auto details = queryAs<ICoreWebView2NavigationStartingEventArgs3>(args);
    if (details && readValue(details.get(), &ICoreWebView2NavigationStartingEventArgs3::get_NavigationKind,
                             COREWEBVIEW2_NAVIGATION_KIND_NEW_DOCUMENT) != COREWEBVIEW2_NAVIGATION_KIND_RELOAD) { return false; }
    m_holdsForm = false;
    ComPtr<ICoreWebView2HttpRequestHeaders> headers;
    args->get_RequestHeaders(headers.put());
    BOOL sends = FALSE;
    return headers && SUCCEEDED(headers->Contains(L"Content-Type", &sends)) && sends;
}

void View::back()
{
    if (m_stage != Stage::Ready) { return; }
    m_messages.appNavigates();
    m_page->GoBack();
}

void View::forward()
{
    if (m_stage != Stage::Ready) { return; }
    m_messages.appNavigates();
    m_page->GoForward();
}

bool View::startedByApp(ICoreWebView2NavigationStartingEventArgs* args, const QUrl& target, UINT64 id)
{
    if (id != 0 && id == m_appNavigation) { return true; } // A redirect of it. 0: Edge gave no id.
    if (!m_appTarget.isEmpty() && withRootPath(target) == m_appTarget)
    {
        m_appTarget.clear();
        m_appNavigation = id;
        return true;
    }
    // Reloading and going back or forward only lead to pages that were allowed before.
    const auto details = queryAs<ICoreWebView2NavigationStartingEventArgs3>(args);
    return details && readValue(details.get(), &ICoreWebView2NavigationStartingEventArgs3::get_NavigationKind,
                                COREWEBVIEW2_NAVIGATION_KIND_NEW_DOCUMENT) != COREWEBVIEW2_NAVIGATION_KIND_NEW_DOCUMENT &&
           !readFlag(args, &ICoreWebView2NavigationStartingEventArgs::get_IsRedirected);
}

void View::onNavigationStarting(ICoreWebView2NavigationStartingEventArgs* borrowed)
{
    // Held here because the app may destroy this view while it decides.
    const ComPtr<ICoreWebView2NavigationStartingEventArgs> args(borrowed);
    const QString address = readText(args.get(), &ICoreWebView2NavigationStartingEventArgs::get_Uri);
    const QUrl target(address);
    const UINT64 id = readValue(args.get(), &ICoreWebView2NavigationStartingEventArgs::get_NavigationId, UINT64 { 0 });
    const bool clicked = readFlag(args.get(), &ICoreWebView2NavigationStartingEventArgs::get_IsUserInitiated);

    if (holdsForm(args.get()))
    {
        args->put_Cancel(TRUE);
        later([this, bypassCache = m_bypassesCache] { emit formHeld(bypassCache); });
        return;
    }

    bool allowed = isPageAddress(address);
    if (!allowed) { later([this, target, clicked] { m_delegate.externalLink(*this, target, clicked); }); }
    else if (address.startsWith("http"_L1, Qt::CaseInsensitive) && !startedByApp(args.get(), target, id))
    {
        const QPointer<View> self(this);
        allowed = m_delegate.allowNavigation(*this, target, clicked);
        if (!self)
        {
            args->put_Cancel(TRUE);
            return;
        }
    }

    if (!allowed)
    {
        args->put_Cancel(TRUE);
        // A redirect of the navigation under way ends it. A new one leaves the current page, and its loading, alone.
        if (id == m_navigation)
        {
            m_navigation = 0;
            setLoading(false);
        }
        return;
    }
    const QPointer<View> self(this);
    emit navigating(target);
    if (self) { offerNotifications(target); }
    if (!self)
    {
        args->put_Cancel(TRUE);
        return;
    }
    m_navigation = id;
    m_navigationUrl = target;
    m_becameDownload = false;
    m_isErrorPage = false;
    m_isLeaving = true;
    m_refusal->setLoading();
    m_untold.reset();
    if (m_asksAgain) { m_ground->setWindowGone(); }         // When Edge tells of its empty page, that may be on the screen already, in white.
    setLoading(true);
}

/**
 * Asks before the page can: pages read Notification.permission while they load, and nag when it says "default". Edge
 * answers that from the profile, so the app's answer has to be stored there. The app is asked again on every load.
 */
void View::offerNotifications(const QUrl& destination)
{
    const QString origin = url::originOf(destination);
    // Without ICoreWebView2_24 pages may not show any.
    if (origin.isEmpty() || !m_page.as<ICoreWebView2_24>()) { return; }
    ComPtr<ICoreWebView2Profile> profile;
    m_page->get_Profile(profile.put());
    const auto permissions = profile.as<ICoreWebView2Profile4>();
    if (!permissions) { return; }
    m_delegate.permission(*this, QUrl(origin), Permission::Notifications,
        [permissions, origin, builtIn = m_builtIn, stored = makeCallback<ICoreWebView2SetPermissionStateCompletedHandler>(
                                                       m_scope, [](HRESULT) {})](bool allowed)
        {
            // A no takes back what a former address of a custom app was given. Built-in apps keep their address, and
            // Google's share a profile: there a no to one would silence another.
            if (!allowed && builtIn) { return; }
            permissions->SetPermissionState(COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS, wide(origin),
                allowed ? COREWEBVIEW2_PERMISSION_STATE_ALLOW : COREWEBVIEW2_PERMISSION_STATE_DEFAULT, stored.get());
        });
}

/** Only without ICoreWebView2_18: keeps a frame from starting another program behind the app's back. */
void View::onFrameNavigationStarting(ICoreWebView2NavigationStartingEventArgs* args)
{
    const QString address = readText(args, &ICoreWebView2NavigationStartingEventArgs::get_Uri);
    if (isPageAddress(address) || address.startsWith("data:"_L1, Qt::CaseInsensitive) ||
        address.startsWith("about:"_L1, Qt::CaseInsensitive))
    {
        return;
    }
    args->put_Cancel(TRUE);
    if (!readFlag(args, &ICoreWebView2NavigationStartingEventArgs::get_IsUserInitiated)) { return; }
    later([this, target = QUrl(address)] { m_delegate.externalLink(*this, target, true); });
}

void View::onExternalScheme(ICoreWebView2LaunchingExternalUriSchemeEventArgs* args)
{
    // Never Edge's own "open this app?" box: one policy, the app's, decides about links to other programs.
    args->put_Cancel(TRUE);
    // Those of the page itself never get here: onNavigationStarting() has taken them. A frame needs a click.
    if (!readFlag(args, &ICoreWebView2LaunchingExternalUriSchemeEventArgs::get_IsUserInitiated)) { return; }
    const QUrl target(readText(args, &ICoreWebView2LaunchingExternalUriSchemeEventArgs::get_Uri));
    later([this, target] { m_delegate.externalLink(*this, target, true); });
}

void View::onContentLoading(ICoreWebView2ContentLoadingEventArgs* args)
{
    m_documentAge.start();
    m_findText.clear();
    m_isLeaving = false;
    m_frames.documentReplaced();
    m_messages.withdraw();      // Of the old document: Edge says so before the new one runs its first script.
    m_messages.documentChanged();
    m_isErrorPage = readFlag(args, &ICoreWebView2ContentLoadingEventArgs::get_IsErrorPage);
    if (m_isErrorPage)
    {
        m_ground->setNoDocument();
        return;
    }
    withdrawPasswordBox();      // Somebody has gone to another page instead. The one that asks is an error page for Edge, see below.
    m_failedUrl.clear();
    m_refusal->forget();
    m_ground->setCommitted();
    const QPointer<View> self(this);
    updateUrl();
    if (self) { emit navigationCommitted(m_url); }
}

void View::onNavigationCompleted(ICoreWebView2NavigationCompletedEventArgs* args)
{
    if (readValue(args, &ICoreWebView2NavigationCompletedEventArgs::get_NavigationId, UINT64 { 0 }) != m_navigation) { return; }
    m_navigation = 0;
    m_isLeaving = false;
    m_appTarget.clear();
    const std::optional<Failure> failure = m_becameDownload ? std::nullopt : failureOf(args);
    if (failure)
    {
        m_failedUrl = m_navigationUrl;
        m_refusal->forget();
    }
    else
    {
        const int status = m_becameDownload ? 0 : httpStatusOf(args);
        m_ground->setLoaded();
        m_refusal->setLoaded(status);
        m_asksAgain = status == 401 && url::originOf(m_navigationUrl) == m_passwordHost;
    }
    if (failure && failure->mayBeQuestion)
    {
        m_untold = failure;
        waitForQuestion();
    }
    else { endLoading(failure); }
}

void View::endLoading(const std::optional<Failure>& failure)
{
    const QPointer<View> self(this);
    setLoading(false);
    if (self && failure) { emit loadFailed(failure->kind, failure->message); }
}

/**
 * When a server wants a name and a password, Edge ends the navigation as failed, with an empty page, and asks for them before it says
 * so or after. Whatever the answer, it then loads the page once more, and after a no that is what the server had sent. So all of this
 * is still loading. An app that heard of a failure would take the page out of its window, and out of sight no question may come up.
 */
void View::waitForQuestion()
{
    if (m_untold) { m_questionTimer.start(); }
}

std::optional<View::Failure> View::failureOf(ICoreWebView2NavigationCompletedEventArgs* args) const
{
    if (readFlag(args, &ICoreWebView2NavigationCompletedEventArgs::get_IsSuccess)) { return std::nullopt; }
    // The server answered, if only with its own error page. That page is on screen, so nothing failed to load. Without one it
    // sent only the number.
    const int http = httpStatusOf(args);
    const auto status = readValue(args, &ICoreWebView2NavigationCompletedEventArgs::get_WebErrorStatus,
                                  COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN);
    if (http >= 400 && m_isErrorPage)
    {
        const LoadFailure kind = http == RefusalWatch::Refused ? LoadFailure::Refused : LoadFailure::Other;
        return Failure { kind, u"The site answered with error %1 and nothing else."_s.arg(http), http == 401 };
    }
    if (http >= 400 || (http > 0 && status == COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN)) { return std::nullopt; }
    switch (status)
    {
    case COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED: // Stopped, replaced by another navigation, or refused by us.
        return std::nullopt;

    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_EXPIRED:
        return Failure { LoadFailure::Certificate, u"The site's security certificate has expired."_s };
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT:
        return Failure { LoadFailure::Certificate, u"The site's security certificate belongs to another site."_s };
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_REVOKED:
        return Failure { LoadFailure::Certificate, u"The site's security certificate was withdrawn."_s };
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID:
    case COREWEBVIEW2_WEB_ERROR_STATUS_CLIENT_CERTIFICATE_CONTAINS_ERRORS:
        return Failure { LoadFailure::Certificate, u"The site's security certificate is not valid."_s };

    case COREWEBVIEW2_WEB_ERROR_STATUS_DISCONNECTED:
        return Failure { LoadFailure::Network, u"There is no internet connection."_s };
    case COREWEBVIEW2_WEB_ERROR_STATUS_HOST_NAME_NOT_RESOLVED:
        return Failure { LoadFailure::Network, u"The site's address could not be found."_s };
    case COREWEBVIEW2_WEB_ERROR_STATUS_TIMEOUT:
        return Failure { LoadFailure::Network, u"The site took too long to answer."_s };
    case COREWEBVIEW2_WEB_ERROR_STATUS_SERVER_UNREACHABLE:
    case COREWEBVIEW2_WEB_ERROR_STATUS_CANNOT_CONNECT:
        return Failure { LoadFailure::Network, u"The site could not be reached."_s };
    case COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED:
    case COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_RESET:
        return Failure { LoadFailure::Network, u"The connection to the site was interrupted."_s };

    case COREWEBVIEW2_WEB_ERROR_STATUS_VALID_PROXY_AUTHENTICATION_REQUIRED:
        return Failure { LoadFailure::Other, u"The network's proxy server asks for a password, which Comms Hub does not send."_s };
    case COREWEBVIEW2_WEB_ERROR_STATUS_VALID_AUTHENTICATION_CREDENTIALS_REQUIRED:
        return Failure { LoadFailure::Other, u"This page needs a user name and a password. Reload it to be asked for them."_s, true };
    case COREWEBVIEW2_WEB_ERROR_STATUS_REDIRECT_FAILED:
        return Failure { LoadFailure::Redirects, u"The site redirected too often."_s };
    default: // Edge has no name for it. What is left is nearly always a connection that broke off.
        return Failure { LoadFailure::Network, u"The page could not be loaded."_s };
    }
}

void View::updateUrl()
{
    const QUrl current(readText(m_page.get(), &ICoreWebView2::get_Source));
    if (current == m_url) { return; }
    m_url = current;
    if (m_signIn.hasLeft(current)) { m_runtime->profiles().signInLeft(m_profile); }
    emit urlChanged(current);
}

void View::updateHistory()
{
    m_canGoBack = readFlag(m_page.get(), &ICoreWebView2::get_CanGoBack);
    m_canGoForward = readFlag(m_page.get(), &ICoreWebView2::get_CanGoForward);
    emit historyChanged();
}

void View::setLoading(bool loading)
{
    if (m_loading == loading) { return; }
    m_loading = loading;
    if (!loading) { m_ground->setVisible(m_visible); }      // The old page may have stayed, and needs its white again.
    emit loadingChanged(loading);
}

// ---- Requests the page makes -------------------------------------------------------------------------------------------

std::shared_ptr<PendingDecision> View::remember(std::shared_ptr<PendingDecision> decision)
{
    if (!decision) { return nullptr; }
    std::erase_if(m_decisions, [](const auto& waiting)
    {
        const auto known = waiting.lock();
        return !known || !known->isOpen();
    });
    // Letting go of it refuses the request.
    if (m_decisions.size() >= MaxOpenDecisions) { return nullptr; }
    m_decisions.push_back(decision);
    return decision;
}

void View::onNewWindow(ICoreWebView2NewWindowRequestedEventArgs* args)
{
    // Set before anything else: whatever goes wrong from here on, Edge must not open a window of its own.
    args->put_Handled(TRUE);

    auto request = std::make_shared<NewWindowRequest>();
    request->url = QUrl(readText(args, &ICoreWebView2NewWindowRequestedEventArgs::get_Uri));
    if (request->url.isEmpty()) { request->url = QUrl(u"about:blank"_s); }
    request->userInitiated = readFlag(args, &ICoreWebView2NewWindowRequestedEventArgs::get_IsUserInitiated);
    request->requestedGeometry = requestedGeometry(args);

    // Handled and no new window means blocked, so refusing takes no more than completing the deferral.
    auto decision = remember(deferDecision<ICoreWebView2NewWindowRequestedEventArgs>(
        args, [](ICoreWebView2NewWindowRequestedEventArgs*, bool) {}));
    if (!decision) { return; }
    request->accept = [held = HeldWindow { m_browser, ComPtr<ICoreWebView2NewWindowRequestedEventArgs>(args), std::move(decision) }](
                          WebView* popup)
    {
        if (auto* const view = qobject_cast<View*>(popup)) { view->becomeWindow(held); }
    };
    later([this, request = std::move(request)] { m_delegate.newWindow(*this, request); });
}

std::optional<QRect> View::requestedGeometry(ICoreWebView2NewWindowRequestedEventArgs* args) const
{
    ComPtr<ICoreWebView2WindowFeatures> features;
    if (FAILED(args->get_WindowFeatures(features.put())) || !features ||
        !readFlag(features.get(), &ICoreWebView2WindowFeatures::get_HasSize))
    {
        return std::nullopt;
    }
    // Unsigned in the interface, but a window on a screen to the left has a negative position.
    const auto number = [&](HRESULT (STDMETHODCALLTYPE ICoreWebView2WindowFeatures::*getter)(UINT32*))
    { return std::clamp(static_cast<int>(readValue(features.get(), getter, UINT32 { 0 })), -100000, 100000); };
    const QSize size(number(&ICoreWebView2WindowFeatures::get_Width), number(&ICoreWebView2WindowFeatures::get_Height));
    if (size.isEmpty()) { return std::nullopt; }

    QRect wanted(QPoint(0, 0), size);
    if (readFlag(features.get(), &ICoreWebView2WindowFeatures::get_HasPosition))
    {
        wanted.moveTo(number(&ICoreWebView2WindowFeatures::get_Left), number(&ICoreWebView2WindowFeatures::get_Top));
    }
    else if (m_host) { wanted.moveCenter(m_host->window()->frameGeometry().center()); }
    return wanted;
}

void View::onPermission(ICoreWebView2PermissionRequestedEventArgs* args)
{
    // Refused until someone says otherwise, not written into the profile, and never shown as Edge's own question.
    args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
    if (const auto handled = queryAs<ICoreWebView2PermissionRequestedEventArgs2>(args)) { handled->put_Handled(TRUE); }
    if (const auto saved = queryAs<ICoreWebView2PermissionRequestedEventArgs3>(args)) { saved->put_SavesInProfile(FALSE); }

    std::optional<Permission> wanted;
    bool areMoreDownloads = false;
    switch (readValue(args, &ICoreWebView2PermissionRequestedEventArgs::get_PermissionKind,
                      COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION))
    {
    case COREWEBVIEW2_PERMISSION_KIND_CAMERA: wanted = Permission::Camera; break;
    case COREWEBVIEW2_PERMISSION_KIND_MICROPHONE: wanted = Permission::Microphone; break;
    case COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ: wanted = Permission::ClipboardRead; break;
    case COREWEBVIEW2_PERMISSION_KIND_LOOPBACK_NETWORK: wanted = Permission::ThisComputer; break;
    case COREWEBVIEW2_PERMISSION_KIND_LOCAL_NETWORK: wanted = Permission::LocalNetwork; break;
    case COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS:
        if (m_page.as<ICoreWebView2_24>()) { wanted = Permission::Notifications; }
        break;
    case COREWEBVIEW2_PERMISSION_KIND_AUTOPLAY:                    // Calls have to ring.
        args->put_State(COREWEBVIEW2_PERMISSION_STATE_ALLOW);
        return;
    case COREWEBVIEW2_PERMISSION_KIND_MULTIPLE_AUTOMATIC_DOWNLOADS: // From the second one of a site without a click in between.
        areMoreDownloads = true;
        break;
    default: break;
    }
    const QUrl origin = originUrl(readText(args, &ICoreWebView2PermissionRequestedEventArgs::get_Uri));
    if ((!wanted && !areMoreDownloads) || origin.isEmpty()) { return; }

    auto decision = remember(deferDecision<ICoreWebView2PermissionRequestedEventArgs>(
        args, [](ICoreWebView2PermissionRequestedEventArgs* request, bool allowed)
        {
            request->put_State(allowed ? COREWEBVIEW2_PERMISSION_STATE_ALLOW : COREWEBVIEW2_PERMISSION_STATE_DENY);
            // The one answer that is stored, or the page would go on reading "default". See offerNotifications().
            const auto kind = readValue(request, &ICoreWebView2PermissionRequestedEventArgs::get_PermissionKind,
                                        COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION);
            const auto saved = queryAs<ICoreWebView2PermissionRequestedEventArgs3>(request);
            if (allowed && kind == COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS && saved) { saved->put_SavesInProfile(TRUE); }
        }));
    if (!decision) { return; }

    if (areMoreDownloads)
    {
        later([this, origin, decision = std::move(decision)]
              { m_delegate.moreDownloads(*this, origin, [decision](bool allowed) { decision->answer(allowed); }); });
        return;
    }
    if (*wanted == Permission::Camera || *wanted == Permission::Microphone)
    {
        m_mediaRequests.push_back({ origin, *wanted, std::move(decision) });
        if (!m_mediaTimer.isActive()) { m_mediaTimer.start(); }
        return;
    }
    later([this, origin, permission = *wanted, decision = std::move(decision)]
          { m_delegate.permission(*this, origin, permission, [decision](bool allowed) { decision->answer(allowed); }); });
}

void View::askMediaRequests()
{
    std::vector<MediaRequest> requests = std::exchange(m_mediaRequests, {});
    const QPointer<View> self(this);
    while (self && !requests.empty())
    {
        const MediaRequest first = std::move(requests.front());
        requests.erase(requests.begin());
        const auto other = std::ranges::find_if(requests, [&](const MediaRequest& request)
        { return request.origin == first.origin && request.permission != first.permission; });
        if (other == requests.end())
        {
            m_delegate.permission(*this, first.origin, first.permission,
                                  [decision = first.decision](bool allowed) { decision->answer(allowed); });
            continue;
        }
        const auto second = other->decision;
        requests.erase(other);
        m_delegate.permission(*this, first.origin, Permission::CameraAndMicrophone,
                              [decision = first.decision, second](bool allowed)
                              {
                                  decision->answer(allowed);
                                  second->answer(allowed);
                              });
    }
}

void View::onScreenCapture(ICoreWebView2ScreenCaptureStartingEventArgs* args)
{
    args->put_Handled(TRUE);
    args->put_Cancel(TRUE);

    ComPtr<ICoreWebView2FrameInfo> frame;
    args->get_OriginalSourceFrameInfo(frame.put());
    const QUrl origin = originUrl(readText(frame.get(), &ICoreWebView2FrameInfo::get_Source));
    if (origin.isEmpty()) { return; }

    // Allowed means that Edge goes on to its own picker, where the person chooses what to share.
    auto decision = remember(deferDecision<ICoreWebView2ScreenCaptureStartingEventArgs>(
        args, [](ICoreWebView2ScreenCaptureStartingEventArgs* request, bool allowed)
        { request->put_Cancel(allowed ? FALSE : TRUE); }));
    if (!decision) { return; }
    later([this, origin, decision = std::move(decision)]
    {
        m_delegate.permission(*this, origin, Permission::ScreenCapture,
                              [decision](bool allowed) { decision->answer(allowed); });
    });
}

void View::onNotification(ICoreWebView2NotificationReceivedEventArgs* args)
{
    // Edge's own toast would ignore the app's switches for sound, focus and "do not disturb".
    if (FAILED(args->put_Handled(TRUE))) { return; }
    ComPtr<ICoreWebView2Notification> notification;
    if (FAILED(args->get_Notification(notification.put())) || !notification) { return; }
    const QUrl origin = originUrl(readText(args, &ICoreWebView2NotificationReceivedEventArgs::get_SenderOrigin));
    later([this, shown = m_notifications.take(notification.get(), origin)] { m_delegate.notification(*this, shown); });
}

void View::onDownload(ICoreWebView2DownloadStartingEventArgs* args)
{
    args->put_Handled(TRUE); // Hides Edge's own download window.
    args->put_Cancel(TRUE);

    ComPtr<ICoreWebView2DownloadOperation> operation;
    if (FAILED(args->get_DownloadOperation(operation.put())) || !operation) { return; }
    const QUrl address(readText(operation.get(), &ICoreWebView2DownloadOperation::get_Uri));
    if (address == m_navigationUrl) { m_becameDownload = true; }
    const QString proposed = readText(args, &ICoreWebView2DownloadStartingEventArgs::get_ResultFilePath);
    const QString name = url::safeFileName(QFileInfo(QDir::fromNativeSeparators(proposed)).fileName());

    auto decision = remember(deferDecision<ICoreWebView2DownloadStartingEventArgs>(
        args, [](ICoreWebView2DownloadStartingEventArgs* request, bool allowed)
        { request->put_Cancel(allowed ? FALSE : TRUE); }));
    if (!decision) { return; }
    later([this, held = ComPtr<ICoreWebView2DownloadStartingEventArgs>(args), operation, name, address, decision = std::move(decision)]
    {
        // May show a "Save as" box and return much later.
        const QPointer<View> self(this);
        const QString path = m_delegate.downloadPath(*this, name, { .url = address, .isUnasked = false, .again = {} });
        if (!self || path.isEmpty() || !decision->isOpen() ||
            FAILED(held->put_ResultFilePath(wide(QDir::toNativeSeparators(path)))))
        {
            decision->answer(false);
            return;
        }
        m_downloads.follow(operation, path);
        decision->answer(true);
    });
}

/** The page stands still until this is answered, so it always is: see PageMessages. */
void View::onScriptDialog(ICoreWebView2ScriptDialogOpeningEventArgs* args)
{
    PageMessages::Message message;
    message.origin = QUrl(readText(args, &ICoreWebView2ScriptDialogOpeningEventArgs::get_Uri));
    message.text = readText(args, &ICoreWebView2ScriptDialogOpeningEventArgs::get_Message, PageMessages::MaxLength);
    message.suggestion = readText(args, &ICoreWebView2ScriptDialogOpeningEventArgs::get_DefaultText, PageMessages::MaxLength);
    switch (readValue(args, &ICoreWebView2ScriptDialogOpeningEventArgs::get_Kind, COREWEBVIEW2_SCRIPT_DIALOG_KIND_ALERT))
    {
    case COREWEBVIEW2_SCRIPT_DIALOG_KIND_CONFIRM: message.kind = PageMessages::Kind::Confirm; break;
    case COREWEBVIEW2_SCRIPT_DIALOG_KIND_PROMPT: message.kind = PageMessages::Kind::Prompt; break;
    case COREWEBVIEW2_SCRIPT_DIALOG_KIND_BEFOREUNLOAD: message.kind = PageMessages::Kind::Leave; break;
    default: break;
    }

    // Without the word "accept" it is a no.
    auto decision = remember(deferDecision<ICoreWebView2ScriptDialogOpeningEventArgs>(
        args, [](ICoreWebView2ScriptDialogOpeningEventArgs* request, bool yes) { if (yes) { request->Accept(); } }));
    if (!decision) { return; }
    later([this, message, held = ComPtr<ICoreWebView2ScriptDialogOpeningEventArgs>(args), decision = std::move(decision)]
    {
        m_messages.ask(message, [this, held, decision, alive = m_scope.token(), kind = message.kind](const PageMessages::Answer& answer)
        {
            if (answer.yes && kind == PageMessages::Kind::Prompt) { held->put_ResultText(wide(answer.text)); }
            decision->answer(answer.yes);
            // This view may be going, which is why its box has gone.
            if (*alive && kind == PageMessages::Kind::Leave && !answer.yes) { stayed(); }
        });
    });
}

/**
 * A server wants a user name and a password (HTTP authentication). Only for the page itself, and only while someone looks at it: a
 * picture or frame from elsewhere must not be able to ask for a password here, and an app in the background must not put a box in
 * front of another one. What a proxy wants is refused as well. Where that is the account of Windows, Edge has answered it already.
 */
void View::onPasswordRequest(ICoreWebView2BasicAuthenticationRequestedEventArgs* args)
{
    const QUrl address(readText(args, &ICoreWebView2BasicAuthenticationRequestedEventArgs::get_Uri));
    const QString host = url::originOf(address);
    const auto isFrom = [&host](const QUrl& page) { return url::originOf(page) == host; };
    const bool isForPage = !host.isEmpty() && (m_navigation != 0 ? isFrom(m_navigationUrl) : isFrom(m_url) || isFrom(m_failedUrl));
    if (!isForPage || !isInFront())
    {
        args->put_Cancel(TRUE);
        return;
    }
    waitForQuestion();                                      // For what comes of it, from now on.
    auto decision = remember(deferDecision<ICoreWebView2BasicAuthenticationRequestedEventArgs>(
        args, [](ICoreWebView2BasicAuthenticationRequestedEventArgs* request, bool yes) { request->put_Cancel(yes ? FALSE : TRUE); }));
    if (!decision) { return; }

    const QString challenge = readText(args, &ICoreWebView2BasicAuthenticationRequestedEventArgs::get_Challenge);
    const bool isForWindows = challenge.startsWith("NTLM"_L1, Qt::CaseInsensitive) || challenge.startsWith("Negotiate"_L1, Qt::CaseInsensitive);
    const SignInDialog::Question question { .serviceName = m_name, .host = host, .isProxy = false,
                                            .isEncrypted = address.scheme() == "https"_L1, .isForWindows = isForWindows };
    later([this, question, request = PasswordRequest { ComPtr<ICoreWebView2BasicAuthenticationRequestedEventArgs>(args), std::move(decision) }]
          { askForPassword(question, request); });
}

void View::askForPassword(const SignInDialog::Question& question, PasswordRequest request)
{
    if (m_passwordBox)
    {
        // One box at a time. The parts of one page get one answer.
        if (question.host == m_passwordHost) { m_passwordRequests.push_back(std::move(request)); }
        return;                                             // Any other one is refused by letting go of it.
    }
    if (!isInFront() || !m_passwords.take(QString(), static_cast<qint64>(GetTickCount64()))) { return; }
    leaveFullScreen();
    auto* const box = new SignInDialog(question, *m_host);
    m_passwordBox = box;
    m_passwordHost = question.host;
    m_passwordRequests.push_back(std::move(request));
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QDialog::finished, this, [this, box](int button)
    {
        m_passwordBox.clear();
        if (button == 1) { givePassword(box->user(), box->password()); }
        else { m_passwordRequests.clear(); }
        waitForQuestion();
    });
    // One that goes down with the window it belongs to does not say that it has finished.
    connect(box, &QObject::destroyed, this, [this, box]
    {
        if (m_passwordBox && m_passwordBox != box) { return; }  // Another one is open. This one is still in the pointer: a widget says so early.
        m_passwordBox.clear();
        m_passwordRequests.clear();
        waitForQuestion();
    });
    box->show();
    box->raise();
}

void View::givePassword(const QString& user, const QString& password)
{
    for (const PasswordRequest& request : std::exchange(m_passwordRequests, {}))
    {
        ComPtr<ICoreWebView2BasicAuthenticationResponse> response;
        // Without a word in either of them Edge would bring up a box of its own.
        const bool isFilled = !(user.isEmpty() && password.isEmpty()) && SUCCEEDED(request.args->get_Response(response.put())) && response &&
                              SUCCEEDED(response->put_UserName(wide(user))) && SUCCEEDED(response->put_Password(wide(password)));
        request.decision->answer(isFilled);
    }
}

void View::withdrawPasswordBox()
{
    if (QDialog* const box = std::exchange(m_passwordBox, nullptr))
    {
        box->disconnect(this);
        box->hide();
        box->deleteLater();
    }
    m_passwordRequests.clear();
    m_untold.reset();
}

/** What was to come does not. Edge need not say so, since nothing has failed. */
void View::stayed()
{
    m_appTarget.clear();
    m_holdsForm = false;                                    // Or it would stop the page's own reload one day, and ask out of nowhere.
    if (!std::exchange(m_isLeaving, false)) { return; }
    m_navigation = 0;
    setLoading(false);
}

PageMessages::Page View::messagePage(const QString& name)
{
    return { .name = name, .url = [this] { return QUrl(readText(m_page.get(), &ICoreWebView2::get_Source)); },
             .isInFront = [this] { return isInFront(); }, .widget = [this] { return m_host.data(); },
             .leaveFullScreen = [this] { leaveFullScreen(); } };
}

// ---- The rest ----------------------------------------------------------------------------------------------------------

void View::onProcessFailed(ICoreWebView2ProcessFailedEventArgs* args)
{
    const auto kind = readValue(args, &ICoreWebView2ProcessFailedEventArgs::get_ProcessFailedKind,
                                COREWEBVIEW2_PROCESS_FAILED_KIND_UNKNOWN_PROCESS_EXITED);
    const bool browserGone = kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED;
    // Edge restarts its helpers by itself. A renderer that merely hangs often comes back, and until it does
    // queryGuestState() times out, which is how the app notices.
    if (!browserGone && kind != COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) { return; }

    if (browserGone && m_end != ProfileKeeper::End::Lost)
    {
        m_end = ProfileKeeper::End::Lost;
        m_runtime->discardEnvironment(m_browser);
        m_frames.dropQuestions(); // Their answers may still come, all of them errors, and each asks the page for more.
    }
    if (m_stage == Stage::Gone) { return; } // The page's own process was the first to go.
    m_stage = Stage::Gone;
    if (!browserGone) { m_end = ProfileKeeper::End::Crashed; }

    const auto details = queryAs<ICoreWebView2ProcessFailedEventArgs2>(args);
    QString reason;
    switch (readValue(details.get(), &ICoreWebView2ProcessFailedEventArgs2::get_Reason,
                      COREWEBVIEW2_PROCESS_FAILED_REASON_UNEXPECTED))
    {
    case COREWEBVIEW2_PROCESS_FAILED_REASON_CRASHED: reason = u"crashed"_s; break;
    case COREWEBVIEW2_PROCESS_FAILED_REASON_OUT_OF_MEMORY: reason = u"out of memory"_s; break;
    case COREWEBVIEW2_PROCESS_FAILED_REASON_TERMINATED: reason = u"ended by another program"_s; break;
    case COREWEBVIEW2_PROCESS_FAILED_REASON_LAUNCH_FAILED: reason = u"could not start"_s; break;
    case COREWEBVIEW2_PROCESS_FAILED_REASON_PROFILE_DELETED: reason = u"its data was deleted"_s; break;
    case COREWEBVIEW2_PROCESS_FAILED_REASON_INTEGRITY_FAILURE: reason = u"blocked by Windows security"_s; break;
    default: break;
    }

    // After this event, since the app puts the page away at once, and Edge goes on with it when we return.
    later([this, reason]
    {
        if (m_end == ProfileKeeper::End::Lost) { forgetPage(); }
        m_messages.withdraw();
        withdrawPasswordBox();
        emit rendererGone(reason);
    });
}

void View::onKey(ICoreWebView2AcceleratorKeyPressedEventArgs* borrowed)
{
    const ComPtr<ICoreWebView2AcceleratorKeyPressedEventArgs> args(borrowed);
    const auto kind = readValue(args.get(), &ICoreWebView2AcceleratorKeyPressedEventArgs::get_KeyEventKind,
                                COREWEBVIEW2_KEY_EVENT_KIND_KEY_UP);
    if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) { return; }

    const UINT virtualKey = readValue(args.get(), &ICoreWebView2AcceleratorKeyPressedEventArgs::get_VirtualKey, UINT { 0 });
    const auto status = readValue(args.get(), &ICoreWebView2AcceleratorKeyPressedEventArgs::get_PhysicalKeyStatus,
                                  COREWEBVIEW2_PHYSICAL_KEY_STATUS {});
    Qt::KeyboardModifiers modifiers;
    modifiers.setFlag(Qt::ShiftModifier, isHeld(VK_SHIFT));
    modifiers.setFlag(Qt::ControlModifier, isHeld(VK_CONTROL));
    modifiers.setFlag(Qt::AltModifier, isHeld(VK_MENU)); // AltGr shows up as Ctrl and Alt together, as in Qt.
    modifiers.setFlag(Qt::MetaModifier, isHeld(VK_LWIN) || isHeld(VK_RWIN));
    modifiers.setFlag(Qt::KeypadModifier, (virtualKey >= VK_NUMPAD0 && virtualKey <= VK_NUMPAD9) ||
                                              virtualKey == VK_ADD || virtualKey == VK_SUBTRACT);

    // The way out of full screen may not depend on the page letting the key through.
    if (m_fullScreen && virtualKey == VK_ESCAPE && !modifiers)
    {
        args->put_Handled(TRUE);
        later([this] { leaveFullScreen(); });
        return;
    }

    const int key = qtKeyFor(virtualKey, status.ScanCode, modifiers.testFlag(Qt::ShiftModifier));
    // This view may be gone when the call returns; the arguments are ours.
    if (key != 0 && m_delegate.keyPressed(*this, key, modifiers, status.WasKeyDown != FALSE)) { args->put_Handled(TRUE); }
}

void View::setZoom(double factor)
{
    m_zoom = std::clamp(factor, 0.25, 5.0);
    if (m_stage == Stage::Ready) { m_controller->put_ZoomFactor(*m_zoom); }
}

void View::onZoomChanged()
{
    // A popup never sets a zoom. It shares its site's with the app's page, which must not be fought over.
    if (!m_zoom) { return; }
    const double factor = readValue(m_controller.get(), &ICoreWebView2Controller::get_ZoomFactor, *m_zoom);
    if (std::abs(factor - *m_zoom) < ZoomTolerance) { return; }
    if (m_documentAge.isValid() && !m_documentAge.hasExpired(ZoomSettleMs))
    {
        m_controller->put_ZoomFactor(*m_zoom);
        return;
    }
    m_zoom = factor;
    emit zoomChanged(factor);
}

void View::find(const QString& text, bool forward)
{
    const QString wanted = text.left(MaxFindLength);
    if (!m_find)
    {
        if (!wanted.isEmpty()) { later([this] { emit findResult(0, 0); }); }
        return;
    }
    if (wanted.isEmpty())
    {
        m_findText.clear();
        m_find->Stop();
        return;
    }
    if (wanted == m_findText)
    {
        if (forward) { m_find->FindNext(); }
        else { m_find->FindPrevious(); }
        return;
    }

    ComPtr<ICoreWebView2FindOptions> options;
    const auto environment = m_browser->environment.as<ICoreWebView2Environment15>();
    if (!environment || FAILED(environment->CreateFindOptions(options.put())) ||
        FAILED(options->put_FindTerm(wide(wanted))) || FAILED(options->put_SuppressDefaultFindDialog(TRUE)))
    {
        return;
    }
    options->put_ShouldHighlightAllMatches(TRUE);
    m_findText.clear(); // The old session's last events are not results of the new text.
    m_find->Stop();     // Only a stopped session starts again from the first match.
    m_findText = wanted;
    const auto started = makeCallback<ICoreWebView2FindStartCompletedHandler>(m_scope, [this](HRESULT) { onFindChanged(); });
    m_find->Start(options.get(), started.get());
}

void View::pressFind()
{
    if (m_stage != Stage::Ready) { return; }
    // Not a key of the keyboard, so it does not come by onKey().
    constexpr LPCWSTR Down = L"{\"type\":\"rawKeyDown\",\"modifiers\":2,\"windowsVirtualKeyCode\":70,\"code\":\"KeyF\",\"key\":\"f\"}";
    constexpr LPCWSTR Up = L"{\"type\":\"keyUp\",\"modifiers\":2,\"windowsVirtualKeyCode\":70,\"code\":\"KeyF\",\"key\":\"f\"}";
    m_page->CallDevToolsProtocolMethod(L"Input.dispatchKeyEvent", Down, nullptr);
    m_page->CallDevToolsProtocolMethod(L"Input.dispatchKeyEvent", Up, nullptr);
}

void View::onFindChanged()
{
    if (m_findText.isEmpty()) { return; }
    const int total = std::max(0, static_cast<int>(readValue(m_find.get(), &ICoreWebView2Find::get_MatchCount, INT32 { 0 })));
    const int active = readValue(m_find.get(), &ICoreWebView2Find::get_ActiveMatchIndex, INT32 { 0 });
    emit findResult(std::clamp(active, 0, total), total);
}

void View::openDevTools()
{
    if (m_stage == Stage::Ready) { m_page->OpenDevToolsWindow(); }
}

void View::setPace(Pace pace)
{
    if (std::exchange(m_pace, pace) != pace && m_stage == Stage::Ready) { applyPace(); }
}

/**
 * Edge has nothing for a slow page. One that is hidden trims its memory, but not its picture while that stands in for the next page's. That it
 * stops drawing comes with its window, see updateVisibility().
 */
void View::applyPace()
{
    if (const auto memory = m_page.as<ICoreWebView2_19>())
    {
        const bool trims = m_pace == Pace::Hidden && m_host && m_host->isEnabled();
        memory->put_MemoryUsageTargetLevel(trims ? COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW : COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL);
    }
}

void View::setMuted(bool muted)
{
    if (std::exchange(m_muted, muted) != muted && m_stage == Stage::Ready) { m_page->put_IsMuted(muted ? TRUE : FALSE); }
}

void View::queryGuestState(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback)
{
    if (m_stage != Stage::Ready)
    {
        later([callback = std::move(callback)] { callback({}); });
        return;
    }
    m_frames.query(askUnload, timeoutMs, [this, mark = m_messages.mark(), callback = std::move(callback)](GuestState state)
    {
        state.heldByBox = m_messages.wasOpenSince(mark);
        callback(state);
    });
}

QList<qint64> View::processIds() const
{
    if (m_stage != Stage::Ready) { return {}; }
    const auto framed = m_page.as<ICoreWebView2_20>();
    return m_runtime->rendererProcesses(readValue(framed.get(), &ICoreWebView2_20::get_FrameId, UINT32 { 0 }));
}

} // namespace hub::webview2
