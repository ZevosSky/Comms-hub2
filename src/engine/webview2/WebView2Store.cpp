/**
 * @file WebView2Store.cpp
 * @brief See WebView2Store.h.
 */
#include "engine/webview2/WebView2Store.h"

#include "engine/webview2/WebView2Runtime.h"

#include <QDateTime>

#include <dpapi.h>

#include <cwchar>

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

/** The cookie by which ProfileKeeper recognises a store. "invalid" is reserved: no such host can exist, so none ever gets it. */
constexpr auto MarkHost = L"opened.comms-hub.invalid";
constexpr auto MarkAddress = L"https://opened.comms-hub.invalid/";
/** Chromium keeps no cookie for longer than 400 days. This one is renewed whenever the profile is opened. */
constexpr qint64 MarkSeconds = 390LL * 24 * 60 * 60;

static_assert(sizeof(wchar_t) == sizeof(char16_t));

} // namespace

ControllerPage::ControllerPage(std::shared_ptr<Browser> browser, ICoreWebView2Controller* controller)
    : m_browser(std::move(browser)), m_controller(controller)
{
    m_controller->put_IsVisible(FALSE);
    ComPtr<ICoreWebView2> page;
    m_controller->get_CoreWebView2(page.put());
    m_page = page.as<ICoreWebView2_14>();
    if (!m_page) { return; }
    m_page->get_CookieManager(m_cookies.put());
}

quint32 ControllerPage::process() const
{
    return readValue(m_page.get(), &ICoreWebView2::get_BrowserProcessId, UINT32 { 0 });
}

void ControllerPage::findMark(std::function<void(std::optional<bool> found)> answer)
{
    const auto completed = makeCallback<ICoreWebView2GetCookiesCompletedHandler>(m_scope, [answer](HRESULT result, ICoreWebView2CookieList* cookies)
    {
        UINT32 count = 0;
        if (FAILED(result) || !cookies || FAILED(cookies->get_Count(&count))) { answer(std::nullopt); }
        else { answer(count > 0); }
    });
    if (!m_cookies || FAILED(m_cookies->GetCookies(MarkAddress, completed.get()))) { answer(std::nullopt); }
}

void ControllerPage::setMark()
{
    ComPtr<ICoreWebView2Cookie> cookie;
    if (!m_cookies || FAILED(m_cookies->CreateCookie(L"opened", L"1", MarkHost, L"/", cookie.put())) || !cookie) { return; }
    cookie->put_IsSecure(TRUE);
    cookie->put_IsHttpOnly(TRUE);
    cookie->put_Expires(static_cast<double>(QDateTime::currentSecsSinceEpoch() + MarkSeconds));
    m_cookies->AddOrUpdateCookie(cookie.get());
}

void ControllerPage::devTools(const char16_t* method, const SecretText& parameters, Answer answer)
{
    const auto completed = makeCallback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(m_scope, [answer](HRESULT result, LPCWSTR json)
    {
        const std::size_t length = json ? std::wcslen(json) : 0;
        answer(SUCCEEDED(result), { length > 0 ? reinterpret_cast<const char16_t*>(json) : u"", length });
    });
    if (!m_page || FAILED(m_page->CallDevToolsProtocolMethod(reinterpret_cast<LPCWSTR>(method), reinterpret_cast<LPCWSTR>(parameters.c_str()),
                                                             completed.get())))
    {
        answer(false, {});
    }
}

/** Unanswered, Edge would open its own window for each of these, or its own box. */
void ControllerPage::refuseAll()
{
    if (!m_page) { return; }
    m_events.add<&ICoreWebView2::add_NewWindowRequested, &ICoreWebView2::remove_NewWindowRequested>(
        m_page, m_scope, [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) { args->put_Handled(TRUE); });
    m_events.add<&ICoreWebView2::add_PermissionRequested, &ICoreWebView2::remove_PermissionRequested>(
        m_page, m_scope, [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args)
        {
            args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
            if (const auto saved = queryAs<ICoreWebView2PermissionRequestedEventArgs3>(args)) { saved->put_SavesInProfile(FALSE); }
        });
    // Edge's own boxes are off since before the page loaded anything. Without a word from us each of them is a no.
    m_events.add<&ICoreWebView2::add_ScriptDialogOpening, &ICoreWebView2::remove_ScriptDialogOpening>(
        m_page, m_scope, [](ICoreWebView2*, ICoreWebView2ScriptDialogOpeningEventArgs*) {});
    m_events.add<&ICoreWebView2_4::add_DownloadStarting, &ICoreWebView2_4::remove_DownloadStarting>(
        m_page, m_scope, [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args)
        {
            args->put_Handled(TRUE);
            args->put_Cancel(TRUE);
        });
    m_events.add<&ICoreWebView2_10::add_BasicAuthenticationRequested, &ICoreWebView2_10::remove_BasicAuthenticationRequested>(
        m_page, m_scope, [](ICoreWebView2*, ICoreWebView2BasicAuthenticationRequestedEventArgs* args) { args->put_Cancel(TRUE); });
    m_events.add<&ICoreWebView2_5::add_ClientCertificateRequested, &ICoreWebView2_5::remove_ClientCertificateRequested>(
        m_page, m_scope, [](ICoreWebView2*, ICoreWebView2ClientCertificateRequestedEventArgs* args) { args->put_Handled(TRUE); });
    m_events.add<&ICoreWebView2_18::add_LaunchingExternalUriScheme, &ICoreWebView2_18::remove_LaunchingExternalUriScheme>(
        m_page.as<ICoreWebView2_18>(), m_scope,
        [](ICoreWebView2*, ICoreWebView2LaunchingExternalUriSchemeEventArgs* args) { args->put_Cancel(TRUE); });
    m_events.add<&ICoreWebView2_24::add_NotificationReceived, &ICoreWebView2_24::remove_NotificationReceived>(
        m_page.as<ICoreWebView2_24>(), m_scope, [](ICoreWebView2*, ICoreWebView2NotificationReceivedEventArgs* args) { args->put_Handled(TRUE); });
    m_events.add<&ICoreWebView2_27::add_ScreenCaptureStarting, &ICoreWebView2_27::remove_ScreenCaptureStarting>(
        m_page.as<ICoreWebView2_27>(), m_scope, [](ICoreWebView2*, ICoreWebView2ScreenCaptureStartingEventArgs* args)
        {
            args->put_Handled(TRUE);
            args->put_Cancel(TRUE);
        });
    m_page->put_IsMuted(TRUE);
}

void ControllerPage::close()
{
    m_scope.cancel();
    const ComPtr<ICoreWebView2Controller> controller = std::exchange(m_controller, {});
    if (!controller) { return; }
    m_events.clear();
    m_cookies.reset();
    m_page.reset();
    controller->Close();
    m_browser.reset();
}

CookieFile lookAtCookies(const QString& userDataFolder, const QString& profile)
{
    // Measured, not documented. If Edge moves it, nothing is found and nobody waits, and the mark still tells.
    QString path = userDataFolder + u"\\EBWebView\\"_s + profile + u"\\Network\\Cookies"_s;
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

SessionVault::Cipher memoryCipher()
{
    static_assert(SessionVault::BlockBytes % CRYPTPROTECTMEMORY_BLOCK_SIZE == 0);
    return { [](void* memory, std::size_t bytes)
             { return CryptProtectMemory(memory, static_cast<DWORD>(bytes), CRYPTPROTECTMEMORY_SAME_PROCESS) != FALSE; },
             [](void* memory, std::size_t bytes)
             { return CryptUnprotectMemory(memory, static_cast<DWORD>(bytes), CRYPTPROTECTMEMORY_SAME_PROCESS) != FALSE; } };
}

} // namespace hub::webview2
