/**
 * @file WebView2Runtime.cpp
 * @brief Loader, environment options, controller creation and the process snapshot.
 */
#include "engine/webview2/WebView2Runtime.h"

#include "engine/common/LastOpened.h"
#include "engine/common/StorageLogs.h"
#include "engine/webview2/WebView2Store.h"
#include "update/Copy.h"

#include <QCoreApplication>
#include <QDir>
#include <QLocale>
#include <QLoggingCategory>
#include <QSet>

#include <algorithm>
#include <cstring>
#include <string>

using namespace Qt::StringLiterals;

namespace hub::webview2
{

namespace
{

/**
 * The oldest runtime this backend can work with, roughly the first with script locales per profile. Not the version of
 * the SDK, which is the usual default: a somewhat older runtime works too, because every newer interface is optional
 * here. onEnvironment() checks what is really needed.
 */
constexpr auto OldestRuntime = L"110.0.1587.40";

/**
 * The complete list of switches the browser process gets from us. Chat apps ring for a call without a click, which
 * Edge's autoplay rule would silence. The cache limit is per profile (64 MB); without it Edge takes a share of the disk.
 * The list of servers that may have the account of Windows for the asking (NTLM, Negotiate) has one name on it, which nobody can
 * have. Without a list that is every server that Windows counts to the company's network, and a stranger on the same Wi-Fi may be
 * one. Such a server now has to ask, see View::onPasswordRequest().
 * Some versions of Edge, 159 for one, give each page a new kind of window, the "minimal" one. There Edge's main process, and with it every open
 * page, could end when a page was closed that had been out of sight for two minutes. Microsoft does not document the name of that feature. It is
 * from https://github.com/MicrosoftEdge/WebView2Feedback/issues/5810, and an Edge that does not know it ignores it.
 * Nothing here may touch the sandbox, site isolation, SmartScreen or debugging.
 */
constexpr auto BrowserArguments =
    L"--autoplay-policy=no-user-gesture-required --disk-cache-size=67108864 --auth-server-allowlist=comms-hub.invalid "
    L"--disable-features=msWebView2EnableMinimalWindow";

/** With --no-gpu. Edge still has its process for drawing, without the driver of the card in it. */
constexpr auto WithoutGraphicsCard = L" --disable-gpu";
bool isWithoutGraphicsCard = false;

/** After this long without an answer the environment may be asked for again. */
constexpr qint64 EnvironmentAnswerMs = 30000;
/** For the old browser process to end after its last page. Longer than an eraser takes, shorter than a new page waits. */
constexpr int LeaveMs = 50000;
/** How old a process snapshot may get before asking for figures starts a new one. */
constexpr qint64 ProcessSnapshotMs = 2000;
/** A snapshot that never arrived (the browser process died) must not block the next one for ever. */
constexpr qint64 ProcessAnswerMs = 15000;

HRESULT copyText(const wchar_t* text, LPWSTR* out)
{
    if (!out) { return E_POINTER; }
    *out = nullptr;
    if (!text) { return S_OK; }
    const std::size_t bytes = (std::wcslen(text) + 1) * sizeof(wchar_t);
    auto* copy = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
    if (!copy) { return E_OUTOFMEMORY; }
    std::memcpy(copy, text, bytes);
    *out = copy;
    return S_OK;
}

#if defined(__GNUC__) // As in ComSupport.h.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif

/** Fixed, read-only options: nothing in this process can add a switch to them. The other option interfaces are absent on
 *  purpose, so their documented defaults apply (tracking prevention on, extensions off). A runtime that is older than the second
 *  one here never asks for it, and shares the folder as before. */
class EnvironmentOptions final : public ComObject<ICoreWebView2EnvironmentOptions>, public ICoreWebView2EnvironmentOptions2
{
public:
    explicit EnvironmentOptions(bool isExclusive) : m_isExclusive(isExclusive) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object || !IsEqualIID(iid, iidOf<ICoreWebView2EnvironmentOptions2>())) { return ComObject::QueryInterface(iid, object); }
        *object = static_cast<ICoreWebView2EnvironmentOptions2*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ComObject::AddRef(); }
    ULONG STDMETHODCALLTYPE Release() override { return ComObject::Release(); }

    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* value) override
    {
        std::wstring arguments = std::wstring(BrowserArguments) + (isWithoutGraphicsCard ? WithoutGraphicsCard : L"");
#ifdef COMMSHUB_TEST_SWITCHES // Only in the copy of this file that a test is built with. The program takes no switches from outside.
        const std::wstring without = qEnvironmentVariable("COMMSHUB_TEST_WITHOUT").toStdWString();
        if (const std::size_t at = arguments.find(without); at != std::wstring::npos) { arguments.erase(at, without.size()); }
        arguments += qEnvironmentVariable("COMMSHUB_TEST_SWITCHES").toStdWString();
#endif
        return copyText(arguments.c_str(), value);
    }
    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* value) override { return copyText(nullptr, value); }
    HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* value) override
    {
        return copyText(OldestRuntime, value);
    }
    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* allow) override
    {
        if (!allow) { return E_POINTER; }
        *allow = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE get_ExclusiveUserDataFolderAccess(BOOL* value) override
    {
        if (!value) { return E_POINTER; }
        *value = m_isExclusive ? TRUE : FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_ExclusiveUserDataFolderAccess(BOOL) override { return E_NOTIMPL; }

private:
    ~EnvironmentOptions() override = default;

    const bool m_isExclusive;
};

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

/** Since the start of Windows, without standby. */
qint64 awakeMs()
{
    ULONGLONG ticks = 0;
    QueryUnbiasedInterruptTime(&ticks);
    return static_cast<qint64>(ticks / 10'000);
}

template <class Function>
Function entryPoint(HMODULE module, const char* name)
{
    // Through void*: a direct cast between unrelated function types is what -Wcast-function-type warns about.
    return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module, name)));
}

/** The main frame at the top of this frame's chain, or 0. */
quint32 mainFrameOf(ComPtr<ICoreWebView2FrameInfo> frame)
{
    // Deeper nesting than this is a page playing games; its memory figure is not worth the walk.
    constexpr int MaxDepth = 64;
    for (int depth = 0; frame && depth < MaxDepth; ++depth)
    {
        const auto details = frame.as<ICoreWebView2FrameInfo2>();
        if (!details) { return 0; }
        ComPtr<ICoreWebView2FrameInfo> parent;
        if (FAILED(details->get_ParentFrameInfo(parent.put())) || !parent)
        {
            return readValue(details.get(), &ICoreWebView2FrameInfo2::get_FrameId, UINT32 { 0 });
        }
        frame = std::move(parent);
    }
    return 0;
}

} // namespace

std::optional<LoaderApi> loadLoader(QString* error)
{
    // The copy beside this code only, which is not always the folder of the .exe: never the current directory, PATH or System32, where
    // someone else could plant one. It is deliberately never unloaded, since Edge's client objects may still run code in it at exit.
    const std::filesystem::path loader = hub::update::ownCopy().folder / "WebView2Loader.dll";
    HMODULE module = LoadLibraryExW(loader.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    LoaderApi api;
    if (module)
    {
        api.createEnvironment =
            entryPoint<decltype(api.createEnvironment)>(module, "CreateCoreWebView2EnvironmentWithOptions");
        api.availableVersion =
            entryPoint<decltype(api.availableVersion)>(module, "GetAvailableCoreWebView2BrowserVersionString");
    }
    if (!api.createEnvironment || !api.availableVersion)
    {
        if (error)
        {
            *error = u"WebView2Loader.dll is missing from the Comms Hub folder, or damaged. Install Comms Hub again."_s;
        }
        return std::nullopt;
    }
    return api;
}

QString describeError(HRESULT result)
{
    if (result == HRESULT_FROM_WIN32(ERROR_DELETE_PENDING))
    {
        return u"This app's old sign-in data is still being deleted. Quit Comms Hub and start it again."_s;
    }
    if (isFolderTaken(result))
    {
        return u"The browser data is in use: another program has it open, or the Edge of the last Comms Hub has not ended yet. "
               "Try again in a minute. If that does not help, restart the PC (error 0x%1)."_s.arg(static_cast<quint32>(result), 8, 16, u'0');
    }
    if (result == HRESULT_FROM_WIN32(ERROR_PRODUCT_UNINSTALLED) || result == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
    {
        return u"The Microsoft Edge WebView2 Runtime was removed or updated while Comms Hub was running. Restart "
               "Comms Hub."_s;
    }
    if (result == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION))
    {
        return u"Another program is using this app's sign-in data, such as a backup or a virus scanner. Comms Hub keeps trying."_s;
    }
    if (result == HRESULT_FROM_WIN32(ERROR_DISK_FULL)) { return u"The disk is full."_s; }
    if (result == E_ACCESSDENIED) { return u"Windows denied access to the folder that holds the browser data."_s; }
    return u"The Microsoft Edge WebView2 Runtime could not start (error 0x%1)."_s.arg(
        static_cast<quint32>(result), 8, 16, u'0');
}

bool isFolderTaken(HRESULT result)
{
    static_assert(ProfileKeeper::LastThere == E_UNEXPECTED);
    // The first is what a browser says that has the folder for itself, the second one that was started with other switches. The third is what we
    // hear while one is in its last moments: it takes no page any more, and still has the file that says that it is there.
    return result == E_UNEXPECTED || result == HRESULT_FROM_WIN32(ERROR_INVALID_STATE) || result == HRESULT_FROM_WIN32(ERROR_BUSY);
}

void drawWithoutGraphicsCard(bool isWithout)
{
    isWithoutGraphicsCard = isWithout;
}

bool drawsWithoutGraphicsCard()
{
    return isWithoutGraphicsCard;
}

Runtime::Runtime(LoaderApi loader, QString userDataFolder, ProfileStore* store, Guest guest, bool beginsNewLogs)
    : m_loader(loader), m_userDataFolder(QDir::toNativeSeparators(std::move(userDataFolder))), m_store(store), m_guest(guest),
      m_beginsNewLogs(beginsNewLogs)
{
    // A real top-level window, not a message-only one: Edge cannot move a controller out of HWND_MESSAGE again.
    m_parking = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr,
                                nullptr, GetModuleHandleW(nullptr), nullptr);
    m_leaveTimeout.setSingleShot(true);
    m_leaveTimeout.setInterval(LeaveMs);
    connect(&m_leaveTimeout, &QTimer::timeout, this, &Runtime::finishLeaving);
    m_askAgain.setSingleShot(true);
    m_askAgain.setInterval(FolderAgainMs);
    connect(&m_askAgain, &QTimer::timeout, this, &Runtime::askForEnvironment);
    m_closing = std::make_unique<Closing>();
    m_profiles = std::make_unique<ProfileKeeper>(ProfileKeeper::World {
        .now = awakeMs,
        .after = [this](int ms, std::function<void()> then) { QTimer::singleShot(ms, this, std::move(then)); },
        .look = [this](const QString& profile) { return look(profile); },
        .cipher = memoryCipher(),
        .marksFile = QDir(m_userDataFolder).filePath(u"profiles-opened.txt"_s),
        .store = m_store,
        .last = [this] { return lastBrowser(); } });
}

void Runtime::keepWith(ProfileStore& store)
{
    m_store = &store;
    for (const auto& [profile, folder] : m_folders.asKeyValueRange()) { store.found(profile, folder); }
    m_profiles->keepWith(store);
}

Runtime::~Runtime()
{
    m_scope.cancel();
    m_profiles.reset(); // Closes every page there is.
    m_closing.reset();
    m_browser.reset();
    m_leaving.reset();
    if (m_parking) { DestroyWindow(m_parking); }
}

void Runtime::requestEnvironment()
{
    // finishLeaving() asks again.
    if (m_browser || m_leaving || (m_starting && !m_startedAt.hasExpired(EnvironmentAnswerMs))) { return; }
    m_starting = true;
    m_startedAt.start();
    askForEnvironment();
}

void Runtime::askForEnvironment()
{
    beforeABrowserStarts();
    const auto completed = makeCallback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        m_scope, [this](HRESULT result, ICoreWebView2Environment* environment) { onEnvironment(result, environment); });
    const auto options = ComPtr<ICoreWebView2EnvironmentOptions>::adopt(new EnvironmentOptions(m_guest == Guest::No));
    const HRESULT started =
        m_loader.createEnvironment(nullptr, wide(m_userDataFolder), options.get(), completed.get());
    // m_starting is false again when the handler already ran inside the call.
    if (FAILED(started) && m_starting) { refused(started); }
}

LastBrowser Runtime::lastBrowser() const
{
    if (isBrowserIn(m_userDataFolder)) { return LastBrowser::There; }
    return forgetLastOpened(m_userDataFolder) ? LastBrowser::Gone : LastBrowser::Listed;
}

void Runtime::beforeABrowserStarts() const
{
    static const QLoggingCategory signIns("hub.signins", QtInfoMsg);
    switch (lastBrowser())
    {
    case LastBrowser::Gone: break;
    case LastBrowser::There: qCDebug(signIns) << "There is a browser already, so what it had open is not forgotten yet"; break;
    case LastBrowser::Listed: qCWarning(signIns) << "A browser that starts now may open by itself what the last one had open"; break;
    }
}

void Runtime::refused(HRESULT result)
{
    if (isFolderTaken(result) && m_startedAt.elapsed() < folderPatienceMs()) { m_askAgain.start(); }
    else { fail(describeError(result), isFolderTaken(result)); }
}

void Runtime::onEnvironment(HRESULT result, ICoreWebView2Environment* environment)
{
    if (FAILED(result) || !environment)
    {
        refused(FAILED(result) ? result : E_FAIL);
        return;
    }

    // Asked for, not assumed from a version number: without named profiles and their options two apps would share
    // cookies and sign-ins, so there is nothing to degrade to.
    auto profiles = queryAs<ICoreWebView2Environment10>(environment);
    ComPtr<ICoreWebView2ControllerOptions> options;
    if (!profiles || FAILED(profiles->CreateCoreWebView2ControllerOptions(options.put())) ||
        !options.as<ICoreWebView2ControllerOptions2>())
    {
        fail(u"This Microsoft Edge WebView2 Runtime (%1) is too old to keep your apps' sign-ins apart. Update it from "
             "https://developer.microsoft.com/microsoft-edge/webview2/ and start Comms Hub again."_s.arg(
                 readText(environment, &ICoreWebView2Environment::get_BrowserVersionString, 64)));
        return;
    }

    m_starting = false;
    m_version = readText(environment, &ICoreWebView2Environment::get_BrowserVersionString, 64);
    m_browser = std::make_shared<Browser>();
    m_browser->environment = std::move(profiles);
    // Queued, because both handlers may let go of the environment that is reporting.
    const auto queued = [this, alive = m_scope.token(), reporting = std::weak_ptr<Browser>(m_browser)](void (Runtime::*handler)(Browser&))
    {
        if (!*alive) { return; } // Whoever still holds a window that a page wants to open holds the browser as well.
        QMetaObject::invokeMethod(this, [this, reporting, handler]
        {
            // Not held during the call: the handlers look at who else holds it.
            Browser* const browser = reporting.lock().get();
            if (browser) { (this->*handler)(*browser); }
        }, Qt::QueuedConnection);
    };
    m_browser->events.add(m_browser->environment, &ICoreWebView2Environment::add_NewBrowserVersionAvailable,
        [queued](ICoreWebView2Environment*, IUnknown*) { queued(&Runtime::onNewVersion); });
    m_browser->events.add(m_browser->environment, &ICoreWebView2Environment5::add_BrowserProcessExited,
        [queued, reporting = std::weak_ptr<Browser>(m_browser)](ICoreWebView2Environment*, ICoreWebView2BrowserProcessExitedEventArgs* args)
        {
            if (const auto browser = reporting.lock())
            {
                args->get_BrowserProcessId(&browser->ended);
                browser->hasBroken = readValue(args, &ICoreWebView2BrowserProcessExitedEventArgs::get_BrowserProcessExitKind,
                                               COREWEBVIEW2_BROWSER_PROCESS_EXIT_KIND_NORMAL) == COREWEBVIEW2_BROWSER_PROCESS_EXIT_KIND_FAILED;
            }
            queued(&Runtime::onProcessEnded);
        });
    emit environmentReady();
}

void Runtime::fail(const QString& message, bool folderIsTaken)
{
    m_starting = false;
    emit environmentFailed(message, folderIsTaken);
}

void Runtime::onNewVersion(Browser& browser)
{
    browser.outdated = true;
    if (&browser != m_browser.get()) { return; }
    // Everything sleeps: the next page simply starts in the new version.
    if (!browser.life.isRunning()) { discardUnusedEnvironment(); }
    if (isOutdated()) { emit outdated(); }
}

/** Both the pages and the environment report it, in any order. Without a page it is the environment alone, and nobody if the only page was just being
 *  made: that gives the environment up. */
void Runtime::tellThatItBroke(Browser& browser, UINT32 process) const
{
    if (std::exchange(browser.told, process) == process) { return; }
    static const QLoggingCategory signIns("hub.signins", QtInfoMsg);
    const std::optional<ProfileKeeper::Closed> last = m_profiles->lastClosed();
    qCWarning(signIns).noquote() << BrowserBroke << u"(process %1),"_s.arg(process)
        << (last ? u"%1 ms after a page of %2 was closed"_s.arg(QString::number(last->agoMs), last->profile) : u"before any page was closed"_s);
}

void Runtime::onProcessEnded(Browser& browser)
{
    if (browser.hasBroken) { tellThatItBroke(browser, browser.ended); }
    // Pages that nobody uses any more are still open in there, and nobody else would hear that they have gone with it.
    if (browser.life.ended(browser.ended)) { m_profiles->lost(&browser); }
    if (browser.life.isRunning()) { return; }
    if (&browser == m_leaving.get()) { finishLeaving(); }
    else if (&browser == m_browser.get() && browser.outdated) { discardUnusedEnvironment(); }
}

void Runtime::leaveBrowser()
{
    if (!m_browser) { return; }
    m_leaving = m_browser;
    m_profiles->letCrashedGo(); // They would keep its process.
    forgetEnvironment();
    if (m_leaving->life.isRunning()) { m_leaveTimeout.start(); }
    else { finishLeaving(); }
}

void Runtime::finishLeaving()
{
    m_leaveTimeout.stop();
    m_leaving.reset();
    requestEnvironment();
}

void Runtime::discardEnvironment(const std::shared_ptr<Browser>& broken)
{
    if (broken) { tellThatItBroke(*broken, broken->life.process()); }
    m_profiles->lost(broken.get());
    if (m_browser == broken) { forgetEnvironment(); }
}

void Runtime::discardUnusedEnvironment()
{
    if (m_browser.use_count() == 1) { forgetEnvironment(); }
}

void Runtime::forgetEnvironment()
{
    m_browser.reset();
    m_renderers.clear();
    m_shared.clear();
    m_processesPending = false;
    m_processesAsked.invalidate();
}

quint64 Runtime::open(const std::shared_ptr<Browser>& browser, const QString& profile, ProfileKeeper::Purpose purpose, Opened opened)
{
    // Held by whoever asks, and not in here: discardUnusedEnvironment() counts.
    const auto create = [this, in = std::weak_ptr<Browser>(browser), profile](const ProfileKeeper::Created& created)
    {
        const auto completed = makeCallback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            m_scope, [this, in, profile, created](HRESULT result, ICoreWebView2Controller* controller)
            {
                std::shared_ptr<Browser> home = in.lock();
                if (SUCCEEDED(result) && controller && home)
                {
                    const auto page = std::make_shared<ControllerPage>(home, controller, m_closing.get());
                    home->life.made(page->process());
                    if (const QString folder = page->folder(); !folder.isEmpty())
                    {
                        m_folders.insert(profile, folder);
                        if (m_store) { m_store->found(profile, folder); }
                    }
                    home.reset();
                    created(S_OK, page);
                    return;
                }
                if (home)
                {
                    home->life.failed();
                    // Whoever waits for this page may now give the browser up, which is the one that is calling.
                    m_closing->add(std::make_shared<ComPtr<ICoreWebView2Environment10>>(home->environment));
                }
                if (controller) { ControllerPage(home, controller, m_closing.get()).close(); }
                home.reset();
                created(FAILED(result) ? result : E_FAIL, nullptr);
            },
            // The program ends while Edge was still opening the page: close it soon, or it would run with no owner.
            [](HRESULT, ICoreWebView2Controller* controller)
            {
                if (controller) { QTimer::singleShot(0, qApp, [late = ComPtr<ICoreWebView2Controller>(controller)] { late->Close(); }); }
            });
        const auto ask = [&](const std::shared_ptr<Browser>& home) { return home ? createController(*home, profile, completed.get()) : E_ABORT; };
        const HRESULT started = ask(in.lock());
        if (FAILED(started)) { created(started, nullptr); }
    };
    return m_profiles->open({ .profile = profile, .browser = browser.get(), .purpose = purpose, .create = create,
                              .opened = [opened = std::move(opened)](long result, KeptPage* page)
                              { opened(result, page ? static_cast<ControllerPage*>(page)->controller() : nullptr); } });
}

HRESULT Runtime::createController(Browser& browser, const QString& profile, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* completed)
{
    if (!m_parking) { return E_HANDLE; }

    ComPtr<ICoreWebView2ControllerOptions> options;
    if (const HRESULT made = browser.environment->CreateCoreWebView2ControllerOptions(options.put()); FAILED(made))
    {
        return made;
    }
    if (const HRESULT named = options->put_ProfileName(wide(profile)); FAILED(named)) { return named; }
    if (const HRESULT kept = options->put_IsInPrivateModeEnabled(FALSE); FAILED(kept)) { return kept; }
    if (readText(options.get(), &ICoreWebView2ControllerOptions::get_ProfileName).compare(profile, Qt::CaseInsensitive) != 0)
    {
        return E_FAIL;
    }

    // Dates and numbers in the pages follow the Windows region, as in a normal browser.
    const auto locale = options.as<ICoreWebView2ControllerOptions2>();
    if (!locale) { return E_NOINTERFACE; }
    locale->put_ScriptLocale(wide(QLocale::system().bcp47Name()));

    if (!browser.life.isRunning()) { beforeABrowserStarts(); } // It may have been ended by force after its last page.
    browser.life.asked();
    const HRESULT asked = browser.environment->CreateCoreWebView2ControllerWithOptions(m_parking, options.get(), completed);
    if (FAILED(asked)) { browser.life.failed(); }
    return asked;
}

void Runtime::closeSoon(quint64 opened, ProfileKeeper::End end)
{
    if (opened == 0 || m_profiles->cancel(opened)) { return; }
    m_retired.emplace_back(opened, end);
    if (m_retired.size() == 1) { QMetaObject::invokeMethod(this, &Runtime::closeRetired, Qt::QueuedConnection); }
}

void Runtime::closeRetired()
{
    for (const auto& [opened, end] : std::exchange(m_retired, {})) { m_profiles->close(opened, end); }
}

/** If nobody has them, Edge gets them next. So that is the moment for what has to be done before. */
CookieFile Runtime::look(const QString& profile) const
{
    QStringList folders;
    if (const auto known = m_folders.constFind(profile); known != m_folders.cend()) { folders.append(*known); }
    else
    {
        // The program before this one may still be ending. Edge puts words of its own before the name, so any folder that ends
        // like this may be the one, and it is better to wait for one too many.
        const QDir all(m_userDataFolder + u"\\EBWebView"_s);
        for (const QString& name : all.entryList({ u'*' + profile }, QDir::Dirs | QDir::NoDotAndDotDot)) { folders.append(QDir::toNativeSeparators(all.filePath(name))); }
    }
    CookieFile found = CookieFile::Missing;
    for (const QString& folder : std::as_const(folders))
    {
        const CookieFile one = lookAtSignIns(folder);
        if (one == CookieFile::Held) { return one; }
        if (one != CookieFile::Missing) { found = one; }
    }
    if (m_beginsNewLogs) { for (const QString& folder : std::as_const(folders)) { beginNewLogs(folder, profile); } }
    return found;
}

QList<qint64> Runtime::rendererProcesses(quint32 mainFrameId)
{
    refreshProcesses();
    return mainFrameId ? m_renderers.value(mainFrameId) : QList<qint64> {};
}

QList<qint64> Runtime::sharedProcesses()
{
    refreshProcesses();
    return m_shared;
}

void Runtime::refreshProcesses()
{
    if (!m_browser) { return; }
    if (m_processesAsked.isValid() &&
        !m_processesAsked.hasExpired(m_processesPending ? ProcessAnswerMs : ProcessSnapshotMs))
    {
        return;
    }
    m_processesAsked.start();

    if (const auto extended = m_browser->environment.as<ICoreWebView2Environment13>())
    {
        const auto completed = makeCallback<ICoreWebView2GetProcessExtendedInfosCompletedHandler>(
            m_scope, [this](HRESULT result, ICoreWebView2ProcessExtendedInfoCollection* processes)
            { onProcesses(result, processes); });
        m_processesPending = true;
        if (FAILED(extended->GetProcessExtendedInfos(completed.get()))) { m_processesPending = false; }
        return;
    }

    // Without the frame lists only the shared part is known.
    const auto environment = m_browser->environment.as<ICoreWebView2Environment8>();
    ComPtr<ICoreWebView2ProcessInfoCollection> processes;
    if (!environment || FAILED(environment->GetProcessInfos(processes.put())) || !processes) { return; }
    m_shared.clear();
    const UINT32 count = readValue(processes.get(), &ICoreWebView2ProcessInfoCollection::get_Count, UINT32 { 0 });
    for (UINT32 index = 0; index < count; ++index)
    {
        ComPtr<ICoreWebView2ProcessInfo> process;
        if (FAILED(processes->GetValueAtIndex(index, process.put())) || !process) { continue; }
        const auto kind = readValue(process.get(), &ICoreWebView2ProcessInfo::get_Kind, COREWEBVIEW2_PROCESS_KIND_RENDERER);
        const INT32 id = readValue(process.get(), &ICoreWebView2ProcessInfo::get_ProcessId, INT32 { 0 });
        if (id > 0 && kind != COREWEBVIEW2_PROCESS_KIND_RENDERER) { m_shared.append(id); }
    }
}

void Runtime::onProcesses(HRESULT result, ICoreWebView2ProcessExtendedInfoCollection* processes)
{
    m_processesPending = false;
    if (FAILED(result) || !processes) { return; }

    QHash<quint32, QList<qint64>> renderers;
    QList<qint64> shared;
    const UINT32 count = readValue(processes, &ICoreWebView2ProcessExtendedInfoCollection::get_Count, UINT32 { 0 });
    for (UINT32 index = 0; index < count; ++index)
    {
        ComPtr<ICoreWebView2ProcessExtendedInfo> entry;
        ComPtr<ICoreWebView2ProcessInfo> process;
        if (FAILED(processes->GetValueAtIndex(index, entry.put())) || !entry ||
            FAILED(entry->get_ProcessInfo(process.put())) || !process)
        {
            continue;
        }
        const INT32 id = readValue(process.get(), &ICoreWebView2ProcessInfo::get_ProcessId, INT32 { 0 });
        if (id <= 0) { continue; }

        QSet<quint32> pages;
        ComPtr<ICoreWebView2FrameInfoCollection> frames;
        ComPtr<ICoreWebView2FrameInfoCollectionIterator> iterator;
        if (SUCCEEDED(entry->get_AssociatedFrameInfos(frames.put())) && frames &&
            SUCCEEDED(frames->GetIterator(iterator.put())) && iterator)
        {
            while (readFlag(iterator.get(), &ICoreWebView2FrameInfoCollectionIterator::get_HasCurrent))
            {
                ComPtr<ICoreWebView2FrameInfo> frame;
                if (SUCCEEDED(iterator->GetCurrent(frame.put())))
                {
                    if (const quint32 page = mainFrameOf(std::move(frame))) { pages.insert(page); }
                }
                BOOL more = FALSE;
                if (FAILED(iterator->MoveNext(&more)) || !more) { break; }
            }
        }

        // A renderer without a page is a spare or a service worker: it belongs to the shared part, so that the total
        // stays honest.
        if (pages.isEmpty()) { shared.append(id); }
        for (const quint32 page : std::as_const(pages)) { renderers[page].append(id); }
    }
    m_renderers = std::move(renderers);
    m_shared = std::move(shared);
}

} // namespace hub::webview2
