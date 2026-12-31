/**
 * @file disk_lab.cpp
 * @brief Asks a real Windows and the real Edge WebView2 what lies on the disk of an app like Comms Hub, who can read it, and whether a
 *        profile can be one encrypted file while its app sleeps. Nothing in it is a test of the app: the log is the result.
 *
 * Who asks, for how long, how to read the lines, and why this program can look at nothing but what it has made itself: see Lab.h.
 *
 * QUESTIONS (disk_lab.exe [letters]; without letters all of them but H, M and Z, in about 15 minutes). What puts away and gets back here is
 * the program's own class, src/vault/SealedProfile.h, with a key that the lab has made up.
 *  W  What lies where. Which stores of a page can be read as text in the files, while it is open and after it was closed? Which key does
 *     Edge use for cookies: the one that every program of the user can use ("encrypted_key", v10), or one for Edge alone
 *     ("app_bound_encrypted_key", v20)? And what is in "Code Cache", which the app would leave unencrypted?
 *     Decides only words: what the README says.
 *  O  When is a profile free, if its browser goes on for another app? And can the file system be asked who has a file open? To open the file
 *     instead would keep Edge out if it came at that very moment.
 *     Decides whether a profile can be put away at all while Edge runs for others.
 *  S  Put away. The profile becomes one encrypted file, the folder is gone, and all comes back before the next page. With the browser ended,
 *     and with one that goes on for another app.
 *     Decides everything. "goes on" fails, "browser ended" does not: put away only when Comms Hub quits. Both fail: never.
 *     And when the PC goes off before Windows has written the files that nobody waited for: what Edge would find then is made by hand, zeros
 *     instead of the contents. The next start has to repair that, and may not take what Edge itself has done for such a file.
 *  H  A full PC. The way to see that nobody has a profile any more took a tenth of a second on GitHub's machine, and fifteen seconds on a
 *     PC with 500 programs and 230,000 handles. What makes such a question slow: handles, handles of files, views of files, or programs?
 *     Each is added alone. Then all of them, and the profiles are put away as at "Quit". What does the renaming cost there, which Windows
 *     refuses as long as anybody has a file below open?
 *     Decides how the program asks, and whether "Quit" can keep its word. The time may jump with one of them, or only grow: then "on a PC with
 *     500 programs" says what that makes there. Far below 40 ms, and neither handles nor programs were all that made it slow.
 *  M  Is the renaming right, then? Is it refused as long as anybody can read or write a file below, though he shares it with everybody? What
 *     if he has only the attributes of one, or a folder ("folder"), or has one in memory and its handle closed, and writes there ("view")?
 *     And is anybody refused a file because the renaming was tried? What still lies in ".rest" was encrypted and can be read all the same.
 *     Decides whether the renaming can take the place of the question. Read "opening them says something else" of question O with it: if the
 *     question knows of files that are only mapped, that number is how many of those Edge has.
 *  T  What getting back costs, by the size and the number of the files, with 1, 4, 8 and 16 threads, and with nothing, what lasts, or
 *     everything taken to the disk before the folder is used. What the app does is asked three times: "back within". The parts of the time are
 *     of all threads together. Whether the virus scanner was on is in the log of the workflow.
 *     Decides SealedProfile::Way, and whether waking stays below a second. What does not is put away at "Quit" only.
 *  P  When does Windows write by itself what nobody has flushed? And can a file be handed to the disk without waiting for the disk?
 *     Decides SealedProfile::SettleMs, which has to be far longer. No to the second: every file waits, and T shows what for.
 *  X  What a crash does to it. This program is ended at every single step of putting away and of getting back. And what a file does that
 *     somebody else has open, and an encrypted file that somebody has changed.
 *  Y  What the order has to stand: an older Comms Hub was used in between, Edge writes once more, Edge makes the folder anew.
 *     X and Y must lose nothing, or nothing is put away until that is repaired.
 *  C  After a crash. Which profiles does the next browser open by itself, what does it do with one that is not there, and which change to its
 *     list of them keeps it from that?
 *  N  The next browser after one that was ended by force: does the program's own remedy keep it from opening what the last one had open, also
 *     when the last one had it open for two seconds only? See src/engine/common/LastOpened.h.
 *  R  Rights. Who else may read a new folder in %LOCALAPPDATA%, and one in the root of the disk? Does Edge work in a folder that is for this
 *     user and the system only? Decides whether the app sets such rights itself.
 *  K  Can another program of the user open what CryptProtectData gave this one? We expect that it can, and the README says so.
 *  D  Dumps. A page crashes, and then a program that shows pages, with and without WerSetFlags(NOHEAP). Is there a dump, and what of the
 *     page is in it? Decides whether the app has to delete Edge's dumps at its start.
 *  Z  No question. Makes the PC as full as for H, says "FULL" and keeps it like that for nine minutes or until somebody ends it: company for
 *     the self-test of the program.
 *
 * WHAT A CONTROL MEANS
 *  - W: the search has to find a plain file and a wide one, and the names of cookies, which are never encrypted. Else "nothing" means nothing.
 *  - S: with nothing put back everything must be lost, or Edge had kept it somewhere else. And with nothing repaired something must be.
 *  - H: the PC has to be as full as it was meant to be, or its figures are those of an empty one.
 *  - M: whoever opens a file for himself alone has to be in somebody's way, or the lab would not notice it of the renaming either.
 *  - P: what nobody has flushed has to wait in the memory of Windows at first, or it was asked for the wrong number.
 *  - X: the wrong order ("deleted before it was decided") must lose something, or the lab would not notice a loss.
 */
#include "Lab.h"

#include "engine/common/LastOpened.h"
#include "vault/Dpapi.h"
#include "vault/ProfileStore.h"
#include "vault/SealedProfile.h"
#include "vault/SealedProfiles.h"

#include <bcrypt.h>
#include <psapi.h>
#include <wincrypt.h>

#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>

#include <atomic>
#include <charconv>
#include <filesystem>

using namespace lab;
using hub::SealedProfile;
using Outcome = SealedProfile::Outcome;
using Step = SealedProfile::Step;
using Flush = SealedProfile::Flush;

namespace
{

constexpr double FreeMs = 20'000;    ///< The longest wait until Edge lets go of a profile.
constexpr double CostMs = 200'000;   ///< No new measurement after this.
constexpr double WrittenMs = 60'000; ///< Until Windows has written what nobody has flushed.
constexpr double FullMs = 540'000;   ///< For the self-test in a full PC.

// ------------------------------------------------------------------------------------------------------------ looking at files

struct Scan
{
    std::map<std::string, std::set<std::string>> found; ///< Which stores, and in which files.
    int files = 0;
    std::vector<std::string> closed;                    ///< Files that this program could not read.

    std::string words() const
    {
        std::string text;
        for (const auto& [store, names] : found)
        {
            text += std::format("{}{} in {}", text.empty() ? "" : "; ", store, *names.begin());
            if (names.size() > 1) { text += std::format(" and {} more", names.size() - 1); }
        }
        text = std::format("{}, {} files searched", text.empty() ? "nothing" : text, files);
        if (!closed.empty()) { text += std::format(", {} not readable, such as {}", closed.size(), closed.front()); }
        return text;
    }
};

/** What any other program of this user would find that looks through the files for a text it knows. */
Scan scan(const std::wstring& folder, const std::string& marker, std::wstring_view ending = {})
{
    Scan result;
    const std::string start = marker + "-";
    for (const std::wstring& name : filesIn(folder))
    {
        if (!name.ends_with(ending)) { continue; }
        ++result.files;
        const auto text = readAll(folder + L"\\" + name);
        if (!text) { result.closed.push_back(narrow(name)); continue; }
        const auto look = [&](const std::string& in)
        {
            for (std::size_t at = in.find(start); at != in.npos; at = in.find(start, at + 1))
            {
                const std::size_t from = at + start.size();
                std::size_t end = from;
                while (end < in.size() && in[end] >= 'a' && in[end] <= 'z') { ++end; }
                result.found[in.substr(from, end - from)].insert(narrow(name));
            }
        };
        look(*text);
        // Two bytes for each letter, at even and at odd places.
        for (const std::size_t first : { std::size_t { 0 }, std::size_t { 1 } })
        {
            std::string every;
            for (std::size_t at = first; at + 1 < text->size(); at += 2) { every += (*text)[at + 1] == '\0' ? (*text)[at] : '\1'; }
            look(every);
        }
    }
    return result;
}

/** To open a file for oneself is refused as long as anybody has it. But whoever comes at that very moment is refused as well. */
bool isTakenByOpening(const std::wstring& path)
{
    const File file(path, GENERIC_READ, 0, OPEN_EXISTING);
    return !file && file.error() == ERROR_SHARING_VIOLATION;
}

/** The files of a folder that somebody has open. */
std::vector<std::string> held(const std::wstring& folder)
{
    std::vector<std::string> names;
    for (const std::wstring& name : filesIn(folder))
    {
        if (hub::disk::isTaken(folder + L"\\" + name)) { names.push_back(narrow(name)); }
    }
    return names;
}

/** How long until nobody has any file of it open. */
std::optional<double> waitUntilFree(const std::wstring& folder, std::string* last = nullptr)
{
    const double from = now();
    const bool isFree = waitFor([&]
    {
        pause(100);
        const auto names = held(folder);
        if (!names.empty() && last) { *last = names.back(); }
        return names.empty();
    }, FreeMs);
    return isFree ? std::optional(now() - from) : std::nullopt;
}

// ------------------------------------------------------------------------------------------------------ W: what lies where

/** Edge keeps a compiled script only if the script is not small and was used more than once. */
std::optional<Reply> scripts(const std::string& path, const std::string&)
{
    if (!path.starts_with("/script")) { return std::nullopt; }
    const auto at = path.find("m=") + 2;
    const std::string marker = path.substr(at, path.find_first_of("&-", at) - at);
    if (path.starts_with("/scripts"))
    {
        return Reply { "<!doctype html><title>scripts</title><script src='/script.js?m=" + marker + "-scriptaddress-'></script>" };
    }
    std::string code = "window.kept = '" + marker + "-scripttext';\n";
    for (int n = 0; n < 200; ++n) { code += std::format("window.f{0} = (a) => a + {0};\n", n); }
    return Reply { code + "window.done = 'used ' + f7(1);", "Content-Type: text/javascript\r\nCache-Control: max-age=86400\r\n" };
}

void whatLiesWhere()
{
    const Server server(scripts);
    const std::wstring folder = fresh(L"where");
    const std::string marker = newMarker();
    const std::string plain = marker + "-control";
    const std::wstring twoBytes = widen(marker + "-controlwide");
    writeAll(folder + L"\\plain.txt", plain);
    writeAll(folder + L"\\wide.txt", { reinterpret_cast<const char*>(twoBytes.data()), twoBytes.size() * sizeof(wchar_t) });

    Browser browser(folder);
    say("Edge " + browser.version());
    auto page = browser.open(L"app");
    const std::string said = page->visit(server.address(plant(marker)));
    control("the page has planted everything", said.find("planted") != said.npos, said);
    pause(3'000);
    answer("readable while the page is open", scan(folder, marker).words());
    const Back back(page->visit(server.address("/look")), marker);
    control("the open page finds all of it", back.hasAll(LastingStores) && back.hasAll(PassingStores), back.words);
    std::string used;
    for (int round = 0; round < 4; ++round) { used = page->visit(server.address("/scripts?m=" + marker)); pause(500); }
    const std::wstring profile = page->folder();
    page->close();
    answer("the browser has ended after", took(browser.end()));

    const Scan after = scan(folder, marker);
    answer("readable after the browser has ended", after.words());
    control("the search finds a plain file, and one with two bytes for each letter",
            after.found.contains("control") && after.found.contains("controlwide"));
    control("the search looks at the file of the cookies: their names are plain", after.found.contains("cookiename"));
    control("a marker that nobody planted is not found", scan(folder, newMarker()).found.empty());
    const Scan code = scan(profile + L"\\Code Cache", marker);
    answer("readable in Code Cache", code.words() + ", the script said " + used);

    // Which kind of key. Only its name and the first letters of the values, which say who made them.
    const std::string state = readAll(folder + L"\\EBWebView\\Local State").value_or("");
    answer("a key for every program of the user (encrypted_key)", yes(state.find("\"encrypted_key\"") != state.npos));
    answer("a key for Edge alone (app_bound_encrypted_key)", yes(state.find("\"app_bound_encrypted_key\"") != state.npos));
    const std::string cookies = readAll(profile + L"\\Network\\Cookies").value_or("");
    std::string kinds;
    for (const char* const kind : { "v10", "v11", "v20" }) { if (cookies.find(kind) != cookies.npos) { kinds += std::string(" ") + kind; } }
    answer("signs before the values of the cookies", kinds.empty() ? "none that we know" : kinds);
}

// ------------------------------------------------------------------------------------------------- O and S: with Edge about

void whoHasItOpen()
{
    const Server server;
    const std::wstring folder = fresh(L"open");
    Browser browser(folder);
    const auto other = browser.open(L"other"); // So that the browser goes on.
    other->visit(server.address(plant(newMarker())));
    int freed = 0;
    std::size_t takenAgain = 0;
    std::string story;
    for (int round = 1; round <= 3; ++round)
    {
        auto page = browser.open(L"app");
        page->visit(server.address(plant(newMarker())));
        const std::wstring profile = page->folder();
        if (round == 1)
        {
            const auto open = held(profile);
            control("the file of the cookies is open while its page is", std::ranges::find(open, "Network\\Cookies") != open.end(),
                    std::format("{} files are", open.size()));
            int asking = 0;
            int differ = 0;
            for (const std::wstring& name : filesIn(profile))
            {
                const std::wstring path = profile + L"\\" + name;
                asking += hub::disk::isTaken(path) ? 1 : 0;
                // Edge goes on working and may open or close one between the two questions. Then they agree the next time.
                const bool agrees = waitFor([&] { return hub::disk::isTaken(path) == isTakenByOpening(path); }, 1'000);
                differ += agrees ? 0 : 1;
            }
            decides("who has a file open can be asked without opening it", asking > 0 && differ == 0,
                    std::format("{} files are open, and opening them says something else for {}", asking, differ));
        }
        page->close();
        std::string last;
        const auto free = waitUntilFree(profile, &last);
        pause(3'000);
        const auto again = held(profile); // Is Edge really done with it, or does it come back?
        freed += free ? 1 : 0;
        takenAgain += again.size();
        story += std::format("{}{}, the last was {}", story.empty() ? "" : "; ", took(free), last.empty() ? "none" : last);
    }
    decides("the whole profile is free soon after its page was closed, though the browser goes on", freed == 3,
            std::format("{} of 3 rounds: {}", freed, story));
    decides("and Edge does not come back to it", takenAgain == 0, std::format("{} files taken again after three seconds", takenAgain));
}

/** What the app puts away, with a key that the lab has made up. */
SealedProfile sealedProfile(const std::wstring& folder, const std::wstring& beside)
{
    hub::MasterKeys keys(1);
    keys[0].id = 1;
    std::memset(keys[0].key.data(), 7, hub::SecretKey::Bytes);
    return SealedProfile({ QString::fromStdWString(folder), QString::fromStdWString(beside) }, std::move(keys));
}

std::string told(const SealedProfile::Result& result)
{
    static constexpr const char* Names[] { "done", "not now", "stopped", "no room", "damaged", "no key", "failed", "too large" };
    return Names[static_cast<int>(result.outcome)] + (result.why.isEmpty() ? "" : ", " + result.why.toStdString());
}

/** Windows writes the time of a folder into the list of the folder above only later. Chromium looks at it, so an old one may not be put back. */
std::string oldTimes(const std::wstring& folder)
{
    std::map<std::wstring, hub::disk::Time> exact;
    std::vector<hub::disk::Entry> found;
    const int error = hub::disk::list(folder, found);
    for (const hub::disk::Entry& entry : found) { exact[entry.name.native()] = entry.changed; }
    int folders = 0;
    int old = 0;
    for (const Entry& entry : list(folder))
    {
        const auto listed = static_cast<hub::disk::Time>((std::uint64_t { entry.changed.dwHighDateTime } << 32) | entry.changed.dwLowDateTime);
        folders += entry.isFolder ? 1 : 0;
        old += entry.isFolder && exact[entry.name] != listed ? 1 : 0;
    }
    return std::format("{} of {}, error {}", old, folders, error);
}

/** As a PC leaves them that went off before Windows had written them: names, times and lengths are there, and the rest is zeros. */
int zeroWhatNobodyFlushed(const std::wstring& folder)
{
    int hurt = 0;
    for (const Entry& entry : list(folder))
    {
        if (entry.isFolder || SealedProfile::isCode(entry.name) || !SealedProfile::isWrittenOnce(entry.name)) { continue; }
        const std::wstring path = folder + L"\\" + entry.name;
        const auto size = readAll(path).value_or("").size();
        writeAll(path, std::string(size, '\0'));
        SetFileTime(File(path, FILE_WRITE_ATTRIBUTES, 0, OPEN_EXISTING).get(), nullptr, nullptr, &entry.changed);
        ++hurt;
    }
    return hurt;
}

void putAway()
{
    const Server server;
    enum class Then { Restore, Nothing, Change, PowerOff, PowerOffUnnoticed };
    struct Way { const char* words; bool goesOn; Then then; };
    static constexpr Way ways[] {
        { "browser ended", false, Then::Restore },
        { "browser goes on with another app", true, Then::Restore },
        { "browser goes on with another app, once more", true, Then::Restore },
        { "nothing is put back", true, Then::Nothing },
        { "one byte was changed", true, Then::Change },
        { "the PC goes off before Windows has written all of it", false, Then::PowerOff },
        { "the same, and nobody notices", false, Then::PowerOffUnnoticed },
    };
    for (const Way& way : ways)
    {
        const std::wstring folder = fresh(L"seal");
        const std::string marker = newMarker();
        auto browser = std::make_unique<Browser>(folder);
        std::unique_ptr<Page> other;
        if (way.goesOn)
        {
            other = browser->open(L"other");
            other->visit(server.address(plant(newMarker())));
        }
        auto page = browser->open(L"app");
        page->visit(server.address(plant(marker)));
        const std::wstring profile = page->folder();
        pause(1'000);
        page->close();
        if (!way.goesOn) { browser.reset(); }
        const auto free = waitUntilFree(profile);
        const bool wasThere = !scan(profile, marker).found.empty();
        if (way.then == Then::Restore) { answer(std::format("{}: folders that are listed with an old time", way.words), oldTimes(profile)); }

        SealedProfile store = sealedProfile(profile, folder + L"\\app");
        const std::wstring box = folder + L"\\app.sealed";
        double from = now();
        const auto away = store.putAway();
        const double awayMs = now() - from;
        const bool isLeft = store.clearAway();
        for (int round = 0; round < 50 && store.clearAway(); ++round) { pause(100); }
        const bool isAway = away.outcome == Outcome::Done;
        const Scan hidden = scan(folder, marker);
        const bool isPlain = way.then == Then::Restore || way.then == Then::Nothing;
        control(std::format("{}: there was something to find before", way.words), wasThere);
        if (way.then == Then::Restore)
        {
            decides(std::format("{}: put away, and nothing can be found any more", way.words), isAway && hidden.found.empty(),
                    std::format("free after {}, {} in {:.0f} ms, something deleted later: {}, readable then: {}", took(free), told(away), awayMs,
                                yes(isLeft), hidden.words()));
        }
        if (way.goesOn && isPlain)
        {
            pause(12'000);
            const auto anew = filesIn(profile);
            decides(std::format("{}: Edge makes no cookie file anew while the profile is away", way.words), store.isSealed(),
                    anew.empty() ? "nothing" : std::format("{} files, such as {}", anew.size(), narrow(anew.front())));
        }
        if (way.then == Then::Change)
        {
            std::string text = readAll(box).value_or("?");
            text[text.size() / 2] ^= 1;
            writeAll(box, text);
            const auto refused = store.getBack();
            control("a changed file is refused, and leaves nothing half written",
                    isAway && refused.outcome == Outcome::Damaged && scan(folder, marker).found.empty(), told(refused));
            continue;
        }
        const auto back = way.then == Then::Nothing ? SealedProfile::Result {} : store.getBack();
        const auto cost = store.cost();
        std::string seen = std::format("{} in {:.0f} ms, {} files", told(back), cost.all, cost.files);
        bool isRepaired = true;
        if (way.then == Then::PowerOff || way.then == Then::PowerOffUnnoticed)
        {
            const int hurt = zeroWhatNobodyFlushed(profile);
            // As settle() does it, which wants to see the cookie of a real Comms Hub in there first.
            if (way.then == Then::PowerOffUnnoticed) { DeleteFileW((folder + L"\\app.open").c_str()); }
            SealedProfile next = sealedProfile(profile, folder + L"\\app"); // Of the next start.
            next.tidy();
            from = now();
            isRepaired = next.getBack().outcome == Outcome::Done && next.cost().repaired == hurt && hurt > 0;
            seen += std::format(", {} files without contents, {} repaired in {:.0f} ms", hurt, next.cost().repaired, now() - from);
        }
        if (!browser) { browser = std::make_unique<Browser>(folder); }
        from = now();
        page = browser->open(L"app");
        const double opened = now() - from;
        const Back found(page->visit(server.address("/look")), marker);
        seen += std::format(", page after {:.0f} ms, {}", opened, found.words);
        page->close();
        switch (way.then)
        {
        case Then::Nothing: control("with nothing put back everything is lost", found.found.empty(), found.words); break;
        case Then::PowerOffUnnoticed: control("files without contents lose something", !found.hasAll(LastingStores), seen); break;
        default: decides(std::format("{}: every store that lasts is back", way.words), back.outcome == Outcome::Done && isRepaired
                         && found.hasAll(LastingStores), seen);
        }
        if (way.then == Then::Restore)
        {
            // The app was ended before settle(). Is what Edge has done taken for files that Windows had not written?
            waitUntilFree(profile);
            SealedProfile next = sealedProfile(profile, folder + L"\\app");
            const bool isAsked = next.needsGettingBack();
            const auto again = next.getBack();
            page = browser->open(L"app");
            const Back still(page->visit(server.address("/look")), marker);
            page->close();
            decides(std::format("{}: what Edge has changed since is left alone at the next start", way.words),
                    isAsked && again.outcome == Outcome::Done && next.cost().repaired == 0 && still.hasAll(LastingStores),
                    std::format("{}, {} files written again, {}", told(again), next.cost().repaired, still.words));
        }
        other.reset();
    }
}

// ------------------------------------------------------------------------------------------- C: what Edge does after a crash

/** What `Local State` has under this name, up to the end of the value. */
std::string fromState(const std::wstring& folder, const std::string& name, char end)
{
    const std::string state = readAll(folder + L"\\EBWebView\\Local State").value_or("");
    const auto from = state.find('"' + name + "\":");
    return from == state.npos ? "nothing" : state.substr(from, state.find(end, from + name.size() + 4) + 1 - from);
}

std::string activeIn(const std::wstring& folder)
{
    return fromState(folder, "last_active_profiles", ']') + ", " + fromState(folder, "last_used", '"');
}

bool replaceInState(const std::wstring& folder, const std::string& name, char end, const std::string& value)
{
    const std::string old = fromState(folder, name, end);
    std::string state = readAll(folder + L"\\EBWebView\\Local State").value_or("");
    const auto at = state.find(old);
    if (at == state.npos) { return false; }
    state.replace(at, old.size(), '"' + name + "\":" + value);
    return writeAll(folder + L"\\EBWebView\\Local State", state);
}

std::string words(const std::vector<std::string>& names)
{
    std::string text = std::format("{} files", names.size());
    for (std::size_t n = 0; n < names.size() && n < 6; ++n) { text += (n == 0 ? ": " : ", ") + names[n]; }
    return text;
}

void whatACrashOpens()
{
    static const How how { .isExclusive = true };
    const Server server;
    const std::string marker = newMarker();
    const std::wstring crashed = fresh(L"crashed");
    std::wstring name;
    {
        Browser browser(crashed, how);
        const auto other = browser.open(L"other");
        const auto app = browser.open(L"app");
        other->visit(server.address(plant(newMarker())));
        app->visit(server.address(plant(marker)));
        const std::wstring profile = app->folder();
        name = profile.substr(profile.rfind(L'\\') + 1);
        // Has Edge write its cookies now.
        app->core->CallDevToolsProtocolMethod(L"Storage.clearDataForOrigin", L"{\"origin\":\"https://nothing.invalid\",\"storageTypes\":\"cookies\"}", nullptr);
        pause(15'000);                                      // "Local State" is written ten seconds after a change.
        answer("the list while both are open", activeIn(crashed));
        browser.crash();
        pause(1'000);
    }
    control("the profile has its cookies after the crash", exists(crashed + L"\\EBWebView\\" + name + L"\\Network\\Cookies"), narrow(name));

    enum class State { AsItIs, Emptied, EmptiedAndUnused };
    struct Way { const char* words; bool isAway; State state; const char* switches; };
    static constexpr Way ways[] {
        { "it is in the clear", false, State::AsItIs, "" },
        { "it is in the clear, list emptied", false, State::Emptied, "" },
        { "it is away", true, State::AsItIs, "" },
        { "it is away, no startup window", true, State::AsItIs, "--no-startup-window" },
        { "it is away, list emptied", true, State::Emptied, "" },
        { "it is away, list emptied and none was the last", true, State::EmptiedAndUnused, "" },
    };
    for (const Way& way : ways)
    {
        const std::wstring folder = fresh(L"next");
        std::error_code error;
        std::filesystem::copy(crashed, folder, std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, error);
        const std::wstring profile = folder + L"\\EBWebView\\" + name;
        const std::wstring kept = folder + L"\\kept";
        const bool isReady = !error && (!way.isAway || MoveFileExW(longPath(profile).c_str(), longPath(kept).c_str(), 0))
            && (way.state == State::AsItIs || replaceInState(folder, "last_active_profiles", ']', "[]"))
            && (way.state != State::EmptiedAndUnused || replaceInState(folder, "last_used", '"', "\"\""));
        control(std::format("{}: made ready", way.words), isReady, error.message());

        Browser browser(folder, { .switches = way.switches, .isExclusive = true });
        const double from = now();
        const auto other = browser.open(L"other");
        std::string story = std::format("the other page after {:.0f} ms", now() - from);
        const auto since = [&](const char* what, bool& known, bool is)
        {
            if (known == is) { return; }
            known = is;
            story += std::format(", {}{} at {:.0f}", is ? "" : "no longer ", what, now() - from);
        };
        bool isFolder = !way.isAway;
        bool isCookies = !way.isAway;
        bool isTaken = false;
        bool isHeld = false;
        waitFor([&]
        {
            since("folder", isFolder, exists(profile));
            since("cookie file", isCookies, exists(profile + L"\\Network\\Cookies"));
            since("cookies held", isTaken, isCookies && hub::disk::isTaken(profile + L"\\Network\\Cookies"));
            since("something held", isHeld, !held(profile).empty());
            pause(50);
            return false;
        }, 14'000);
        answer(std::format("{}: what became of the other app's profile", way.words), story + "; held at the end " + words(held(profile)));
        if (way.isAway)
        {
            const std::wstring over = folder + L"\\over";
            const bool isMoved = !exists(profile) || MoveFileExW(longPath(profile).c_str(), longPath(over).c_str(), 0);
            const DWORD why = isMoved ? 0 : GetLastError();
            const bool isBack = isMoved && MoveFileExW(longPath(kept).c_str(), longPath(profile).c_str(), 0);
            decides(std::format("{}: it can be put back", way.words), isBack, std::format("error {}", why));
        }
        const double began = now();
        auto page = browser.open(L"app");
        const double opened = now() - began;
        const Back back(page->visit(server.address("/look")), marker);
        page->close();
        pause(3'000);
        const auto after = held(profile);
        decides(std::format("{}: its page is signed in", way.words), back.found.contains("cookie"), std::format("page after {:.0f} ms, {}", opened, back.words));
        decides(std::format("{}: and Edge lets go of it after its page", way.words), after.empty(), words(after));
        answer(std::format("{}: the list then", way.words), activeIn(folder));
    }
    // After an end as it should be, the list has to be empty by itself.
    const std::wstring folder = fresh(L"proper");
    {
        Browser browser(folder, how);
        const auto other = browser.open(L"other");
        const auto app = browser.open(L"app");
        other->visit(server.address(plant(newMarker())));
        app->visit(server.address(plant(newMarker())));
        app->close();
        pause(12'000);
        answer("the list after one of two pages was closed", activeIn(folder));
        other->close();
        browser.end();
    }
    answer("the list after a proper end", activeIn(folder));
}

/** With an empty list Edge opens the profile that was used last. And what does it do after the program's own remedy? */
void whatOurRemedyDoes()
{
    static const How how { .isExclusive = true };
    const Server server;
    struct Way { const char* words; int openFor; bool isCrash; bool isLastUsed; bool isRemedied; };
    static constexpr Way ways[] {
        { "a crash after 2 s", 2'000, true, true, false },
        { "a crash after 2 s, remedied", 2'000, true, true, true },
        { "a crash after 15 s, remedied", 15'000, true, true, true },
        { "a proper end", 2'000, false, true, false },
        { "a proper end, remedied", 2'000, false, true, true },
    };
    for (const Way& way : ways)
    {
        const std::wstring folder = fresh(L"remedy");
        std::wstring profile;
        const std::string marker = newMarker();
        {
            Browser browser(folder, how);
            const auto app = browser.open(L"app");
            const auto other = browser.open(L"other");
            app->visit(server.address(plant(marker)));
            other->visit(server.address(plant(newMarker())));
            profile = app->folder();
            pause(12'000);
            app->close();
            other->close();
            browser.end();
        }
        {
            Browser browser(folder, how);
            const auto app = browser.open(L"app");
            const auto other = browser.open(L"other");
            pause(way.openFor);
            if (way.isCrash) { browser.crash(); }
            else { app->close(); other->close(); browser.end(); }
        }
        pause(2'000);
        const std::string found = activeIn(folder);
        // Edge writes the name only when the user goes from one window to the next.
        const std::string name = narrow(profile.substr(profile.rfind(L'\\') + 1));
        const std::string list = fromState(folder, "last_active_profiles", ']');
        const bool isNamed = fromState(folder, "last_used", '"') != "nothing"
            ? replaceInState(folder, "last_used", '"', '"' + name + '"')
            : replaceInState(folder, "last_active_profiles", ']', list.substr(list.find('[')) + ",\"last_used\":\"" + name + '"');
        const std::wstring kept = folder + L"\\kept";
        const bool isAway = MoveFileExW(longPath(profile).c_str(), longPath(kept).c_str(), 0);
        control(std::format("{}: made ready", way.words), isNamed && isAway, "found " + found + "; made " + activeIn(folder));
        if (way.isRemedied) { hub::forgetLastOpened(QString::fromStdWString(folder)); }
        const std::string before = activeIn(folder);
        Browser browser(folder, how);
        const auto other = browser.open(L"other");
        const bool isMade = waitFor([&] { return exists(profile); }, 8'000);
        const std::string words = std::format("{}: Edge leaves the other app's profile alone", way.words);
        if (way.isRemedied) { decides(words, !isMade, before); }
        else { answer(words, yes(!isMade) + ", " + before); }
        if (!way.isRemedied || !MoveFileExW(longPath(kept).c_str(), longPath(profile).c_str(), 0)) { continue; }
        const Back back(browser.open(L"app")->visit(server.address("/look")), marker);
        decides(std::format("{}: and is signed in there", way.words), back.found.contains("cookie"), back.words);
    }
}

// ---------------------------------------------------------------------------------------------- T, P, X and Y: without Edge

/** A profile of random files with the names that Edge gives them. At most eighty are not written once: a full cache has few beside it. */
void fill(const std::wstring& folder, int files, std::size_t bytes)
{
    std::string data(bytes, '\0');
    for (int n = 0; n < files; ++n)
    {
        std::wstring below = L"Cache\\Cache_Data\\f_" + widen(std::format("{:06x}", n));
        if (n < files / 2 && n < 80) { below = n == 0 ? L"Network\\Cookies" : L"IndexedDB\\" + std::to_wstring(n) + L".ldb"; }
        else if (n % 4 == 0) { below = L"Service Worker\\CacheStorage\\" + std::to_wstring(n / 80) + L"\\" + widen(std::format("{:016x}_0", n)); }
        for (auto at = below.find(L'\\'); at != below.npos; at = below.find(L'\\', at + 1))
        {
            CreateDirectoryW(longPath(folder + L"\\" + below.substr(0, at)).c_str(), nullptr);
        }
        BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        writeAll(folder + L"\\" + below, std::string_view(data).substr(0, n % 7 == 0 ? bytes / 3 : bytes));
    }
}

/** Of names and contents. */
std::string sum(const std::wstring& folder)
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
    auto entries = list(folder);
    std::ranges::sort(entries, {}, &Entry::name);
    for (const Entry& entry : entries)
    {
        std::string text = narrow(entry.name) + (entry.isFolder ? "" : readAll(folder + L"\\" + entry.name).value_or("not readable"));
        BCryptHashData(hash, reinterpret_cast<PUCHAR>(text.data()), static_cast<ULONG>(text.size()), 0);
    }
    std::string result(32, '\0');
    BCryptFinishHash(hash, reinterpret_cast<PUCHAR>(result.data()), 32, 0);
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return result;
}

/** A folder of the lab as a profile, and what lies beside it. */
struct Pretended
{
    explicit Pretended(const std::wstring& name) : live(fresh(name)), beside(home() + L"\\" + name + L"-vault") { profile().forget(); }
    SealedProfile profile() const { return sealedProfile(live, beside); }

    const std::wstring live;
    const std::wstring beside;
};

std::string told(const SealedProfile::Way& way)
{
    static constexpr const char* What[] { "nothing flushed", "flushed what lasts", "everything flushed" };
    return std::format("{} thread{}, {}", way.threads, way.threads == 1 ? "" : "s", What[static_cast<int>(way.flush)]);
}

struct Measured
{
    std::vector<SealedProfile::Cost> rounds; ///< The quickest first.
    bool isSame = true;

    const SealedProfile::Cost& middle() const { return rounds[rounds.size() / 2]; }
    std::string words() const
    {
        const auto& one = middle();
        return std::format("got back in {:.0f} ms ({:.0f} to {:.0f}), of that decrypting {:.0f} and renaming {:.0f}; all threads together: opening "
                           "{:.0f}, writing {:.0f}, flushing {:.0f}, closing {:.0f}", one.all, rounds.front().all, rounds.back().all, one.reading,
                           one.renaming, one.opening, one.writing, one.handingOver, one.closing);
    }
};

/** Gets the same encrypted file back again and again. */
Measured getBackOften(const Pretended& where, const SealedProfile::Way& way, int times, const std::string& before, bool isCold = false)
{
    Measured measured;
    for (int round = 0; round < times; ++round)
    {
        // Opened like that, Windows drops what it has of a file in its memory.
        if (isCold) { File(where.beside + L".sealed", GENERIC_READ, 0, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING); }
        SealedProfile store = where.profile();
        store.way = way;
        const bool isBack = store.getBack().outcome == Outcome::Done;
        measured.rounds.push_back(store.cost());
        measured.isSame = measured.isSame && isBack && (round > 0 || before.empty() || sum(where.live) == before);
        removeAll(where.live);
        MoveFileExW((where.beside + L".open").c_str(), (where.beside + L".sealed").c_str(), 0);
    }
    std::ranges::sort(measured.rounds, {}, &SealedProfile::Cost::all);
    return measured;
}

void whatItCosts()
{
    struct Load { int megabytes; int files; double limit; std::vector<SealedProfile::Way> others; }; // Without a limit it is only to see.
    std::vector<SealedProfile::Way> all;
    for (const Flush flush : { Flush::Lasting, Flush::Nothing, Flush::Everything })
    {
        for (const int threads : { 8, 16, 4, 1 }) { all.push_back({ threads, flush }); }
    }
    const std::vector<SealedProfile::Way> few { { 8, Flush::Nothing }, { 16, Flush::Lasting }, { 16, Flush::Nothing }, { 4, Flush::Lasting } };
    const Load loads[] { // What decides something comes first, in case the time is up.
        { 50, 1500, 1'000, all }, { 50, 200, 500, all }, { 200, 400, 2'000, few }, { 5, 60, 0, all }, { 50, 5000, 0, few },
    };
    const double begin = now();
    for (const Load& load : loads)
    {
        const std::string what = std::format("{} MB in {} files", load.megabytes, load.files);
        if (now() - begin > CostMs) { answer(what, "no time left"); continue; }
        const Pretended where(L"cost");
        fill(where.live, load.files, static_cast<std::size_t>(load.megabytes) * 1'100'000 / static_cast<std::size_t>(load.files));
        const std::string before = sum(where.live);
        const double from = now();
        const auto away = where.profile().putAway();
        answer(what + ": put away", std::format("{} in {:.0f} ms", told(away), now() - from));

        const SealedProfile::Way usual;
        const Measured first = getBackOften(where, usual, load.limit > 0 ? 3 : 1, before);
        const std::string name = std::format("{}, {}", what, told(usual));
        if (load.limit > 0) { decides(std::format("{}: back within {:.0f} ms", name, load.limit), first.middle().all <= load.limit, first.words()); }
        else { answer(name, first.words()); }
        answer(name + ", and the encrypted file comes from the disk", getBackOften(where, usual, 1, {}, true).words());
        bool isSame = away.outcome == Outcome::Done && first.isSame;
        for (const SealedProfile::Way& way : load.others)
        {
            if ((way.threads == usual.threads && way.flush == usual.flush) || now() - begin > CostMs) { continue; }
            const Measured one = getBackOften(where, way, 1, load.files > 2'000 ? "" : before);
            answer(std::format("{}, {}", what, told(way)), one.words());
            isSame = isSame && one.isSame;
        }
        control(what + ": every byte is back", isSame);
        where.profile().forget();
        removeAll(where.live);
    }
}

/** What waits in the memory of Windows for the disk, of all programs, in megabytes: "Dirty Pages" of the performance counters. Asked where
 *  those have it from, because an ordinary user may not read all of them. That is not documented, so a control looks whether it can be true. */
double waitingForTheDisk()
{
    using Query = LONG (NTAPI*)(ULONG, void*, ULONG, ULONG*);
    static const auto query = function<Query>(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    constexpr ULONG SystemPerformance = 2;
    constexpr std::size_t DirtyPagesAt = 312;
    alignas(8) std::uint8_t all[1024] {};
    std::uint64_t pages = 0;
    if (query) { query(SystemPerformance, all, sizeof all, nullptr); }
    std::memcpy(&pages, all + DirtyPagesAt, sizeof pages);
    return static_cast<double>(pages) * 4096 / 1e6;
}

void whenWindowsWrites()
{
    const Pretended where(L"later");
    // To hand a file over: the call of its own, because the app's class waits for the disk if it does not work.
    using FlushEx = LONG (NTAPI*)(HANDLE, ULONG, void*, ULONG, void*);
    const auto flush = function<FlushEx>(GetModuleHandleW(L"ntdll.dll"), "NtFlushBuffersFileEx");
    constexpr ULONG WithoutSync = 2;
    constexpr int Files = 50;
    double handing = 0;
    double waiting = 0;
    LONG status = flush ? 0 : -1;
    for (int n = 0; n < 2 * Files; ++n)
    {
        const std::wstring path = where.live + L"\\" + std::to_wstring(n);
        const File file(path, GENERIC_WRITE, 0, CREATE_ALWAYS);
        const std::string text(20'000, static_cast<char>('a' + n % 26));
        file.write(text.data(), text.size());
        ULONG_PTR about[2] {};
        const double from = now();
        if (n % 2 == 0 && status == 0) { status = flush(file.get(), WithoutSync, nullptr, 0, about); }
        if (n % 2 == 1) { FlushFileBuffers(file.get()); }
        (n % 2 == 0 ? handing : waiting) += now() - from;
    }
    decides("a file can be handed to the disk without waiting for the disk", status == 0,
            std::format("status {}, {} files of 20 KB: {:.0f} ms, with waiting {:.0f} ms", hex(status), Files, handing, waiting));

    removeAll(where.live);
    CreateDirectoryW(where.live.c_str(), nullptr);
    fill(where.live, 800, 70'000);
    where.profile().putAway();
    pause(5'000);
    const double usual = waitingForTheDisk();
    SealedProfile store = where.profile();
    store.way.flush = Flush::Nothing;
    const auto back = store.getBack();
    const double from = now();
    const double most = waitingForTheDisk();
    std::string story = std::format("before {:.1f} MB, then after 0 s {:.1f} MB", usual, most);
    double done = -1;
    double next = 1'000;
    while (now() - from < WrittenMs && done < 0)
    {
        pause(250);
        const double still = waitingForTheDisk();
        if (still <= usual + (most - usual) / 20) { done = now() - from; }
        if (done < 0 && now() - from < next) { continue; }
        story += std::format(", {:.0f} s {:.1f} MB", (now() - from) / 1000, still);
        next *= 2;
    }
    control("the files wait in its memory at first", back.outcome == Outcome::Done && most > usual + 20, story);
    decides(std::format("Windows has written by itself what nobody has flushed within {:.0f} s", WrittenMs / 1000), done >= 0, story);
}

/** In the program that is ended: puts away or gets back, and ends itself at the given step. 0: it got through. */
int dieAt(const std::vector<std::string>& words)
{
    int last = 0;
    if (words.size() != 2 || std::from_chars(words[1].data(), words[1].data() + words[1].size(), last).ec != std::errc()) { return NoSuchRole; }
    std::atomic<int> count = 0;
    SealedProfile store = sealedProfile(home() + L"\\crash", home() + L"\\crash-vault");
    const auto step = [&] { if (++count == last) { TerminateProcess(GetCurrentProcess(), 77); } };
    store.reached = [&](Step at)
    {
        step();
        // The wrong order: the folder is deleted before the encrypted file counts.
        if (words[0] == "careless" && at == Step::Written) { removeAll(home() + L"\\crash-vault.rest", step); }
    };
    return (words[0] == "back" ? store.getBack() : store.putAway()).outcome == Outcome::Done ? 0 : 1;
}

void whatACrashDoes()
{
    struct Way { std::string_view role; std::string words; };
    const Way ways[] = { { "away", "ended while putting away" }, { "back", "ended while getting back" }, { "careless", "deleted before it was decided" } };
    for (const Way& way : ways)
    {
        int steps = 0;
        int lost = 0;
        int stuck = 0;
        bool isThrough = false;
        for (int step = 1; step < 200; ++step)
        {
            const Pretended where(L"crash");
            fill(where.live, 9, 700'000);
            const std::string before = sum(where.live);
            if (way.role == "back" && where.profile().putAway().outcome != Outcome::Done) { ++stuck; }
            const auto code = another(std::format("die {} {}", way.role, step));
            isThrough = code != 77;
            if (isThrough) { stuck += code == 0 || way.role == "careless" ? 0 : 1; break; }
            ++steps;
            // As the next start of the program would.
            SealedProfile next = where.profile();
            next.tidy();
            stuck += next.getBack().outcome == Outcome::Done ? 0 : 1;
            lost += sum(where.live) == before ? 0 : 1;
        }
        const std::string seen = std::format("{} steps, {} times something was lost, {} times something did not work", steps, lost, stuck);
        if (way.role == "careless") { control(way.words + ": that must lose something", lost > 0, seen); }
        else { decides(way.words + ": nothing is lost", isThrough && steps > 5 && lost == 0 && stuck == 0, seen); }
    }

    const Pretended where(L"crash");
    const std::wstring box = where.beside + L".sealed";
    const std::wstring taken = where.live + L"\\IndexedDB\\1.ldb";
    fill(where.live, 9, 400'000);
    writeAll(where.live + L"\\IndexedDB\\large.ldb", std::string(4 * hub::SealedFile::PieceBytes, 'x') + "end"); // Some pieces hold nothing but this.
    const std::string before = sum(where.live);
    SealedProfile store = where.profile();
    {
        const File one(taken, GENERIC_READ, 0, OPEN_EXISTING);
        const auto result = store.putAway();
        decides("while somebody has a file open for himself nothing is put away", result.outcome == Outcome::NotNow && !store.isSealed(),
                told(result));
    }
    decides("and nothing was touched", sum(where.live) == before, "compared");
    {
        // As a virus scanner or a backup may do it.
        const File one(taken, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        answer("while somebody only reads a file", told(store.putAway()));
    }
    store.clearAway();
    if (!store.isSealed()) { store.putAway(); }

    // Somebody changes the encrypted file, or a disk does.
    const std::string whole = readAll(box).value_or("");
    int accepted = 0;
    int tries = 0;
    const auto refuses = [&](const std::string& changed)
    {
        writeAll(box, changed);
        ++tries;
        if (store.getBack().outcome == Outcome::Done || exists(where.live)) { ++accepted; }
    };
    const std::size_t piece = 4 + hub::SealedFile::PieceBytes + hub::crypto::TagBytes;
    const bool isEnough = whole.size() > 6 * piece;
    for (std::size_t n = 0; n < 60 && isEnough; ++n)
    {
        std::string changed = whole;
        changed[n < 30 ? n * 2 : (whole.size() - 1) / 29 * (n - 30)] ^= 1; // The first ones in the header, the others everywhere.
        refuses(changed);
    }
    for (std::size_t n = 0; n < 20 && isEnough; ++n) { refuses(whole.substr(0, whole.size() / 20 * n)); }
    refuses(whole + "x");
    // Two pieces have changed places.
    for (std::size_t at = hub::SealedFile::HeaderBytes; isEnough && at + 2 * piece < whole.size(); at += piece)
    {
        refuses(whole.substr(0, at) + whole.substr(at + piece, piece) + whole.substr(at, piece) + whole.substr(at + 2 * piece));
    }
    decides("an encrypted file that was changed, cut off or put in another order is refused", isEnough && accepted == 0,
            std::format("{} of {} accepted", accepted, tries));
    writeAll(box, whole);
    const auto back = store.getBack();
    control("the unchanged one gives everything back", back.outcome == Outcome::Done && sum(where.live) == before, told(back));
}

void whatTheOrderStands()
{
    constexpr auto First = "the first sign-in";
    constexpr auto Newer = "a newer sign-in";
    const auto token = [](const std::wstring& folder) { return folder + L"\\IndexedDB\\token.log"; };
    const auto anew = [&](const Pretended& where, const char* signIn)
    {
        CreateDirectoryW(where.live.c_str(), nullptr);
        fill(where.live, 9, 200'000);
        writeAll(token(where.live), signIn);
        // Every Comms Hub leaves this cookie. Without it the folder counts as one that Edge has made by itself.
        writeAll(where.live + L"\\Network\\Cookies", "SQLite format 3 " + std::string(hub::MarkHost));
    };
    const auto written = [&](const Pretended& where) { return readAll(token(where.live)).value_or("nothing"); };
    const auto leftover = [](const Pretended& where) // What Edge may write after the end.
    {
        CreateDirectoryW(where.live.c_str(), nullptr);
        writeAll(where.live + L"\\History-journal", "rest");
    };
    const auto startsAgain = [](const Pretended& where)
    {
        SealedProfile next = where.profile();
        next.tidy();
        return next.getBack().outcome == Outcome::Done;
    };
    {
        // An older version knows nothing of the encrypted file. It makes the profile anew, and the user signs in there.
        const Pretended where(L"older");
        anew(where, First);
        const bool isAway = where.profile().putAway().outcome == Outcome::Done && !exists(where.live);
        anew(where, Newer);
        const bool isBack = startsAgain(where);
        decides("a sign-in made with an older Comms Hub in between is kept", isAway && isBack && written(where) == Newer, written(where));
    }
    {
        // He may be refused, but may not believe that it was written.
        const Pretended where(L"late");
        anew(where, First);
        bool isLate = false;
        SealedProfile store = where.profile();
        store.reached = [&](Step step)
        {
            if (step == Step::Taken) { isLate = static_cast<bool>(File(token(where.live), GENERIC_WRITE, FILE_SHARE_READ, OPEN_EXISTING)); }
        };
        const auto away = store.putAway();
        const bool isBack = startsAgain(where);
        decides("nobody can write to a folder that is being put away", away.outcome == Outcome::Done && !isLate && isBack && written(where) == First,
                told(away) + ", " + written(where));
    }
    {
        // As on a full disk: it cannot be finished, here because somebody holds a file. And Edge has made the folder anew.
        const Pretended where(L"stuck");
        anew(where, First);
        std::unique_ptr<File> scanner;
        SealedProfile store = where.profile();
        store.reached = [&](Step step)
        {
            if (step != Step::Taken) { return; }
            scanner = std::make_unique<File>(where.beside + L".rest\\IndexedDB\\1.ldb", GENERIC_READ, 0, OPEN_EXISTING);
            leftover(where);
        };
        const auto away = store.putAway();
        const bool isThere = store.isInTheClear();
        scanner.reset();
        const bool isBack = startsAgain(where);
        decides("what could not be put away is still there", away.outcome != Outcome::Done && isBack && written(where) == First,
                std::format("{}, {}, at once: {}", told(away), written(where), yes(isThere)));
    }
    {
        const Pretended where(L"anew");
        anew(where, First);
        const bool isAway = where.profile().putAway().outcome == Outcome::Done && !exists(where.live);
        leftover(where);
        const bool isBack = startsAgain(where);
        decides("a folder that Edge made anew, without cookies, does not hide the encrypted file", isAway && isBack && written(where) == First,
                written(where));
    }
    {
        // As in question C.
        const Pretended where(L"itself");
        anew(where, First);
        const bool isAway = where.profile().putAway().outcome == Outcome::Done && !exists(where.live);
        CreateDirectoryW(where.live.c_str(), nullptr);
        fill(where.live, 9, 20'000);
        const bool isStillAway = where.profile().putAway().outcome == Outcome::Done && exists(where.beside + L".sealed");
        std::string whileHeld;
        {
            const File held(where.live + L"\\Network\\Cookies", GENERIC_READ, 0, OPEN_EXISTING);
            whileHeld = told(where.profile().getBack());
        }
        const bool isBack = startsAgain(where);
        decides("nor does one that Edge has filled by itself", isAway && isStillAway && isBack && written(where) == First,
                std::format("{}, while Edge had it: {}", written(where), whileHeld));
    }
}

// ------------------------------------------------------------------------------------------------------- H, M and Z: a full PC

constexpr auto ReadyName = L"Local\\webview2-lab-ready";
constexpr DWORD ForAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

std::wstring keptFile() { return home() + L"\\kept\\IndexedDB\\1.ldb"; }

void sayReady()
{
    const HANDLE ready = OpenSemaphoreW(SEMAPHORE_MODIFY_STATE, FALSE, ReadyName);
    ReleaseSemaphore(ready, 1, nullptr);
    CloseHandle(ready);
}

/** In another program: has so many things of one kind, until it is ended. */
int hold(const std::vector<std::string>& words)
{
    int count = 0;
    if (words.size() != 2 || std::from_chars(words[1].data(), words[1].data() + words[1].size(), count).ec != std::errc()) { return NoSuchRole; }
    const std::wstring path = longPath(home() + L"\\held.txt");
    const auto openIt = [&] { return CreateFileW(path.c_str(), GENERIC_READ, ForAll, nullptr, OPEN_EXISTING, 0, nullptr); };
    const HANDLE section = words[0] == "views" ? CreateFileMappingW(openIt(), nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    for (int n = 0; n < count; ++n)
    {
        if (words[0] == "events") { CreateEventW(nullptr, TRUE, FALSE, nullptr); }
        else if (words[0] == "files") { openIt(); }
        else if (words[0] == "views") { MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0); }
    }
    sayReady();
    Sleep(INFINITE);
    return 0;
}

/** In another program: has one file of the profile in this way, until it is ended. */
int keep(const std::vector<std::string>& words)
{
    const std::string way = words.empty() ? "" : words[0];
    const std::wstring folder = keptFile().substr(0, keptFile().rfind(L'\\'));
    const DWORD access = way == "reading" ? GENERIC_READ
                       : way == "attributes" || way == "folder" ? FILE_READ_ATTRIBUTES : GENERIC_READ | GENERIC_WRITE;
    File file(way == "folder" ? folder : keptFile(), access, ForAll, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    if (!file) { return 1; }
    volatile char* view = nullptr;
    if (way == "view")
    {
        const HANDLE section = CreateFileMappingW(file.get(), nullptr, PAGE_READWRITE, 0, 0, nullptr);
        view = static_cast<volatile char*>(MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0));
        CloseHandle(section);
        file.close();
        if (!view) { return 1; }
    }
    sayReady();
    for (char n = 0;; n = static_cast<char>(n + 1))
    {
        if (view) { *view = n; }
        Sleep(view ? 1 : 1'000);
    }
}

/** In another program: opens the file of the cookies again and again, as SQLite does it, and counts how often that is refused. */
int visit(const std::vector<std::string>&)
{
    int all = 0;
    int refused = 0;
    sayReady();
    for (const double from = now(); now() - from < 3'000; ++all)
    {
        const File file(home() + L"\\kept\\Network\\Cookies", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
        refused += file ? 0 : 1;
    }
    writeAll(home() + L"\\visits.txt", std::format("{} of {}", refused, all));
    return refused == 0 ? 0 : 1;
}

struct Some
{
    std::string role;
    int programs = 0;
};

/** Other programs that have much open, or little. They end with this. */
class Crowd
{
public:
    explicit Crowd(const std::vector<Some>& all)
    {
        const HANDLE ready = CreateSemaphoreW(nullptr, 0, 10'000, ReadyName);
        for (const Some& some : all)
        {
            for (int n = 0; n < some.programs; ++n)
            {
                const PROCESS_INFORMATION made = startProgram(ownPath(), "--as " + some.role);
                if (!made.hProcess) { continue; }
                CloseHandle(made.hThread);
                m_programs.push_back(made.hProcess);
            }
        }
        for (std::size_t n = 0; n < m_programs.size(); ++n) { m_isThere = m_isThere && WaitForSingleObject(ready, 60'000) == WAIT_OBJECT_0; }
        CloseHandle(ready);
    }
    ~Crowd()
    {
        for (const HANDLE one : m_programs) { TerminateProcess(one, 0); }
        for (const HANDLE one : m_programs) { WaitForSingleObject(one, 20'000); CloseHandle(one); }
    }
    Crowd(const Crowd&) = delete;
    Crowd& operator=(const Crowd&) = delete;

    bool isThere() const { return m_isThere && !m_programs.empty(); }
    bool isOver() const { return std::ranges::all_of(m_programs, [](HANDLE one) { return WaitForSingleObject(one, 0) == WAIT_OBJECT_0; }); }

private:
    std::vector<HANDLE> m_programs;
    bool m_isThere = true;
};

/** As the PC on which it was slow. */
const std::vector<Some> FullPc { { "hold events 30000", 4 }, { "hold files 40000", 2 }, { "hold views 5000", 2 }, { "hold nothing 0", 330 } };

struct Fullness
{
    DWORD programs = 0;
    DWORD handles = 0;

    Fullness()
    {
        PERFORMANCE_INFORMATION info {};
        info.cb = sizeof info;
        GetPerformanceInfo(&info, sizeof info);
        programs = info.ProcessCount;
        handles = info.HandleCount;
    }
    std::string words() const { return std::format("{} programs with {} handles", programs, handles); }
    bool isEnough() const { return programs > 400 && handles > 230'000; }
};

/** Does it often. The quickest, the middle and the slowest, in milliseconds. */
template <class Work>
std::string often(int times, const Work& work, double* middle = nullptr)
{
    std::vector<double> all;
    const double begin = now();
    for (int n = 0; n < times && now() - begin < 5'000; ++n)
    {
        const double from = now();
        work(n);
        all.push_back(now() - from);
    }
    std::ranges::sort(all);
    if (middle) { *middle = all[all.size() / 2]; }
    return std::format("{:.2f} ms ({:.2f} to {:.2f}, {} times)", all[all.size() / 2], all.front(), all.back(), all.size());
}

/** Of this program, in milliseconds, all threads together. */
double processorTime()
{
    FILETIME begun {};
    FILETIME ended {};
    FILETIME spent[2] {};
    GetProcessTimes(GetCurrentProcess(), &begun, &ended, &spent[0], &spent[1]);
    double all = 0;
    for (const FILETIME& one : spent) { all += static_cast<double>((std::uint64_t { one.dwHighDateTime } << 32) | one.dwLowDateTime) / 10'000; }
    return all;
}

/** What each way to ask costs just now. */
double waysToAsk(const std::wstring& folder, const std::string& when)
{
    const std::vector<std::wstring> files = filesIn(folder);
    const auto path = [&](int n) { return folder + L"\\" + files[static_cast<std::size_t>(n) * 7 % files.size()]; };
    const std::wstring away = folder + L"-away";
    double middle = 0;
    const std::string asking = often(40, [&](int n) { static_cast<void>(hub::disk::isTaken(path(n))); }, &middle);
    const std::string opening = often(40, [&](int n) { static_cast<void>(isTakenByOpening(path(n))); });
    int refused = 0;
    std::string refusing;
    {
        const File inTheWay(path(3), GENERIC_READ, ForAll, OPEN_EXISTING);
        refusing = often(40, [&](int) { refused += hub::disk::move(folder, away) == 0 ? 0 : 1; });
    }
    if (exists(away)) { static_cast<void>(hub::disk::move(away, folder)); }
    const std::string renaming = often(20, [&](int)
    {
        static_cast<void>(hub::disk::move(folder, away));
        static_cast<void>(hub::disk::move(away, folder));
    });
    answer(when, std::format("{}. Who has one file open: {}. Opening one file: {}. A renaming that is refused: {}, refused {} times. There and back: {}",
                             Fullness().words(), asking, opening, refusing, refused, renaming));
    return middle;
}

/** The way it was: every file of the profile is asked for, once. */
void everyFile(const std::wstring& folder, const std::string& when)
{
    const std::vector<std::wstring> files = filesIn(folder);
    const double from = now();
    const double spent = processorTime();
    std::size_t done = 0;
    for (; done < files.size() && now() - from < 20'000; ++done) { static_cast<void>(hub::disk::isTaken(folder + L"\\" + files[done])); }
    answer(when + ": asking for every file of a profile", std::format("{} of {} files in {:.0f} ms, {:.0f} ms of processor time", done, files.size(),
                                                                      now() - from, processorTime() - spent));
}

/** As the program at "Quit". */
void quitWith(const std::string& when)
{
    struct Load { const char* name; int megabytes; int files; };
    constexpr Load Loads[] { { "app-one", 3, 80 }, { "app-two", 17, 240 }, { "app-three", 17, 350 }, { "app-four", 60, 600 },
                             { "app-five", 200, 900 } };
    const std::wstring profiles = fresh(L"quit");
    const std::wstring vault = fresh(L"quit-vault");
    for (const Load& load : Loads)
    {
        const std::wstring folder = profiles + L"\\WV2Profile_" + widen(load.name);
        CreateDirectoryW(folder.c_str(), nullptr);
        fill(folder, load.files, static_cast<std::size_t>(load.megabytes) * 1'100'000 / static_cast<std::size_t>(load.files));
    }
    hub::MasterKeys keys(1);
    keys[0].id = 1;
    std::memset(keys[0].key.data(), 7, hub::SecretKey::Bytes);
    hub::SealedProfiles all({ QString::fromStdWString(profiles), QStringLiteral("WV2Profile_"), QString::fromStdWString(vault) }, std::move(keys));
    const double from = now();
    const double spent = processorTime();
    QEventLoop waiting;
    all.end(std::chrono::seconds(60), [&waiting] { waiting.quit(); });
    waiting.exec();
    const double taken = now() - from;
    std::string away;
    int count = 0;
    for (const Load& load : Loads)
    {
        if (exists(profiles + L"\\WV2Profile_" + widen(load.name)) || !exists(vault + L"\\" + widen(load.name) + L".sealed")) { continue; }
        away += std::format("{}{} MB in {} files", away.empty() ? "" : ", ", load.megabytes, load.files);
        ++count;
    }
    decides(when + ": five profiles are encrypted within 20 s after \"Quit\"", count == 5 && taken < 20'000,
            std::format("{} of 5 in {:.0f} ms, {:.0f} ms of processor time: {}", count, taken, processorTime() - spent, away.empty() ? "none" : away));
}

void whatAFullPcCosts()
{
    int count = 1;
    char name[] = "disk_lab";
    char* values[] { name, nullptr };
    const QCoreApplication forItsEvents(count, values);
    writeAll(home() + L"\\held.txt", std::string(4096, 'x'));
    const Pretended where(L"full");
    fill(where.live, 350, 55'000);

    struct Added { std::string words; std::vector<Some> more; int count; };
    const std::vector<Added> steps {
        { "250,000 events more, in 5 programs", { { "hold events 50000", 5 } }, 250'000 },
        { "250,000 open files more, in 5 programs", { { "hold files 50000", 5 } }, 250'000 },
        { "30,000 views of a file more, in 5 programs", { { "hold views 6000", 5 } }, 30'000 },
        { "330 programs more that do nothing", { { "hold nothing 0", 330 } }, 330 },
    };
    const Fullness empty;
    const double before = waysToAsk(where.live, "as it is");
    std::vector<double> each;                               // What one more of them costs, in milliseconds.
    std::string story = std::format("as it is {:.2f} ms", before);
    bool isFull = true;
    for (const Added& step : steps)
    {
        const Crowd crowd(step.more);
        isFull = isFull && crowd.isThere();
        const double cost = waysToAsk(where.live, step.words);
        each.push_back((std::max)(0.0, cost - before) / step.count);
        story += std::format("; {} {:.2f} ms", step.words, cost);
    }
    story += std::format("; as it is once more {:.2f} ms", waysToAsk(where.live, "as it is, once more"));
    answer("one question who has a file open", story);
    const double handles = (std::max)(0.0, 230'000.0 - empty.handles);
    const double programs = (std::max)(0.0, 500.0 - empty.programs);
    answer("on a PC with 500 programs and 230,000 handles that makes",
           std::format("{:.1f} ms if the handles are of events, {:.1f} if they are of files, and {:.1f} of either for the programs. It was 40 on one",
                       before + handles * each[0] + programs * each[3], before + handles * each[1] + programs * each[3], programs * each[3]));
    everyFile(where.live, "as it is");
    quitWith("as it is");

    const Crowd crowd(FullPc);
    const Fullness full;
    control("the PC is as full as the one on which it was slow", isFull && crowd.isThere() && full.isEnough(), full.words());
    waysToAsk(where.live, "a full PC");
    everyFile(where.live, "a full PC");
    SealedProfile store = where.profile();
    const std::string putting = often(1, [&](int) { static_cast<void>(store.putAway()); });
    answer("a full PC: one profile is put away", std::format("{}, {}", store.isSealed() ? "done" : "NOT DONE", putting));
    quitWith("a full PC");
}

void whatTheRenamingSees()
{
    const std::wstring cookies = home() + L"\\kept\\Network\\Cookies";
    int stayed = 0;
    std::string story;
    constexpr const char* Ways[] { "reading", "writing", "attributes", "folder", "view" };
    for (const std::string way : Ways)
    {
        const Pretended where(L"kept");
        fill(where.live, 9, 40'000);
        const std::string before = sum(where.live);
        const Crowd one({ { "keep " + way, 1 } });
        control("another program has it: " + way, one.isThere());
        const std::string asking = yes(hub::disk::isTaken(keptFile()));
        const std::string opening = yes(isTakenByOpening(keptFile()));
        const double from = now();
        SealedProfile store = where.profile();
        const auto result = store.putAway();
        const std::string rest = exists(where.beside + L".rest") ? "something" : "nothing";
        const std::string seen = std::format("{} after {:.0f} ms, the question says {}, opening it says {}, in .rest is {}{}", told(result), now() - from, asking,
                                             opening, rest, result.isRestLeft ? ", and the program knows it" : "");
        const bool isWhole = result.outcome == Outcome::NotNow && sum(where.live) == before;
        if (way == "reading" || way == "writing")
        {
            stayed += isWhole ? 1 : 0;
            story += std::format("{}{}: {}", story.empty() ? "" : "; ", way, seen);
        }
        else { answer("somebody has only this: " + way, std::format("{}, and it is {}", seen, isWhole ? "untouched" : "not untouched")); }
    }
    decides("a profile stays where it is as long as anybody can read or write a file of it", stayed == 2, story);

    const Pretended where(L"kept");
    fill(where.live, 9, 40'000);
    int tries = 0;
    {
        const File inTheWay(keptFile(), GENERIC_READ, ForAll, OPEN_EXISTING);
        const Crowd one({ { "visit", 1 } });
        for (; !one.isOver(); ++tries) { static_cast<void>(hub::disk::move(where.live, where.live + L"-away")); }
    }
    const std::string whileRenaming = readAll(home() + L"\\visits.txt").value_or("nothing");
    decides("nobody is refused a file because the renaming was tried", tries > 100 && whileRenaming.starts_with("0 of ") && whileRenaming != "0 of 0",
            std::format("{} visits refused, {} renamings tried meanwhile", whileRenaming, tries));
    {
        const Crowd one({ { "visit", 1 } });
        while (!one.isOver()) { static_cast<void>(isTakenByOpening(cookies)); }
    }
    const std::string whileOpening = readAll(home() + L"\\visits.txt").value_or("0 of 0");
    control("whoever opens the file for himself alone is in somebody's way", !whileOpening.starts_with("0 of "), whileOpening + " visits refused");
}

void keepItFull()
{
    writeAll(home() + L"\\held.txt", std::string(4096, 'x'));
    const Crowd crowd(FullPc);
    const Fullness full;
    say(std::format("{}: {}", crowd.isThere() && full.isEnough() ? "FULL" : "NOT FULL", full.words()));
    pause(FullMs);
}

// --------------------------------------------------------------------------------------------------------- R, K and D

std::string rightsOf(const std::wstring& folder)
{
    PSECURITY_DESCRIPTOR rights = nullptr;
    LPWSTR text = nullptr;
    constexpr SECURITY_INFORMATION What = OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
    const DWORD error = GetNamedSecurityInfoW(folder.c_str(), SE_FILE_OBJECT, What, nullptr, nullptr, nullptr, nullptr, &rights);
    if (error != ERROR_SUCCESS) { return std::format("not readable, error {}", error); }
    ConvertSecurityDescriptorToStringSecurityDescriptorW(rights, SDDL_REVISION_1, What, &text, nullptr);
    std::string found = text ? narrow(text) : "?";
    LocalFree(text);
    LocalFree(rights);
    // The log may be shown to others.
    const std::string user = narrow(userSid());
    for (auto at = found.find(user); !user.empty() && at != found.npos; at = found.find(user)) { found.replace(at, user.size(), "this user"); }
    return found;
}

/** Whether other accounts of this PC may read in it, by the list of rights alone. */
bool isOpenToOthers(const std::wstring& folder)
{
    PACL rights = nullptr;
    PSECURITY_DESCRIPTOR all = nullptr;
    const DWORD error = GetNamedSecurityInfoW(folder.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &rights, nullptr, &all);
    if (error != ERROR_SUCCESS) { return true; }
    bool isOpen = rights == nullptr;
    for (const WELL_KNOWN_SID_TYPE group : { WinWorldSid, WinAuthenticatedUserSid, WinBuiltinUsersSid })
    {
        std::uint8_t sid[SECURITY_MAX_SID_SIZE];
        DWORD size = sizeof sid;
        CreateWellKnownSid(group, nullptr, sid, &size);
        for (DWORD n = 0; rights && n < rights->AceCount; ++n)
        {
            void* one = nullptr;
            if (!GetAce(rights, n, &one) || static_cast<const ACE_HEADER*>(one)->AceType != ACCESS_ALLOWED_ACE_TYPE) { continue; }
            auto* const allowed = static_cast<ACCESS_ALLOWED_ACE*>(one);
            isOpen = isOpen || (EqualSid(&allowed->SidStart, sid) && (allowed->Mask & (FILE_READ_DATA | GENERIC_READ | GENERIC_ALL)));
        }
    }
    LocalFree(all);
    return isOpen;
}

DWORD keepToOneself(const std::wstring& folder)
{
    const Rights rights(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;" + userSid() + L")");
    std::wstring name = folder;
    if (!rights.list()) { return ERROR_INVALID_DATA; }
    return SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                 rights.list(), nullptr);
}

void whoMayRead()
{
    onlyAsOrdinaryUser();
    const Server server;
    const std::wstring usual = fresh(L"rights");
    decides("a new folder in %LOCALAPPDATA% is closed to other accounts", !isOpenToOthers(usual), rightsOf(usual));
    const std::wstring root = home().substr(0, 3) + L"webview2-lab-security"; // Empty, and only for a moment.
    if (CreateDirectoryW(root.c_str(), nullptr))
    {
        answer("a new folder in the root of the disk (--profile-dir C:\\Hub) is open to other accounts",
               yes(isOpenToOthers(root)) + ", " + rightsOf(root));
        const DWORD error = keepToOneself(root);
        decides("the app can close it to them", error == 0 && !isOpenToOthers(root), std::format("error {}, {}", error, rightsOf(root)));
        RemoveDirectoryW(root.c_str());
    }
    else { answer("a new folder in the root of the disk", std::format("not allowed, error {}", GetLastError())); }

    const std::wstring folder = fresh(L"own");
    const DWORD error = keepToOneself(folder);
    const std::string marker = newMarker();
    std::wstring profile;
    {
        Browser browser(folder);
        const auto page = browser.open(L"app");
        page->visit(server.address(plant(marker)));
        profile = page->folder();
    }
    answer("rights of its profile then", rightsOf(profile));
    answer("rights of its folder Network, for which Edge has a rule of its own", rightsOf(profile + L"\\Network"));
    Browser browser(folder);
    const auto page = browser.open(L"app");
    const Back back(page->visit(server.address("/look")), marker);
    decides("Edge works in a folder for this user and the system only, and so does the next start", error == 0 && back.hasAll(LastingStores), back.words);
}

/** What the lab wraps: no key of anything. */
hub::SecretKey madeUpKey()
{
    hub::SecretKey key;
    std::memset(key.data(), 7, hub::SecretKey::Bytes);
    return key;
}

bool isUnwrapped(const QJsonObject& wrapped)
{
    hub::SecretKey found;
    const auto fits = [](const hub::SecretKey& key) { return key == madeUpKey(); };
    return hub::Dpapi().fetch({}, wrapped, fits, found) == hub::KeyAnswer::Here;
}

/** In the other program. */
int unwrapIt(const std::vector<std::string>&)
{
    return isUnwrapped(QJsonDocument::fromJson(QByteArray::fromStdString(readAll(home() + L"\\key.json").value_or(""))).object()) ? 0 : 1;
}

void whoHasTheKey()
{
    onlyAsOrdinaryUser();
    QJsonObject wrapped;
    hub::SecretKey key = madeUpKey();
    const double from = now();
    const bool isWrapped = hub::Dpapi().keep({}, key, wrapped);
    const double wrapping = now() - from;
    control("CryptProtectData works", isWrapped, std::format("error {}", isWrapped ? 0 : GetLastError()));
    if (!isWrapped) { return; }
    writeAll(home() + L"\\key.json", QJsonDocument(wrapped).toJson().toStdString());
    answer("another program of this user can unwrap it", std::format("{}, wrapped in {:.1f} ms", yes(another("unwrap") == 0), wrapping));

    QByteArray bytes = QByteArray::fromBase64(wrapped["protected"].toString().toLatin1());
    DATA_BLOB in { static_cast<DWORD>(bytes.size()), reinterpret_cast<BYTE*>(bytes.data()) };
    DATA_BLOB out {};
    control("not without saying what it is for", !CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out));
    bytes[bytes.size() - 30] = static_cast<char>(bytes[bytes.size() - 30] ^ 1);
    wrapped["protected"] = QString::fromLatin1(bytes.toBase64());
    control("not when it was changed", !isUnwrapped(wrapped));
}

/** In a program that shows a page, as the app does, and then crashes. */
int crash(const std::vector<std::string>& words)
{
    const Server server;
    Browser browser(home() + L"\\dumps");
    const auto page = browser.open(L"app");
    const std::string said = page->visit(server.address("/look")); // The cookies are in our own memory now.
    if (words.empty() || said.find("-cookie") == said.npos) { return 1; }
    // By name, because werapi.h does not compile with MinGW.
    using SetFlags = HRESULT (WINAPI*)(DWORD);
    const auto setFlags = function<SetFlags>(GetModuleHandleW(L"kernel32.dll"), "WerSetFlags");
    constexpr DWORD NoHeap = 1; // WER_FAULT_REPORTING_FLAG_NOHEAP.
    if (words[0] == "noheap" && (!setFlags || FAILED(setFlags(NoHeap)))) { return 1; }
    RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    return 1;
}

void whatADumpHolds()
{
    const Server server;
    const std::wstring folder = fresh(L"dumps");
    const std::string marker = newMarker();
    const auto look = [&](const std::string& who)
    {
        waitFor([&] { pause(500); return scan(folder, marker, L".dmp").files > 0; }, 12'000);
        pause(2'000);
        const Scan dumps = scan(folder, marker, L".dmp");
        if (dumps.files == 0) { answer(who, "has left no dump in the folder"); return; }
        std::string where;
        for (const std::wstring& name : filesIn(folder))
        {
            if (!name.ends_with(L".dmp")) { continue; }
            where = narrow(name);
            DeleteFileW(longPath(folder + L"\\" + name).c_str());
        }
        decides(who + ": nothing of the page is in its dump", dumps.found.empty() && dumps.closed.empty(), dumps.words() + ", " + where);
    };
    {
        Browser browser(folder);
        const auto page = browser.open(L"app");
        page->visit(server.address(plant(marker)));
        page->script("window.kept = Array.from({ length: 2000 }, (_, n) => '" + marker + "-memory' + n); 1");
        page->crash();
        look("a page that has crashed");
    }
    for (const char* const how : { "plain", "noheap" })
    {
        const auto code = another(std::string("crash ") + how, 50'000);
        control(std::format("the program with {} has crashed", how), code && *code != 1, code ? hex(*code) : "it did not end");
        look(std::format("a program that has crashed, {}", how == std::string_view("plain") ? "as it is" : "with WerSetFlags"));
    }
}

} // namespace

int main(int count, char** values)
{
    char usual[] = "CNWOSTPXYRKD"; // The others are for a run of their own, see the workflow.
    char* all[] { values[0], usual };
    return run(count > 1 ? count : 2, count > 1 ? values : all, 19,
               { { 'C', 240, true, whatACrashOpens },
                 { 'N', 240, true, whatOurRemedyDoes },
                 { 'W', 90, true, whatLiesWhere },
                 { 'O', 120, true, whoHasItOpen },
                 { 'S', 300, true, putAway },
                 { 'T', 300, false, whatItCosts },
                 { 'P', 120, false, whenWindowsWrites },
                 { 'X', 120, false, whatACrashDoes },
                 { 'Y', 30, false, whatTheOrderStands },
                 { 'H', 300, false, whatAFullPcCosts },
                 { 'M', 90, false, whatTheRenamingSees },
                 { 'Z', 600, false, keepItFull },
                 { 'R', 90, true, whoMayRead },
                 { 'K', 30, false, whoHasTheKey },
                 { 'D', 180, true, whatADumpHolds } },
               { { "die", dieAt }, { "unwrap", unwrapIt }, { "crash", crash }, { "hold", hold }, { "keep", keep }, { "visit", visit } });
}
