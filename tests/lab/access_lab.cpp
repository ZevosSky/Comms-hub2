/**
 * @file access_lab.cpp
 * @brief Asks a real Windows and the real Edge WebView2 how far others get into an app like Comms Hub: a page that asks for servers on this
 *        computer, a server that would like to know who is signed in to Windows, and Windows itself after a crash of a program that keeps
 *        others out of its memory. Nothing in it is a test of the app: the log is the result.
 *
 * Who asks, for how long, how to read the lines, and why this program can look at nothing but what it has made itself: see Lab.h. In
 * particular: of what Edge says to a server that wants a sign-in, only the first word is looked at. Nothing of it is kept or printed, and
 * the server does not go on with it. The name and the password that are typed here are made up.
 *
 * Whether another program gets into our memory (A) and into our data folder (D) was asked here first. Now the self-test asks it of the
 * app itself.
 *
 * QUESTIONS (access_lab.exe [letters]; without letters all of them, in about six minutes)
 *  C  The app keeps other programs of the user out of its memory with a list of rights. After a crash Windows starts it again, if it has
 *     run for a minute. Does Windows still do that for a program with such a list? Two small programs of the lab's own with a page of Edge
 *     crash, one with the list and one without. Decides whether the list can stay as it is.
 *  E  May an ordinary program write below HKCU\Software\Policies, where Edge would take switches for our browser from? The key is only
 *     opened, and nothing is written. Decides whether the app has to protect itself against that.
 *  L  A page from the internet asks a server on this computer, as some company sign-ins do. Edge as it is lets it, and nobody is asked. Do
 *     the switches that the app has on Linux change that? Asked for each way to such a server, with a yes and with a no. And an app whose
 *     own address is on this computer: does it still work, unasked? Decides whether the app gets these switches.
 *     The page comes from 127.0.0.1 too, and a switch lets it count as one from outside.
 *  N  A server in the company's network asks for the sign-in of Windows. Without --auth-server-allowlist Edge begins with it, and nobody was
 *     asked. The app has that switch, with a name that does not exist. Can such a sign-in still be made with a name and a password that are
 *     typed? And in which order does Edge tell of all that? Decides whether the switch can stay.
 *     For that the made-up host "comms-hub-lab" is put into the zone "Local intranet" of this user, and taken out again.
 *
 * WHAT A CONTROL MEANS
 *  - C: a program without the list has to be started again. Else this Windows does that for nobody.
 *  - L: without the switches nobody is asked. When that is wrong, Edge has the check on by itself now, and the app needs no switches.
 *  - N: Windows has to count the host as one of the company's network, without the switch Edge has to begin by itself, and a plain question
 *    for a password has to reach us.
 */
#include "Lab.h"

#include <urlmon.h>

#include <atomic>

using namespace lab;

namespace
{

// ------------------------------------------------------------------------------------------------ C: a crash with a list of rights

std::wstring sign(const std::string& kind) { return home() + L"\\again-" + widen(kind) + L".txt"; }

/** In the program that crashes. */
int crash(const std::vector<std::string>& words)
{
    const std::string kind = words.empty() ? "" : words[0];
    if (kind == "closed")
    {
        // As in src/platform/OwnMemory.cpp: to see that it runs and what it is, to wait for it, to end it.
        const Rights list(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x101401;;;" + userSid() + L")(A;;RC;;;OW)");
        constexpr SECURITY_INFORMATION What = DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION;
        if (!list.all() || !SetKernelObjectSecurity(GetCurrentProcess(), What, list.all())) { return 1; }
    }
    SetErrorMode(0); // Whoever has started the lab may have told Windows to keep quiet about crashes.
    if (FAILED(RegisterApplicationRestart(widen("--again " + kind).c_str(), RESTART_NO_PATCH | RESTART_NO_REBOOT))) { return 2; }
    // Edge's library is in the app as well, and looks after crashes by itself.
    Browser browser(fresh(L"crash-" + widen(kind)), { .isExclusive = true });
    const auto page = browser.open(L"app");
    if (!*page) { return 4; }
    pause(65'000); // For a program that ran for less than a minute Windows does nothing.
    RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    return 3;
}

/** Started by Windows, and so not in the lab's job. It leaves its sign in the lab's folder, if there is one, and is gone. */
int startedAgain(const std::string& kind)
{
    if (kind == "open" || kind == "closed") { writeAll(sign(kind), "here"); }
    return 0;
}

void whoComesBack()
{
    onlyAsOrdinaryUser();
    const double from = now();
    std::map<std::string, PROCESS_INFORMATION> programs;
    for (const char* const kind : { "open", "closed" }) { programs[kind] = startProgram(ownPath(), std::string("--as crash ") + kind); }
    std::map<std::string, double> back;
    waitFor([&]
    {
        pause(200);
        for (const auto& [kind, program] : programs) { if (!back.contains(kind) && readAll(sign(kind))) { back[kind] = now() - from; } }
        return back.size() == programs.size();
    }, 150'000);
    for (const auto& [kind, program] : programs)
    {
        DWORD code = 0;
        GetExitCodeProcess(program.hProcess, &code);
        const std::string how = back.contains(kind) ? std::format("back after {:.0f} s", back[kind] / 1000) : "not back";
        const std::string seen = std::format("ended with {:x}, {}", code, how);
        if (kind == "open") { control("a program without the list is started again after its crash", back.contains(kind), seen); }
        else { decides("and so is one with the list", back.contains(kind), seen); }
        CloseHandle(program.hThread);
        CloseHandle(program.hProcess);
    }
}

// --------------------------------------------------------------------------------------------------------- E: the user's policies

void whoWritesPolicies()
{
    onlyAsOrdinaryUser();
    const auto opening = [](const wchar_t* path)
    {
        HKEY key = nullptr;
        const LSTATUS error = RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_SET_VALUE | KEY_CREATE_SUB_KEY, &key);
        if (key) { RegCloseKey(key); }
        return error;
    };
    control("HKCU\\Software can be opened for writing", opening(L"Software") == ERROR_SUCCESS);
    for (const wchar_t* const path : { L"Software\\Policies", L"Software\\Policies\\Microsoft" })
    {
        const LSTATUS error = opening(path);
        decides(std::format("HKCU\\{} is closed to an ordinary program", narrow(path)), error != ERROR_SUCCESS,
                std::format("error {}: 0 is open, 5 refused, 2 not there", error));
    }
}

// ------------------------------------------------------------------------------------------------ L and N: what a server may ask

/** What Edge told us about a page, and what it gets from us. */
struct Heard
{
    COREWEBVIEW2_PERMISSION_STATE permission = COREWEBVIEW2_PERMISSION_STATE_DENY;
    bool types = false;    ///< A name and a password, when they are asked for.
    std::string kinds;     ///< Of permissions.
    int passwords = 0;
    std::string order;     ///< Of the events.
};

/** Answers as the app would, and writes down what was asked. */
void listen(const Page& page, Heard& heard)
{
    if (!page.core) { return; }
    EventRegistrationToken token {};
    const auto permission = makeCallback<ICoreWebView2PermissionRequestedEventHandler>(page.scope,
        [&heard](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args)
        {
            COREWEBVIEW2_PERMISSION_KIND kind {};
            args->get_PermissionKind(&kind);
            args->put_State(heard.permission);
            if (const auto newer = queryAs<ICoreWebView2PermissionRequestedEventArgs3>(args)) { newer->put_SavesInProfile(FALSE); }
            if (kind == COREWEBVIEW2_PERMISSION_KIND_LOCAL_NETWORK) { heard.kinds += " LOCAL_NETWORK"; }
            else if (kind == COREWEBVIEW2_PERMISSION_KIND_LOOPBACK_NETWORK) { heard.kinds += " LOOPBACK_NETWORK"; }
            else { heard.kinds += std::format(" kind {}", static_cast<int>(kind)); }
        });
    const auto password = makeCallback<ICoreWebView2BasicAuthenticationRequestedEventHandler>(page.scope,
        [&heard](ICoreWebView2*, ICoreWebView2BasicAuthenticationRequestedEventArgs* args)
        {
            ++heard.passwords;
            heard.order += " password";
            ComPtr<ICoreWebView2BasicAuthenticationResponse> response;
            // Once: what is made up can't be right, and Edge would ask for ever.
            const bool types = heard.types && heard.passwords == 1 && SUCCEEDED(args->get_Response(response.put())) && response;
            if (!types) { args->put_Cancel(TRUE); return; }
            response->put_UserName(L"comms-hub-lab");
            response->put_Password(L"made up");
        });
    const auto starting = makeCallback<ICoreWebView2NavigationStartingEventHandler>(page.scope,
        [&heard](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*) { heard.order += " starting"; });
    const auto loading = makeCallback<ICoreWebView2ContentLoadingEventHandler>(page.scope,
        [&heard](ICoreWebView2*, ICoreWebView2ContentLoadingEventArgs*) { heard.order += " content"; });
    const auto completed = makeCallback<ICoreWebView2NavigationCompletedEventHandler>(page.scope,
        [&heard](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args)
        {
            BOOL isFine = FALSE;
            args->get_IsSuccess(&isFine);
            heard.order += isFine ? " completed" : " failed";
        });
    page.core->add_PermissionRequested(permission.get(), &token);
    page.core->add_NavigationStarting(starting.get(), &token);
    page.core->add_ContentLoading(loading.get(), &token);
    page.core->add_NavigationCompleted(completed.get(), &token);
    if (const auto newer = page.core.as<ICoreWebView2_10>()) { newer->add_BasicAuthenticationRequested(password.get(), &token); }
}

/** As in src/engine/qtwebengine/Processes.cpp, and the one for WebSocket by its name, should it be off by itself. */
constexpr auto AskFirst = "--enable-features=LocalNetworkAccessChecks:LocalNetworkAccessChecksWarn/false,LocalNetworkAccessChecksWebSockets,"
                          "LocalNetworkAccessForNavigations,LocalNetworkAccessForSubframeNavigations,LocalNetworkAccessForWorkers";

/** Each way from a page to a server. %IN% is where that is, without "http:". */
const std::map<std::string, std::string> WaysIn {
    { "fetch", "fetch('http:%IN%/').then((r) => r.text()).then((t) => { window.done = 'read ' + t; }, (e) => { window.done = 'refused ' + e; });" },
    { "socket", "const s = new WebSocket('ws:%IN%/'); s.onerror = s.onclose = () => { window.done = 'the socket has ended'; };" },
    { "worker", "const w = new Worker('/worker'); w.onmessage = (m) => { window.done = m.data; };" },
    { "frame", "onmessage = (m) => { window.done = m.data; }; setTimeout(() => { window.done ||= 'nothing came'; }, 4000);"
               "document.body.append(Object.assign(document.createElement('iframe'), { src: 'http:%IN%/frame' }));" },
    { "navigation", "location.replace('http:%IN%/navigation' + location.search);" },
};

void whoAsksThisComputer()
{
    std::atomic<int> arrived = 0;
    const Server inside([&](const std::string& path, const std::string&) -> std::optional<Reply>
    {
        if (path.starts_with("/favicon")) { return std::nullopt; }
        ++arrived;
        if (path.starts_with("/frame")) { return Reply { "<!doctype html><script>parent.postMessage('read hello', '*');</script>" }; }
        if (path.starts_with("/navigation")) { return Reply { "<!doctype html><script>window.done = 'read hello';</script>" }; }
        return Reply { "hello", "Content-Type: text/plain\r\nAccess-Control-Allow-Origin: *\r\nCache-Control: no-store\r\n" };
    });
    const std::string in = inside.address("", "127.0.0.1").substr(5);
    const Server outside([&](const std::string& path, const std::string&) -> std::optional<Reply>
    {
        if (path.starts_with("/worker") && path.find("v=") == path.npos)
        {
            return Reply { "fetch('http:" + in + "/').then((r) => r.text()).then((t) => postMessage('read ' + t), (e) => postMessage('refused ' + e));",
                           "Content-Type: text/javascript\r\nCache-Control: no-store\r\n" };
        }
        const auto way = WaysIn.find(path.substr(1, path.find('?') - 1));
        if (way == WaysIn.end()) { return std::nullopt; }
        std::string script = way->second;
        if (const auto at = script.find("%IN%"); at != script.npos) { script.replace(at, 4, in); }
        return Reply { "<!doctype html><title>asks</title><body><script>" + script + "</script></body>" };
    });

    struct Round { std::string words; bool isOutside; bool isSwitched; bool isAllowed; std::string counts {}; };
    const std::string fromOutside = std::format("--ip-address-space-overrides=127.0.0.1:{}=public", outside.port());
    const Round rounds[] = {
        { "a page from outside, without the switches", true, false, false },
        { "a page from outside, refused", true, true, false },
        { "a page from outside, allowed", true, true, true },
        { "an app whose own address is on this computer", false, true, false },
        // Names of the kinds have moved with the versions of Chromium, so this one is only looked at.
        { "a page from outside and a device in the network, allowed", true, true, true, std::format(",127.0.0.1:{}=local", inside.port()) },
    };
    for (const Round& round : rounds)
    {
        const std::string switches = (round.isOutside ? fromOutside + round.counts : "") + " " + (round.isSwitched ? AskFirst : "");
        Browser browser(fresh(L"network"), { .switches = switches, .isExclusive = true });
        for (const auto& [way, script] : WaysIn)
        {
            // A profile for each: an answer that Edge keeps would hide the next question.
            const auto page = browser.open(widen(way).c_str());
            Heard heard;
            heard.permission = round.isAllowed ? COREWEBVIEW2_PERMISSION_STATE_ALLOW : COREWEBVIEW2_PERMISSION_STATE_DENY;
            listen(*page, heard);
            arrived = 0;
            const std::string said = page->visit(outside.address("/" + way, "127.0.0.1"));
            const std::string seen = std::format("the page says {}, we were asked for{}, {} questions arrived", said,
                                                 heard.kinds.empty() ? " nothing" : heard.kinds, arrived.load());
            const bool isAsked = !heard.kinds.empty();
            const std::string what = std::format("{}, by {}", round.words, way);
            if (!round.isSwitched) { control(what + ": it gets there, and nobody is asked", arrived > 0 && !isAsked, seen); }
            else if (!round.isOutside) { decides(what + ": it gets there, and nobody is asked", arrived > 0 && !isAsked, seen); }
            else if (!round.counts.empty()) { answer(what, seen); }
            else { decides(what + ": Edge asks us, and our answer counts", isAsked && (arrived > 0) == round.isAllowed, seen); }
            page->close(); // Before `heard` is gone.
        }
    }
}

/** While it lives, a made-up host belongs to the company's network for this user of Windows. */
class InTheCompany
{
public:
    static constexpr auto Host = "comms-hub-lab";

    InTheCompany()
    {
        m_error = CoInternetCreateSecurityManager(nullptr, m_zones.put(), 0);
        if (m_zones) { m_error = m_zones->SetZoneMapping(URLZONE_INTRANET, Site, SZM_CREATE); }
    }
    ~InTheCompany()
    {
        if (m_zones) { m_zones->SetZoneMapping(URLZONE_INTRANET, Site, SZM_DELETE); }
    }
    InTheCompany(const InTheCompany&) = delete;
    InTheCompany& operator=(const InTheCompany&) = delete;

    HRESULT error() const { return m_error; }
    DWORD zoneOf(const std::string& address) const
    {
        auto zone = static_cast<DWORD>(URLZONE_INVALID);
        if (m_zones) { m_zones->MapUrlToZone(widen(address).c_str(), &zone, 0); }
        return zone;
    }

private:
    static constexpr auto Site = L"http://comms-hub-lab";
    ComPtr<IInternetSecurityManager> m_zones;
    HRESULT m_error = S_OK;
};

void whoSignsInByItself()
{
    std::atomic<int> began = 0;
    const Server server([&](const std::string& path, const std::string& request) -> std::optional<Reply>
    {
        const std::string way = path.starts_with("/ntlm") ? "NTLM" : path.starts_with("/negotiate") ? "Negotiate" : "Basic";
        // Its first word is all that we want to know. The answer to that would have to be a question, and there is none here.
        if (request.find("\r\nAuthorization: " + way) != request.npos)
        {
            ++began;
            return Reply { "<script>window.done = 'began to sign in'</script>" };
        }
        Reply asking { "<script>window.done = 'did not sign in'</script>" };
        asking.head += "WWW-Authenticate: " + way + (way == "Basic" ? " realm=\"lab\"" : "") + "\r\n";
        asking.status = "401 Unauthorized";
        return asking;
    });
    const InTheCompany company;
    const std::string address = server.address("/", InTheCompany::Host);
    const DWORD zone = company.zoneOf(address);
    control("Windows counts the host as one of the company's network", zone == static_cast<DWORD>(URLZONE_INTRANET),
            std::format("zone {}, putting it there said {}", static_cast<int>(zone), hex(company.error())));
    enum class Case { WithoutTheSwitch, Unasked, Typed };
    for (const Case one : { Case::WithoutTheSwitch, Case::Unasked, Case::Typed })
    {
        const std::string switches = std::format("--host-resolver-rules=\"MAP {} 127.0.0.1\"{}", InTheCompany::Host,
                                                 one == Case::WithoutTheSwitch ? "" : " --auth-server-allowlist=comms-hub.invalid");
        Browser browser(fresh(L"company"), { .switches = switches, .isExclusive = true });
        for (const char* const way : { "basic", "ntlm", "negotiate" })
        {
            const auto page = browser.open(widen(way).c_str()); // Edge keeps for its profile what was typed.
            Heard heard;
            heard.types = one == Case::Typed;
            listen(*page, heard);
            began = 0;
            const std::string said = page->visit(address + way);
            const std::string seen = std::format("began {} times, we were asked for a password {} times, the page says {}, events:{}", began.load(),
                                                 heard.passwords, said, heard.order);
            const bool isPlain = way == std::string_view("basic");
            if (one == Case::Typed)
            {
                decides(std::format("{} with a name and a password that are typed: Edge begins to sign in", way), heard.passwords > 0 && began > 0, seen);
            }
            else if (isPlain) { control("a plain question for a password reaches us, and nothing is sent before", heard.passwords > 0 && began == 0, seen); }
            else if (one == Case::WithoutTheSwitch) { control(std::format("without the switch Edge begins with {} by itself", way), began > 0, seen); }
            else { decides(std::format("with the switch Edge does not begin with {}, and asks us", way), began == 0 && heard.passwords > 0, seen); }
            page->close(); // Before `heard` is gone.
        }
    }
}

} // namespace

int main(int count, char** values)
{
    if (count == 3 && std::string_view(values[1]) == "--again") { return startedAgain(values[2]); }
    return run(count, values, 10,
               { { 'C', 200, true, whoComesBack },
                 { 'E', 20, false, whoWritesPolicies },
                 { 'L', 280, true, whoAsksThisComputer },
                 { 'N', 200, true, whoSignsInByItself } },
               { { "crash", crash } });
}
