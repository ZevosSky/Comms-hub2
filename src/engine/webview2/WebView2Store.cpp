/**
 * @file WebView2Store.cpp
 * @brief See WebView2Store.h.
 */
#include "engine/webview2/WebView2Store.h"

#include "engine/webview2/WebView2Runtime.h"

#include <QDateTime>

#include <dpapi.h>

#include <cwchar>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub::webview2
{

template <>
inline const IID& iidOf<ICoreWebView2GetCookiesCompletedHandler>()
{
    return IID_ICoreWebView2GetCookiesCompletedHandler;
}

namespace
{

/** Chromium keeps no cookie for longer than 400 days. This one is renewed whenever the profile is opened. */
constexpr qint64 MarkSeconds = 390LL * 24 * 60 * 60;

constexpr int LookAgainMs = 20;

static_assert(sizeof(wchar_t) == sizeof(char16_t));

bool isMark(ICoreWebView2Cookie* cookie)
{
    return readText(cookie, &ICoreWebView2Cookie::get_Domain).endsWith(QLatin1StringView(MarkHost));
}

/** To open a file for nobody else is refused as long as anybody has it open. */
CookieFile lookAt(QString path)
{
    if (path.size() > 2 && path.at(1) == u':') { path.prepend(u"\\\\?\\"_s); } // Longer than 260 characters, too.
    const HANDLE file = CreateFileW(wide(path), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE)
    {
        CloseHandle(file);
        return CookieFile::Free;
    }
    switch (GetLastError())
    {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return CookieFile::Missing;
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return CookieFile::Held;
    default: return CookieFile::Unknown; // Such as no rights to it. Waiting changes nothing about that.
    }
}

} // namespace

OpenPage::~OpenPage()
{
    refusals.clear();
    cookies.reset();
    page.reset();
    if (controller) { controller->Close(); }
}

Closing::Closing(QObject* parent) : QObject(parent)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this]
    {
        // Somebody runs an event loop inside a callback.
        if (InsideEdge::isTrue()) { m_timer.start(LookAgainMs); }
        else { std::exchange(m_waiting, {}).clear(); }
    });
}

void Closing::add(std::shared_ptr<void> object)
{
    if (!InsideEdge::isTrue()) { return; } // It goes here.
    m_waiting.push_back(std::move(object));
    m_timer.start(0);
}

ControllerPage::ControllerPage(std::shared_ptr<Browser> browser, ICoreWebView2Controller* controller, Closing* closing)
    : m_open(std::make_unique<OpenPage>()), m_closing(closing)
{
    m_open->browser = std::move(browser);
    m_open->controller = ComPtr<ICoreWebView2Controller>(controller);
    controller->put_IsVisible(FALSE);
    ComPtr<ICoreWebView2> page;
    controller->get_CoreWebView2(page.put());
    m_open->page = page.as<ICoreWebView2_14>();
    if (m_open->page) { m_open->page->get_CookieManager(m_open->cookies.put()); }
}

quint32 ControllerPage::process() const
{
    return m_open ? readValue(m_open->page.get(), &ICoreWebView2::get_BrowserProcessId, UINT32 { 0 }) : 0;
}

QString ControllerPage::folder() const
{
    ComPtr<ICoreWebView2Profile> profile;
    if (!m_open || !m_open->page || FAILED(m_open->page->get_Profile(profile.put()))) { return {}; }
    return readText(profile.get(), &ICoreWebView2Profile::get_ProfilePath);
}

/**
 * In the list of all cookies, which is what was read when the file was opened. Asked for one address, Edge looks into the file
 * once more for that alone, and finds our cookie while every other one is missing.
 */
void ControllerPage::findMark(std::function<void(std::optional<bool> found)> answer)
{
    const auto completed = makeCallback<ICoreWebView2GetCookiesCompletedHandler>(m_scope, [answer](HRESULT result, ICoreWebView2CookieList* cookies)
    {
        UINT32 count = 0;
        if (FAILED(result) || !cookies || FAILED(cookies->get_Count(&count)))
        {
            answer(std::nullopt);
            return;
        }
        bool isFound = false;
        for (UINT32 index = 0; index < count && !isFound; ++index)
        {
            ComPtr<ICoreWebView2Cookie> cookie;
            isFound = SUCCEEDED(cookies->GetValueAtIndex(index, cookie.put())) && cookie && isMark(cookie.get());
        }
        answer(isFound);
    });
    if (!m_open || !m_open->cookies || FAILED(m_open->cookies->GetCookies(L"", completed.get()))) { answer(std::nullopt); }
}

void ControllerPage::setMark()
{
    ComPtr<ICoreWebView2Cookie> cookie;
    const auto cookies = m_open ? m_open->cookies : ComPtr<ICoreWebView2CookieManager>();
    if (!cookies || FAILED(cookies->CreateCookie(L"opened", L"1", wide(QString::fromLatin1(MarkHost)), L"/", cookie.put())) || !cookie) { return; }
    cookie->put_IsSecure(TRUE);
    cookie->put_IsHttpOnly(TRUE);
    cookie->put_Expires(static_cast<double>(QDateTime::currentSecsSinceEpoch() + MarkSeconds));
    cookies->AddOrUpdateCookie(cookie.get());
}

void ControllerPage::devTools(const char16_t* method, const SecretText& parameters, Answer answer)
{
    const auto completed = makeCallback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(m_scope, [answer](HRESULT result, LPCWSTR json)
    {
        const std::size_t length = json ? std::wcslen(json) : 0;
        answer(SUCCEEDED(result), { length > 0 ? reinterpret_cast<const char16_t*>(json) : u"", length });
    });
    const auto page = m_open ? m_open->page : ComPtr<ICoreWebView2_14>();
    if (!page || FAILED(page->CallDevToolsProtocolMethod(reinterpret_cast<LPCWSTR>(method), reinterpret_cast<LPCWSTR>(parameters.c_str()),
                                                         completed.get())))
    {
        answer(false, {});
    }
}

/** Unanswered, Edge would open its own window for each of these, or its own box. */
void ControllerPage::refuseAll()
{
    if (!m_open || !m_open->page) { return; }
    const ComPtr<ICoreWebView2_14>& page = m_open->page;
    Subscriptions& refusals = m_open->refusals;
    refusals.add(page, &ICoreWebView2::add_NewWindowRequested,
        [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) { args->put_Handled(TRUE); });
    refusals.add(page, &ICoreWebView2::add_PermissionRequested,
        [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args)
        {
            args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
            if (const auto saved = queryAs<ICoreWebView2PermissionRequestedEventArgs3>(args)) { saved->put_SavesInProfile(FALSE); }
        });
    // Edge's own boxes are off since before the page loaded anything. Without a word from us each of them is a no.
    refusals.add(page, &ICoreWebView2::add_ScriptDialogOpening,
        [](ICoreWebView2*, ICoreWebView2ScriptDialogOpeningEventArgs*) {});
    refusals.add(page, &ICoreWebView2_4::add_DownloadStarting,
        [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args)
        {
            args->put_Handled(TRUE);
            args->put_Cancel(TRUE);
        });
    refusals.add(page, &ICoreWebView2_10::add_BasicAuthenticationRequested,
        [](ICoreWebView2*, ICoreWebView2BasicAuthenticationRequestedEventArgs* args) { args->put_Cancel(TRUE); });
    refusals.add(page, &ICoreWebView2_5::add_ClientCertificateRequested,
        [](ICoreWebView2*, ICoreWebView2ClientCertificateRequestedEventArgs* args) { args->put_Handled(TRUE); });
    refusals.add(page.as<ICoreWebView2_18>(), &ICoreWebView2_18::add_LaunchingExternalUriScheme,
        [](ICoreWebView2*, ICoreWebView2LaunchingExternalUriSchemeEventArgs* args) { args->put_Cancel(TRUE); });
    refusals.add(page.as<ICoreWebView2_24>(), &ICoreWebView2_24::add_NotificationReceived,
        [](ICoreWebView2*, ICoreWebView2NotificationReceivedEventArgs* args) { args->put_Handled(TRUE); });
    refusals.add(page.as<ICoreWebView2_27>(), &ICoreWebView2_27::add_ScreenCaptureStarting,
        [](ICoreWebView2*, ICoreWebView2ScreenCaptureStartingEventArgs* args)
        {
            args->put_Handled(TRUE);
            args->put_Cancel(TRUE);
        });
    page->put_IsMuted(TRUE);
}

void ControllerPage::close()
{
    m_scope.cancel();
    if (m_open && m_closing) { m_closing->add(std::move(m_open)); }
    m_open.reset();
}

CookieFile lookAtSignIns(const QString& profileFolder)
{
    // Measured, not documented. If Edge moves them, nothing is found and nobody waits, and the mark still tells for the cookies.
    // Of the storage nothing tells: a page that finds this second file taken for a while gets a new and empty one.
    const CookieFile cookies = lookAt(profileFolder + u"\\Network\\Cookies"_s);
    if (cookies == CookieFile::Held) { return cookies; }
    const bool isHeld = lookAt(profileFolder + u"\\Local Storage\\leveldb\\LOCK"_s) == CookieFile::Held;
    return isHeld ? CookieFile::Held : cookies;
}

bool isBrowserIn(const QString& userDataFolder)
{
    // Chromium has this one open for as long as it runs. After a power cut it is still there, and nobody has it.
    return lookAt(userDataFolder + u"\\EBWebView\\lockfile"_s) == CookieFile::Held;
}

SessionVault::Cipher memoryCipher()
{
    static_assert(SessionVault::BlockBytes % CRYPTPROTECTMEMORY_BLOCK_SIZE == 0);
    return { [](void* memory, std::size_t bytes)
             { return CryptProtectMemory(memory, static_cast<DWORD>(bytes), CRYPTPROTECTMEMORY_SAME_PROCESS) != FALSE; },
             [](void* memory, std::size_t bytes)
             { return CryptUnprotectMemory(memory, static_cast<DWORD>(bytes), CRYPTPROTECTMEMORY_SAME_PROCESS) != FALSE; } };
}

} // namespace hub::webview2
