/**
 * @file access_lab.cpp
 * @brief Asks a real Windows and the real Edge WebView2 how far others get into an app like Comms Hub: another program of the same user, a
 *        page that asks for servers on this computer, and a server that would like to know who is signed in to Windows. Nothing in it is a
 *        test of the app: the log is the result.
 *
 * Who asks, for how long, how to read the lines, and why this program can look at nothing but what it has made itself: see Lab.h. In
 * particular: "another program" only asks Windows for a right to the lab's own processes and gives it back at once. It never reads their
 * memory. And of what Edge says to a server that wants a sign-in, only the first word is looked at. Nothing of it is kept or printed, and
 * the server does not go on with it.
 *
 * QUESTIONS (access_lab.exe [letters]; without letters all of them, in about five minutes)
 *  A  Which rights does another program of the user get to a program that shows pages, and to each process of Edge? Then the same with a
 *     strict list of rights on the program, set before Edge starts: do others stay out, and does Edge go on with us like that?
 *     Decides whether the app gives itself such a list.
 *  D  ExclusiveUserDataFolderAccess. Another program that opens the same data folder can ask Edge for the cookies, HttpOnly or not. Is it
 *     refused with this setting? And are we not: with a second profile, at the next start, and at the start after a crash?
 *     Decides whether the app uses it.
 *  E  May an ordinary program write below HKCU\Software\Policies, where Edge would take switches for our browser from? The key is only
 *     opened, and nothing is written. Decides whether the app has to protect itself against that.
 *  L  A page from the internet asks a server on this computer, as some company sign-ins do. Does Edge ask us, and as which kind of
 *     permission? The page comes from 127.0.0.1 too, and a switch lets it count as one from outside.
 *     Decides whether the app has to know these kinds: what it does not know it refuses without a word.
 *  N  A server in the company's network asks for the sign-in of Windows. Does Edge begin with it, and nobody was asked? Does
 *     --auth-server-allowlist, with a name that does not exist, stop that? Decides whether the app gets this switch.
 *     For that the made-up host "comms-hub-lab" is put into the zone "Local intranet" of this user, and taken out again.
 *
 * WHAT A CONTROL MEANS
 *  - A, D: without the setting the others have to get in, and the asking has to be done by an ordinary user. Else "kept out" means nothing.
 *  - N: Windows has to count the host as one of the company's network, and a plain question for a password has to reach us.
 */
#include "Lab.h"

#include <urlmon.h>

#include <atomic>
#include <iterator>

using namespace lab;

namespace
{

// ------------------------------------------------------------------------------------------------------------ another program

std::wstring note() { return home() + L"\\said.txt"; }

/** What another program of this user has found out. */
std::string hear(const std::string& role)
{
    DeleteFileW(note().c_str());
    const auto code = another(role, 75'000);
    return readAll(note()).value_or(code ? std::format("nothing, code {}", *code) : "nothing in time");
}

/** In the other program: which rights to the lab's processes does Windows give it? */
int askForRights(const std::vector<std::string>&)
{
    struct Right { const char* name; DWORD value; };
    static constexpr Right rights[] {
        { "read memory", PROCESS_VM_READ }, { "write memory", PROCESS_VM_WRITE | PROCESS_VM_OPERATION }, { "start a thread", PROCESS_CREATE_THREAD },
        { "copy handles", PROCESS_DUP_HANDLE }, { "change the rights", WRITE_DAC }, { "own it", WRITE_OWNER }, { "end it", PROCESS_TERMINATE },
    };
    std::string text;
    for (const DWORD process : labProcesses())
    {
        if (process == GetCurrentProcessId()) { continue; }
        text += std::to_string(process) + ":";
        for (const Right& right : rights)
        {
            const HANDLE handle = OpenProcess(right.value, FALSE, process);
            if (handle) { CloseHandle(handle); text += std::string(" ") + right.name + ","; }
        }
        text += "\n";
    }
    writeAll(note(), text);
    return 0;
}

/** Prints what the others may do with each process. Whether they get into the memory of this one, and into that of Edge's. */
std::pair<bool, bool> whoGetsIn(const Browser& browser, const char* when)
{
    std::map<std::string, std::string> kinds { { std::to_string(GetCurrentProcessId()), "the program" } };
    static constexpr const char* names[] { "Edge's browser process", "Edge's page process", "Edge's utility process", "Edge's sandbox helper",
                                           "Edge's graphics process" };
    ComPtr<ICoreWebView2ProcessInfoCollection> processes;
    UINT count = 0;
    if (browser.environment() && SUCCEEDED(browser.environment()->GetProcessInfos(processes.put()))) { processes->get_Count(&count); }
    for (UINT n = 0; n < count; ++n)
    {
        ComPtr<ICoreWebView2ProcessInfo> info;
        INT32 id = 0;
        COREWEBVIEW2_PROCESS_KIND kind {};
        if (FAILED(processes->GetValueAtIndex(n, info.put())) || FAILED(info->get_ProcessId(&id)) || FAILED(info->get_Kind(&kind))) { continue; }
        const auto at = static_cast<std::size_t>(kind);
        kinds[std::to_string(id)] = at < std::size(names) ? names[at] : "another process of Edge";
    }
    std::pair<bool, bool> isOpen { false, false };
    std::istringstream lines(hear("others"));
    for (std::string line; std::getline(lines, line);)
    {
        const std::string process = line.substr(0, line.find(':'));
        const bool isOurs = process == std::to_string(GetCurrentProcessId());
        const std::string may = line.size() > process.size() + 1 ? line.substr(process.size() + 1) : " nothing";
        const std::string kind = kinds.contains(process) ? kinds[process] : "a process that Edge does not list";
        answer(std::format("{}: another program at {} may", when, kind), may.substr(1));
        (isOurs ? isOpen.first : isOpen.second) |= may.find("read memory") != may.npos;
    }
    return isOpen;
}

// ------------------------------------------------------------------------------------------------ A: the rights to our process

void whoReadsUs()
{
    onlyAsOrdinaryUser();
    const Server server;
    {
        Browser browser(fresh(L"open"));
        const auto page = browser.open(L"app");
        const auto isOpen = whoGetsIn(browser, "as it is");
        control("as it is, another program gets into the memory of ours", isOpen.first);
        control("and into that of a process of Edge", isOpen.second);
    }
    // The system and administrators: everything. The user's programs: see that it runs, wait for it, end it. The owner may not change that.
    const Rights strict(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x101001;;;" + userSid() + L")(A;;RC;;;OW)");
    constexpr SECURITY_INFORMATION What = DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION;
    const bool isSet = strict.all() && SetKernelObjectSecurity(GetCurrentProcess(), What, strict.all());
    const std::string marker = newMarker();
    Browser browser(fresh(L"strict"));
    const auto page = browser.open(L"app");
    const std::string said = page->visit(server.address(plant(marker)));
    const auto second = browser.open(L"other");
    const std::string saidToo = second->visit(server.address(plant(newMarker())));
    const auto isOpen = whoGetsIn(browser, "with a strict list");
    decides("a strict list keeps the others out of our memory", isSet && !isOpen.first, std::format("set: {}", yes(isSet)));
    // A long answer does not come the same way as a short one: it may need a piece of memory that both sides share.
    const std::size_t letters = page->script("'x'.repeat(8000000)").size();
    const Back back(page->visit(server.address("/look")), marker);
    decides("Edge works with us all the same", back.hasAll(LastingStores) && saidToo.find("planted") != saidToo.npos && letters > 8'000'000,
            std::format("{}, {}, second profile {}, a long answer has {} letters", said, back.words, saidToo, letters));
}

// ---------------------------------------------------------------------------------------------------- D: the folder for us alone

std::wstring shared() { return home() + L"\\shared"; }

/** In another program: opens the lab's data folder as well, and asks for the cookies. */
int guest(const std::vector<std::string>& words)
{
    const Server server;
    Browser browser(shared(), { .isExclusive = !words.empty() && words[0] == "exclusive" });
    const auto page = browser.open(L"app");
    if (!*page) { writeAll(note(), "refused, " + hex(page->error)); return 0; }
    // Cookies are for a host and not for a port, so its own server gets those of the other one.
    const std::string said = page->visit(server.address("/look"));
    const bool hasIt = said.find("-cookie;") != said.npos || said.find("-cookie ") != said.npos;
    writeAll(note(), hasIt ? "has the cookie" : "has a page, but not the cookie: " + said);
    return 0;
}

/** In another program: opens the data folder for itself alone, and is gone without a goodbye. */
int hold(const std::vector<std::string>&)
{
    const Server server;
    Browser browser(shared(), { .isExclusive = true });
    const auto page = browser.open(L"app");
    if (page->visit(server.address("/look")).find("seen") != std::string::npos) { TerminateProcess(GetCurrentProcess(), 77); }
    return 1;
}

/** Until there is a page, as at a start of the app. */
void startAgain(const std::string& when)
{
    const double from = now();
    std::string first;
    for (int tries = 1; tries <= 40 && now() - from < 40'000; ++tries)
    {
        Browser browser(shared(), { .isExclusive = true });
        const auto page = browser.open(L"app");
        if (*page)
        {
            decides(when + ": there is a page at the first try", tries == 1,
                    std::format("{:.0f} ms, {} tries{}", now() - from, tries, first.empty() ? "" : ", the first one said " + first));
            page->close();
            return;
        }
        if (first.empty()) { first = hex(page->error); }
        pause(250);
    }
    decides(when + ": there is a page", false, "never, " + first);
}

void whoOpensTheFolder()
{
    onlyAsOrdinaryUser();
    const Server server;
    for (const bool isExclusive : { false, true })
    {
        fresh(L"shared");
        Browser browser(shared(), { .isExclusive = isExclusive });
        const auto page = browser.open(L"app");
        const std::string said = page->visit(server.address(plant(newMarker())));
        const std::string same = hear(isExclusive ? "guest exclusive" : "guest shared");
        if (!isExclusive)
        {
            control("without the setting, another program with the same folder gets the cookie", same == "has the cookie", same);
            continue;
        }
        const std::string other = hear("guest shared");
        decides("the page works with ExclusiveUserDataFolderAccess", said.find("planted") != said.npos, said);
        decides("another program is refused then", same.starts_with("refused") && other.starts_with("refused"),
                std::format("with the setting: {}; without it: {}", same, other));
        const auto second = browser.open(L"other");
        const std::string saidToo = second->visit(server.address(plant(newMarker())));
        decides("and our own second profile is not", saidToo.find("planted") != saidToo.npos, saidToo);
    }
    startAgain("the next start");
    const auto code = another("hold");
    control("a program with this folder was ended hard", code == 77, code ? std::to_string(*code) : "not in time");
    startAgain("the start after a crash");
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

/** What Edge asked us about a page. */
struct Heard
{
    std::string kinds; ///< Of permissions.
    int passwords = 0;
};

/** Answers as the app would, and writes down what was asked. */
void listen(const Page& page, Heard& heard, COREWEBVIEW2_PERMISSION_STATE state)
{
    EventRegistrationToken token {};
    const auto permission = makeCallback<ICoreWebView2PermissionRequestedEventHandler>(page.scope,
        [&heard, state](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args)
        {
            COREWEBVIEW2_PERMISSION_KIND kind {};
            args->get_PermissionKind(&kind);
            args->put_State(state);
            if (kind == COREWEBVIEW2_PERMISSION_KIND_LOCAL_NETWORK) { heard.kinds += " LOCAL_NETWORK"; }
            else if (kind == COREWEBVIEW2_PERMISSION_KIND_LOOPBACK_NETWORK) { heard.kinds += " LOOPBACK_NETWORK"; }
            else { heard.kinds += std::format(" kind {}", static_cast<int>(kind)); }
        });
    const auto password = makeCallback<ICoreWebView2BasicAuthenticationRequestedEventHandler>(page.scope,
        [&heard](ICoreWebView2*, ICoreWebView2BasicAuthenticationRequestedEventArgs* args)
        {
            ++heard.passwords;
            args->put_Cancel(TRUE);
        });
    if (!page.core) { return; }
    page.core->add_PermissionRequested(permission.get(), &token);
    if (const auto newer = page.core.as<ICoreWebView2_10>()) { newer->add_BasicAuthenticationRequested(password.get(), &token); }
}

void whoAsksThisComputer()
{
    std::atomic<int> arrived = 0;
    const Server inside([&](const std::string&, const std::string&) -> std::optional<Reply>
    {
        ++arrived;
        return Reply { "hello", "Content-Type: text/plain\r\nAccess-Control-Allow-Origin: *\r\nCache-Control: no-store\r\n" };
    });
    const Server outside([&](const std::string&, const std::string&) -> std::optional<Reply>
    {
        return Reply { "<!doctype html><title>asks</title><script>fetch('" + inside.address("/", "127.0.0.1")
                       + "').then((r) => r.text()).then((t) => { window.done = 'read ' + t; }, (e) => { window.done = 'refused ' + e; });</script>" };
    });
    struct Way { std::string words; bool isOutside; bool isAllowed; };
    const Way ways[] = {
        { "a page of this computer", false, false },
        { "a page from outside, refused", true, false },
        { "a page from outside, allowed", true, true },
    };
    for (const Way& way : ways)
    {
        const std::string fromOutside = std::format("--ip-address-space-overrides=127.0.0.1:{}=public", outside.port());
        Browser browser(fresh(L"network"), { .switches = way.isOutside ? fromOutside : "" });
        const auto page = browser.open(L"app");
        Heard heard;
        listen(*page, heard, way.isAllowed ? COREWEBVIEW2_PERMISSION_STATE_ALLOW : COREWEBVIEW2_PERMISSION_STATE_DENY);
        arrived = 0;
        const std::string said = page->visit(outside.address("/", "127.0.0.1"));
        const bool hasRead = said.find("read hello") != said.npos;
        const std::string seen = std::format("the page says {}, we were asked for{}, {} questions arrived", said,
                                             heard.kinds.empty() ? " nothing" : heard.kinds, arrived.load());
        if (!way.isOutside) { control(way.words + " gets its answer, and nobody is asked", hasRead && heard.kinds.empty(), seen); }
        else { decides(way.words + ": Edge asks us, and our answer counts", !heard.kinds.empty() && hasRead == way.isAllowed, seen); }
        page->close(); // Before `heard` is gone.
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
    for (const bool isStopped : { false, true })
    {
        const std::string map = std::format("--host-resolver-rules=\"MAP {} 127.0.0.1\"", InTheCompany::Host);
        Browser browser(fresh(L"company"), { .switches = map + (isStopped ? " --auth-server-allowlist=comms-hub.invalid" : "") });
        const auto page = browser.open(L"app");
        Heard heard;
        listen(*page, heard, COREWEBVIEW2_PERMISSION_STATE_DENY);
        const std::string when = isStopped ? "with the switch" : "as the app is";
        for (const char* const way : { "basic", "ntlm", "negotiate" })
        {
            began = 0;
            heard.passwords = 0;
            const std::string said = page->visit(address + way);
            const std::string seen = std::format("began {} times, we were asked for a password {} times, the page says {}", began.load(),
                                                 heard.passwords, said);
            if (way == std::string_view("basic")) { control(when + ": a question for a password reaches us", heard.passwords > 0 && began == 0, seen); }
            else { decides(std::format("{}: Edge does not begin a sign-in with {} by itself", when, way), began == 0, seen); }
        }
        page->close();
    }
}

} // namespace

int main(int count, char** values)
{
    return run(count, values, 8,
               { { 'A', 120, true, whoReadsUs },
                 { 'D', 240, true, whoOpensTheFolder },
                 { 'E', 20, false, whoWritesPolicies },
                 { 'L', 120, true, whoAsksThisComputer },
                 { 'N', 200, true, whoSignsInByItself } },
               { { "others", askForRights }, { "guest", guest }, { "hold", hold } });
}
