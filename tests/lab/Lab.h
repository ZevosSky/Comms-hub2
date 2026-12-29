/**
 * @file Lab.h
 * @brief What disk_lab, access_lab and hardening_lab share: who asks, for how long, the log, Edge, and a small server with its pages.
 *
 * ONLY ITS OWN. No argument names a folder, an address or a process, so none of these programs can be pointed at anything else. They have
 * one folder, %LOCALAPPDATA%\webview2-lab-security, and delete it at the end. Their pages come from a server in the program itself, on
 * 127.0.0.1. All they look for are markers that they have just made up. What they start is in one job of Windows, and the program does the
 * part of "another program of this user" only inside of it.
 *
 * HOW THEY RUN. <lab>.exe [letters]. Each letter is asked by a process of its own. That one is an ordinary user even if an administrator
 * has started the lab, as on a build machine, where Windows would open every door to it. If Edge or the program does not start like that,
 * the letter is asked once more as whoever has started it, and the log says so. When its time is up it is ended, with every process of Edge.
 *
 * THE LOG
 *  CASE     what was seen.
 *  DECIDES  what a decision about the app waits for: "yes" is what we hope for, "NO" is not.
 *  CONTROL  has to be like that: "as it must be". After a "WRONG" the answers of that letter prove nothing.
 * Exit code 0: every letter was asked, whatever came out. 1: one could not be asked, or not to its end.
 */
#pragma once

#include "Files.h"

#include "engine/webview2/ComSupport.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <winsafer.h>

#include <cstdio>
#include <cstring>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace lab
{

using namespace hub::webview2;

// ------------------------------------------------------------------------------------------------------------------ the log

inline char asked = '?'; ///< The letter this process asks.
inline int wrong = 0;

inline std::string narrow(std::wstring_view text)
{
    const int length = static_cast<int>(text.size());
    std::string out(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(), length, nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), length, out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}
inline std::wstring widen(std::string_view text) { return { text.begin(), text.end() }; } // Only ever plain letters.

inline void say(const std::string& line)
{
    std::fputs((line + "\n").c_str(), stdout);
    std::fflush(stdout);
}
inline void answer(const std::string& words, const std::string& seen) { say(std::format("CASE {} {} : {}", asked, words, seen)); }
inline void decides(const std::string& words, bool isGood, const std::string& seen)
{
    say(std::format("DECIDES {} {} : {} ({})", asked, words, isGood ? "yes" : "NO", seen));
}
inline void control(const std::string& words, bool isRight, const std::string& seen = {})
{
    if (!isRight) { ++wrong; }
    say(std::format("CONTROL {} {} : {}{}", asked, words, isRight ? "as it must be" : "WRONG", seen.empty() ? "" : " (" + seen + ")"));
}
inline std::string yes(bool is) { return is ? "yes" : "no"; }
inline std::string hex(HRESULT code) { return std::format("0x{:08X}", static_cast<unsigned>(code)); }

/** Null if this Windows has none of that name. */
template <class Function>
Function function(HMODULE library, const char* name)
{
    return reinterpret_cast<Function>(reinterpret_cast<void*>(library ? GetProcAddress(library, name) : nullptr));
}

// ------------------------------------------------------------------------------------------------------------------ waiting

/** In milliseconds. */
inline double now()
{
    static const double perMs = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return static_cast<double>(f.QuadPart) / 1000; }();
    LARGE_INTEGER ticks;
    QueryPerformanceCounter(&ticks);
    return static_cast<double>(ticks.QuadPart) / perMs;
}

/** Runs the message loop, in which Edge answers. False: the time is up. */
template <class Done>
bool waitFor(Done done, double ms)
{
    for (const double end = now() + ms;;)
    {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (done()) { return true; }
        if (now() >= end) { return false; }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
}
inline void pause(double ms) { waitFor([] { return false; }, ms); }

// ------------------------------------------------------------------------------------------------------------------ who asks

inline std::vector<BYTE> tokenInfo(TOKEN_INFORMATION_CLASS what)
{
    HANDLE token = nullptr;
    DWORD size = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) { return {}; }
    GetTokenInformation(token, what, nullptr, 0, &size);
    std::vector<BYTE> bytes(size);
    GetTokenInformation(token, what, bytes.data(), size, &size);
    CloseHandle(token);
    return bytes;
}

/** This user, as text for a list of rights. */
inline std::wstring userSid()
{
    const std::vector<BYTE> bytes = tokenInfo(TokenUser);
    LPWSTR text = nullptr;
    if (bytes.empty() || !ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(bytes.data())->User.Sid, &text)) { return {}; }
    const std::wstring sid = text;
    LocalFree(text);
    return sid;
}

inline bool isOrdinaryUser()
{
    std::uint8_t administrators[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof administrators;
    BOOL isOne = TRUE;
    const std::vector<BYTE> level = tokenInfo(TokenIntegrityLevel);
    if (level.empty() || !CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, administrators, &size)) { return false; }
    const PSID label = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(level.data())->Label.Sid;
    return CheckTokenMembership(nullptr, administrators, &isOne) && !isOne
        && *GetSidSubAuthority(label, *GetSidSubAuthorityCount(label) - 1u) == SECURITY_MANDATORY_MEDIUM_RID;
}

/** For the letters whose answer an administrator would spoil. */
inline void onlyAsOrdinaryUser() { control("asked by an ordinary user, not by an administrator", isOrdinaryUser()); }

/** A list of rights from its text form. */
class Rights
{
public:
    explicit Rights(const std::wstring& text)
    {
        ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(), SDDL_REVISION_1, &m_all, nullptr);
    }
    ~Rights() { LocalFree(m_all); }
    Rights(const Rights&) = delete;
    Rights& operator=(const Rights&) = delete;

    PSECURITY_DESCRIPTOR all() const { return m_all; }
    PACL list() const
    {
        BOOL has = FALSE;
        BOOL isUsual = FALSE;
        PACL found = nullptr;
        return m_all && GetSecurityDescriptorDacl(m_all, &has, &found, &isUsual) && has ? found : nullptr;
    }

private:
    PSECURITY_DESCRIPTOR m_all = nullptr;
};

/** The same person as an ordinary user: no administrator, no special privileges, medium integrity. */
inline HANDLE ordinaryToken()
{
    SAFER_LEVEL_HANDLE level = nullptr;
    HANDLE token = nullptr;
    if (!SaferCreateLevel(SAFER_SCOPEID_USER, SAFER_LEVELID_NORMALUSER, SAFER_LEVEL_OPEN, &level, nullptr)) { return nullptr; }
    const bool isMade = SaferComputeTokenFromLevel(level, nullptr, &token, 0, nullptr) != FALSE;
    SaferCloseLevel(level);
    std::uint8_t medium[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof medium;
    if (!isMade || !CreateWellKnownSid(WinMediumLabelSid, nullptr, medium, &size)) { return nullptr; }
    TOKEN_MANDATORY_LABEL label { { medium, SE_GROUP_INTEGRITY } };
    // Whatever an administrator makes belongs to the administrators. An ordinary user could not open his own processes then.
    const std::vector<BYTE> user = tokenInfo(TokenUser);
    if (user.empty()) { return nullptr; }
    TOKEN_OWNER owner { reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid };
    const Rights rights(L"D:(A;;GA;;;SY)(A;;GA;;;" + userSid() + L")");
    TOKEN_DEFAULT_DACL usual { rights.list() };
    const bool isReady = usual.DefaultDacl && SetTokenInformation(token, TokenIntegrityLevel, &label, static_cast<DWORD>(sizeof label + size))
                      && SetTokenInformation(token, TokenOwner, &owner, sizeof owner)
                      && SetTokenInformation(token, TokenDefaultDacl, &usual, sizeof usual);
    return isReady ? token : nullptr;
}

// ----------------------------------------------------------------------------------------------------- the folder and the job

constexpr auto JobName = L"Local\\webview2-lab-security";

inline std::wstring home()
{
    PWSTR local = nullptr;
    SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local);
    const std::wstring folder = local ? local + std::wstring(OwnFolder) : L"";
    CoTaskMemFree(local);
    return folder;
}

/** A new empty folder of that name in the lab's own. */
inline std::wstring fresh(const std::wstring& name)
{
    const std::wstring folder = home() + L"\\" + name;
    removeAll(folder);
    CreateDirectoryW(folder.c_str(), nullptr);
    return folder;
}

inline bool isInTheLab()
{
    BOOL isIn = FALSE;
    const HANDLE job = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, JobName);
    if (!job) { return false; }
    IsProcessInJob(GetCurrentProcess(), job, &isIn);
    CloseHandle(job);
    return isIn != FALSE;
}

inline std::wstring ownPath()
{
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
}

/** What a program prints goes into the same log. */
inline PROCESS_INFORMATION startProgram(const std::wstring& path, const std::string& arguments, HANDLE token = nullptr, DWORD flags = 0)
{
    std::wstring line = L"\"" + path + L"\" " + widen(arguments);
    STARTUPINFOW start {};
    start.cb = sizeof start;
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    start.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    SetHandleInformation(start.hStdOutput, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(start.hStdError, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    PROCESS_INFORMATION made {};
    const BOOL isMade = token ? CreateProcessAsUserW(token, nullptr, line.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &start, &made)
                              : CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &start, &made);
    if (!isMade) { say(std::format("{} does not start: error {}", narrow(path), GetLastError())); }
    return made;
}

/** The processes of the lab: this one, and what it has started. */
inline std::vector<DWORD> labProcesses()
{
    std::vector<ULONG_PTR> room(1024);
    auto* const all = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(room.data());
    const HANDLE job = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, JobName);
    if (!job) { return {}; }
    QueryInformationJobObject(job, JobObjectBasicProcessIdList, all, static_cast<DWORD>(room.size() * sizeof room[0]), nullptr);
    CloseHandle(job);
    std::vector<DWORD> found;
    for (DWORD n = 0; n < all->NumberOfProcessIdsInList; ++n) { found.push_back(static_cast<DWORD>(all->ProcessIdList[n])); }
    return found;
}

/** Another program of this user. Its exit code, or nothing: it was ended after `ms`. */
inline std::optional<int> another(const std::string& role, double ms = 60'000)
{
    const PROCESS_INFORMATION made = startProgram(ownPath(), "--as " + role);
    if (!made.hProcess) { return std::nullopt; }
    const bool isDone = waitFor([&] { return WaitForSingleObject(made.hProcess, 0) == WAIT_OBJECT_0; }, ms);
    DWORD code = 0;
    if (!isDone) { TerminateProcess(made.hProcess, 1); }
    GetExitCodeProcess(made.hProcess, &code);
    CloseHandle(made.hThread);
    CloseHandle(made.hProcess);
    return isDone ? std::optional(static_cast<int>(code)) : std::nullopt;
}

// -------------------------------------------------------------------------------------------------- the server and its pages

struct Reply
{
    std::string body;
    std::string head = "Content-Type: text/html\r\nCache-Control: no-store\r\n";
    std::string status = "200 OK";
};
/** Pages that only one lab has. Nothing: it is not one of them. */
using MorePages = std::function<std::optional<Reply>(const std::string& path, const std::string& request)>;

/** Puts one marker into every store that a page has, each with an ending of its own. */
constexpr auto PlantPage = R"html(<!doctype html><title>plant</title><script>(async () => {
    const marker = new URLSearchParams(location.search).get("m");
    localStorage.setItem("key", marker + "-local");
    sessionStorage.setItem("key", marker + "-sessionstorage");
    document.cookie = "script=" + marker + "-script; max-age=8640000";
    await new Promise((resolve, reject) => {
        const opening = indexedDB.open("lab", 1);
        opening.onerror = reject;
        opening.onupgradeneeded = () => opening.result.createObjectStore("s");
        opening.onsuccess = () => {
            const change = opening.result.transaction("s", "readwrite", { durability: "strict" });
            change.objectStore("s").put({ token: marker + "-indexeddb" }, "k");
            change.oncomplete = () => { opening.result.close(); resolve(); };
            change.onerror = reject;
        };
    });
    await (await caches.open("lab")).put("/cached", new Response(marker + "-cachestorage"));
    await navigator.serviceWorker.register("/worker.js?m=" + marker);
    await navigator.serviceWorker.ready;
    await (await fetch("/page?m=" + marker)).text();
    window.done = "planted";
})().catch((error) => { window.done = "error " + error; });</script>)html";

/** Says which of them are there. */
constexpr auto LookPage = R"html(<!doctype html><title>look</title><script>(async () => {
    const seen = ["%COOKIES%", localStorage.getItem("key"), sessionStorage.getItem("key")];
    seen.push(await new Promise((resolve) => {
        const opening = indexedDB.open("lab", 1);
        opening.onerror = () => resolve("none");
        opening.onupgradeneeded = () => opening.result.createObjectStore("s");
        opening.onsuccess = () => {
            const asking = opening.result.transaction("s").objectStore("s").get("k");
            asking.onsuccess = () => { opening.result.close(); resolve(asking.result?.token); };
            asking.onerror = () => resolve("none");
        };
    }));
    seen.push(await (await caches.match("/cached"))?.text());
    for (const one of await navigator.serviceWorker.getRegistrations()) {
        seen.push((one.active || one.waiting || one.installing)?.scriptURL.replace(/.*m=/, "") + "-serviceworker");
    }
    window.done = "seen " + seen.join(" ");
})().catch((error) => { window.done = "error " + error; });</script>)html";

/** Only on this computer, one request per connection. It lives as long as the process. */
class Server
{
public:
    explicit Server(MorePages more = {})
    {
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
        const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in where {};
        where.sin_family = AF_INET;
        where.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int size = sizeof where;
        if (bind(listener, reinterpret_cast<sockaddr*>(&where), size) != 0 || listen(listener, SOMAXCONN) != 0) { return; }
        getsockname(listener, reinterpret_cast<sockaddr*>(&where), &size);
        m_port = ntohs(where.sin_port);
        std::thread([listener, pages = std::move(more)]
        {
            for (SOCKET one; (one = accept(listener, nullptr, nullptr)) != INVALID_SOCKET;) { std::thread(serve, one, pages).detach(); }
        }).detach();
    }
    int port() const { return m_port; }
    std::string address(const std::string& path, const std::string& host = "localhost") const
    {
        return std::format("http://{}:{}{}", host, m_port, path);
    }

private:
    static Reply answerTo(const std::string& path, const std::string& request)
    {
        const auto at = path.find("m=");
        const std::string marker = at == path.npos ? "" : path.substr(at + 2, path.find('&', at) - at - 2);
        if (path.starts_with("/plant"))
        {
            Reply page { PlantPage };
            page.head += std::format("Set-Cookie: lasting={0}-cookie; Max-Age=8640000; HttpOnly; SameSite=Lax\r\n"
                                     "Set-Cookie: {0}-cookiename-=1; Max-Age=8640000\r\nSet-Cookie: session={0}-session; HttpOnly\r\n", marker);
            return page;
        }
        if (path.starts_with("/look"))
        {
            Reply page { LookPage };
            const auto from = request.find("\r\nCookie: ");
            const std::string cookies = from == request.npos ? "" : request.substr(from + 10, request.find("\r\n", from + 10) - from - 10);
            page.body.replace(page.body.find("%COOKIES%"), 9, cookies);
            return page;
        }
        if (path.starts_with("/worker.js"))
        {
            return { "// " + marker + "-serviceworker\nself.oninstall = () => self.skipWaiting();",
                     "Content-Type: text/javascript\r\nCache-Control: no-cache\r\n" };
        }
        if (path.starts_with("/page")) { return { marker + "-page", "Content-Type: text/plain\r\nCache-Control: max-age=86400\r\n" }; }
        return { "Nothing here", "Content-Type: text/plain\r\n", "404 Not Found" };
    }

    static void serve(SOCKET one, const MorePages& more)
    {
        std::string request;
        char part[4096];
        while (request.find("\r\n\r\n") == request.npos && request.size() < 65536)
        {
            const int got = recv(one, part, sizeof part, 0);
            if (got <= 0) { closesocket(one); return; }
            request.append(part, static_cast<std::size_t>(got));
        }
        const auto from = request.find(' ') + 1;
        const std::string path = request.substr(from, request.find(' ', from) - from);
        std::optional<Reply> reply = more ? more(path, request) : std::nullopt;
        if (!reply) { reply = answerTo(path, request); }
        const std::string all = std::format("HTTP/1.1 {}\r\n{}Content-Length: {}\r\nConnection: close\r\n\r\n{}", reply->status, reply->head,
                                            reply->body.size(), reply->body);
        send(one, all.data(), static_cast<int>(all.size()), 0);
        shutdown(one, SD_SEND);
        while (recv(one, part, sizeof part, 0) > 0) {}
        closesocket(one);
    }

    int m_port = 0;
};

inline std::string newMarker()
{
    static int number = 0;
    LARGE_INTEGER ticks;
    QueryPerformanceCounter(&ticks);
    return std::format("LAB{:x}x{}", ticks.QuadPart, ++number);
}

inline std::string plant(const std::string& marker) { return "/plant?m=" + marker; }

/** What a profile keeps, and what ends with its last page. A marker's ending says from which of them it is. */
const std::vector<std::string> LastingStores { "cookie", "script", "local", "indexeddb", "cachestorage", "serviceworker" };
const std::vector<std::string> PassingStores { "session", "sessionstorage" };

/** What a page still has of what was planted. */
struct Back
{
    std::set<std::string> found;
    std::string words;

    Back(const std::string& said, const std::string& marker)
    {
        std::string gone;
        std::vector<std::string> stores = LastingStores;
        stores.insert(stores.end(), PassingStores.begin(), PassingStores.end());
        for (const std::string& store : stores)
        {
            const std::string wanted = marker + "-" + store;
            for (auto at = said.find(wanted); at != said.npos; at = said.find(wanted, at + 1))
            {
                const auto end = at + wanted.size();
                if (end >= said.size() || said[end] < 'a' || said[end] > 'z') { found.insert(store); } // Not "sessionstorage" for "session".
            }
            (found.contains(store) ? words : gone) += " " + store;
        }
        words = "there:" + (words.empty() ? " nothing" : words) + ", gone:" + (gone.empty() ? " nothing" : gone);
    }
    bool hasAll(const std::vector<std::string>& stores) const
    {
        return std::ranges::all_of(stores, [this](const std::string& store) { return found.contains(store); });
    }
};

// ------------------------------------------------------------------------------------------------------------------- Edge

/** Those of the app, and what a question adds to them. */
struct How
{
    std::string switches {};
    bool isExclusive = false; ///< ExclusiveUserDataFolderAccess.
};

#if defined(__GNUC__) // As in ComSupport.h.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif
class Options final : public ComObject<ICoreWebView2EnvironmentOptions>, public ICoreWebView2EnvironmentOptions2
{
public:
    explicit Options(const How& how)
        : m_switches(L"--autoplay-policy=no-user-gesture-required --disk-cache-size=67108864 " + widen(how.switches))
        , m_isExclusive(how.isExclusive)
    {
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object || !IsEqualIID(iid, IID_ICoreWebView2EnvironmentOptions2)) { return ComObject::QueryInterface(iid, object); }
        *object = static_cast<ICoreWebView2EnvironmentOptions2*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ComObject::AddRef(); }
    ULONG STDMETHODCALLTYPE Release() override { return ComObject::Release(); }

    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* value) override { return copy(m_switches, value); }
    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* value) override { *value = nullptr; return S_OK; }
    HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* value) override { return copy(L"110.0.1587.40", value); }
    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* allow) override { *allow = FALSE; return S_OK; }
    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_ExclusiveUserDataFolderAccess(BOOL* value) override { *value = m_isExclusive; return S_OK; }
    HRESULT STDMETHODCALLTYPE put_ExclusiveUserDataFolderAccess(BOOL) override { return E_NOTIMPL; }

private:
    ~Options() override = default;
    static HRESULT copy(const std::wstring& text, LPWSTR* out)
    {
        const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
        *out = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
        if (!*out) { return E_OUTOFMEMORY; }
        std::memcpy(*out, text.c_str(), bytes);
        return S_OK;
    }

    const std::wstring m_switches;
    const bool m_isExclusive;
};
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

struct Page
{
    CallbackScope scope;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> core;
    HRESULT error = E_PENDING; ///< Why there is none.

    ~Page() { close(); }
    explicit operator bool() const { return static_cast<bool>(core); }
    void close()
    {
        scope.cancel();
        core.reset();
        if (controller) { controller->Close(); }
        controller.reset();
    }
    std::string script(const std::string& code) const
    {
        const auto result = std::make_shared<std::optional<std::string>>();
        const auto done = makeCallback<ICoreWebView2ExecuteScriptCompletedHandler>(scope,
            [result](HRESULT, LPCWSTR json) { *result = json ? narrow(json) : ""; });
        if (!core || FAILED(core->ExecuteScript(widen(code).c_str(), done.get()))) { return {}; }
        waitFor([&] { return result->has_value(); }, 10'000);
        return result->value_or("");
    }
    void crash() const
    {
        if (core) { core->CallDevToolsProtocolMethod(L"Page.crash", L"{}", nullptr); }
    }
    /** What the page has to say once it is done with everything: it leaves that in window.done. */
    std::string visit(const std::string& address) const
    {
        static int number = 0; // Or an answer of the page before could be taken for one of this page.
        const std::string mark = std::format("{}v={}", address.find('?') == address.npos ? "?" : "&", ++number);
        if (!core || FAILED(core->Navigate(widen(address + mark).c_str()))) { return "no page"; }
        std::string said;
        waitFor([&]
        {
            pause(50);
            said = script("location.href.endsWith('" + mark + "') ? (window.done || '') : ''");
            return said.size() > 4; // More than "" and null.
        }, 20'000);
        return said.size() > 4 ? said : "no answer";
    }
    std::wstring folder() const
    {
        ComPtr<ICoreWebView2Profile> profile;
        const auto newer = core.as<ICoreWebView2_13>();
        LPWSTR path = nullptr;
        if (!newer || FAILED(newer->get_Profile(profile.put())) || FAILED(profile->get_ProfilePath(&path)) || !path) { return {}; }
        const std::wstring found = path;
        CoTaskMemFree(path);
        return found;
    }
};

/** One data folder with its browser process. */
class Browser
{
public:
    explicit Browser(const std::wstring& folder, const How& how = {})
    {
        static const auto create = function<decltype(&CreateCoreWebView2EnvironmentWithOptions)>(
            LoadLibraryExW(L"WebView2Loader.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR), "CreateCoreWebView2EnvironmentWithOptions");
        if (!create) { say("WebView2Loader.dll is not beside this program"); return; }
        m_window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                   GetModuleHandleW(nullptr), nullptr);
        const auto done = makeCallback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(m_scope,
            [this](HRESULT result, ICoreWebView2Environment* made)
            {
                m_error = result;
                if (made) { m_environment = queryAs<ICoreWebView2Environment10>(made); }
            });
        const auto options = ComPtr<ICoreWebView2EnvironmentOptions>::adopt(new Options(how));
        const HRESULT started = create(nullptr, folder.c_str(), options.get(), done.get());
        if (FAILED(started)) { m_error = started; }
        waitFor([&] { return m_error != E_PENDING; }, 30'000);
        m_scope.cancel();
    }
    ~Browser()
    {
        end();
        if (m_window) { DestroyWindow(m_window); }
    }
    Browser(const Browser&) = delete;
    Browser& operator=(const Browser&) = delete;

    /** Never null, but it may be empty. */
    std::unique_ptr<Page> open(const wchar_t* profile)
    {
        auto page = std::make_unique<Page>();
        page->error = m_error;
        ComPtr<ICoreWebView2ControllerOptions> options;
        if (!m_environment || FAILED(m_environment->CreateCoreWebView2ControllerOptions(options.put()))) { return page; }
        options->put_ProfileName(profile);
        page->error = E_PENDING;
        const auto done = makeCallback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(page->scope,
            [into = page.get()](HRESULT result, ICoreWebView2Controller* made)
            {
                into->controller = ComPtr<ICoreWebView2Controller>(made);
                into->error = result;
            });
        const HRESULT started = m_environment->CreateCoreWebView2ControllerWithOptions(m_window, options.get(), done.get());
        if (FAILED(started)) { page->error = started; }
        waitFor([&] { return page->error != E_PENDING; }, 30'000);
        if (!page->controller) { return page; }
        page->controller->get_CoreWebView2(page->core.put());
        page->controller->put_Bounds({ 0, 0, 800, 600 });
        UINT32 id = 0;
        if (!m_process && page->core && SUCCEEDED(page->core->get_BrowserProcessId(&id))) { m_process = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, id); }
        return page;
    }
    ICoreWebView2Environment10* environment() const { return m_environment.get(); }
    std::string version() const
    {
        LPWSTR text = nullptr;
        if (!m_environment || FAILED(m_environment->get_BrowserVersionString(&text)) || !text) { return "none"; }
        const std::string found = narrow(text);
        CoTaskMemFree(text);
        return found;
    }
    /** As a crash, or somebody with the Task Manager. */
    void crash() const { if (m_process) { TerminateProcess(m_process, 1); } }
    /** Once every page is closed. How long its process went on, or nothing: it did not end. */
    std::optional<double> end()
    {
        m_environment.reset();
        if (!m_process) { return 0.0; }
        const double from = now();
        const bool isGone = waitFor([&] { return WaitForSingleObject(m_process, 0) == WAIT_OBJECT_0; }, 30'000);
        CloseHandle(std::exchange(m_process, nullptr));
        return isGone ? std::optional(now() - from) : std::nullopt;
    }

private:
    CallbackScope m_scope;
    ComPtr<ICoreWebView2Environment10> m_environment;
    HRESULT m_error = E_PENDING;
    HWND m_window = nullptr;
    HANDLE m_process = nullptr;
};

inline std::string took(const std::optional<double>& ms) { return ms ? std::format("{:.0f} ms", *ms) : "never"; }

// ------------------------------------------------------------------------------------------------------------ the whole run

struct Question
{
    char letter;
    int seconds; ///< Then it is ended.
    bool needsEdge;
    void (*ask)();
};
/** What the program does as "another program". */
struct Role
{
    std::string_view name;
    int (*play)(const std::vector<std::string>& words);
};

constexpr int Asked = 1000; ///< Exit code of a letter that was asked to the end, plus the number of wrong controls. A crash cannot look like that.
constexpr int NoEdge = 100;
constexpr int NoSuchRole = 101;
inline bool isAskedToTheEnd(const std::optional<int>& code) { return code && *code >= Asked && *code < 2 * Asked; }

inline int playPart(const std::vector<std::string>& words, const std::vector<Question>& questions, const std::vector<Role>& roles)
{
    if (words.size() < 2 || !isInTheLab()) { say("Only the lab itself starts this"); return NoSuchRole; }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (const Role& role : roles) { if (words[0] == "--as" && words[1] == role.name) { return role.play({ words.begin() + 2, words.end() }); } }
    for (const Question& question : questions)
    {
        if (words[0] != "--ask" || words[1] != std::string(1, question.letter)) { continue; }
        asked = question.letter;
        CreateDirectoryW(home().c_str(), nullptr);
        say(std::format("---- {}, asked by {}", asked, isOrdinaryUser() ? "an ordinary user" : "AN ADMINISTRATOR"));
        if (question.needsEdge)
        {
            Browser browser(fresh(L"first"));
            const auto page = browser.open(L"app");
            if (!*page) { say("There is no Edge: " + hex(page->error)); return NoEdge; }
        }
        question.ask();
        return Asked + wrong;
    }
    return NoSuchRole;
}

/** Asks one letter. Its exit code, or nothing: its time was up, or it did not even start. */
inline std::optional<int> askOne(const Question& question, HANDLE job, HANDLE token, double ms)
{
    const PROCESS_INFORMATION made = startProgram(ownPath(), std::format("--ask {}", question.letter), token, CREATE_SUSPENDED);
    if (!made.hProcess) { return NoEdge; }
    std::optional<int> result;
    DWORD code = 0;
    if (!AssignProcessToJobObject(job, made.hProcess)) { say(std::format("No job: error {}", GetLastError())); TerminateProcess(made.hProcess, 1); }
    else
    {
        ResumeThread(made.hThread);
        const bool isDone = WaitForSingleObject(made.hProcess, static_cast<DWORD>(ms)) == WAIT_OBJECT_0;
        if (isDone && GetExitCodeProcess(made.hProcess, &code)) { result = static_cast<int>(code); }
    }
    CloseHandle(made.hThread);
    CloseHandle(made.hProcess);
    // Whatever it has left behind, Edge above all.
    TerminateJobObject(job, 1);
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION count {};
    for (int round = 0; round < 100; ++round)
    {
        const BOOL isKnown = QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &count, sizeof count, nullptr);
        if (!isKnown || count.ActiveProcesses == 0) { break; }
        Sleep(100);
    }
    for (int round = 0; round < 20 && removeAll(home()) > 0; ++round) { Sleep(250); }
    return result;
}

/** `minutes` is for all letters together. */
inline int run(int count, char** values, int minutes, const std::vector<Question>& questions, const std::vector<Role>& roles = {})
{
    const std::vector<std::string> words(values + 1, values + count);
    if (!words.empty() && words[0].starts_with("--"))
    {
        const int code = playPart(words, questions, roles);
        std::fflush(stdout);
        // Without a goodbye: Edge's library and the server still have threads.
        TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
        return code;
    }

    if (home().empty()) { say("No %LOCALAPPDATA%"); return 1; }
    const double begin = now();
    const Rights rights(L"D:(A;;GA;;;SY)(A;;GA;;;" + userSid() + L")S:(ML;;NW;;;ME)"); // An ordinary user has to see it.
    SECURITY_ATTRIBUTES forUser { sizeof forUser, rights.all(), FALSE };
    SetLastError(ERROR_SUCCESS);
    const HANDLE job = CreateJobObjectW(&forUser, JobName);
    if (!job || GetLastError() == ERROR_ALREADY_EXISTS) { say("A lab is running already"); return 1; }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits)) { say("No job"); return 1; }
    removeAll(home()); // Of a lab that was ended.
    const HANDLE token = ordinaryToken();
    if (!token) { say(std::format("No token for an ordinary user: error {}", GetLastError())); }

    std::string letters = words.empty() ? "" : words[0];
    if (words.empty()) { for (const Question& question : questions) { letters += question.letter; } }
    std::string doubtful;
    std::string missing;
    for (const char letter : letters)
    {
        const auto question = std::ranges::find(questions, letter, &Question::letter);
        if (question == questions.end()) { say(std::format("There is no question {}", letter)); missing += letter; continue; }
        const auto ask = [&](HANDLE who) -> std::optional<int>
        {
            const double left = minutes * 60'000.0 - (now() - begin);
            return left < 5'000 ? std::nullopt : askOne(*question, job, who, std::min(left, question->seconds * 1000.0));
        };
        const double from = now();
        std::optional<int> code = ask(token);
        if (code && !isAskedToTheEnd(code) && token)
        {
            say(std::format("It did not work as an ordinary user ({}). Once more, as whoever has started the lab", *code));
            code = ask(nullptr);
        }
        if (!isAskedToTheEnd(code)) { missing += letter; }
        else if (*code > Asked) { doubtful += letter; }
        const std::string how = isAskedToTheEnd(code) ? "done" : code ? std::format("it did not work, code {}", *code) : "NOT DONE IN TIME, ended";
        say(std::format("---- {}: {} after {:.0f} s", letter, how, (now() - from) / 1000));
    }
    say(std::format("THE END after {:.0f} s. Letters with a wrong control: {}. Not asked to the end: {}.", (now() - begin) / 1000,
                    doubtful.empty() ? "none" : doubtful, missing.empty() ? "none" : missing));
    CloseHandle(job);
    return missing.empty() ? 0 : 1;
}

} // namespace lab
