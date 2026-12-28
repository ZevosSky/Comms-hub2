/**
 * @file disk_lab.cpp
 * @brief Asks a real Windows and the real Edge WebView2 what lies on the disk of an app like Comms Hub, who can read it, and whether a
 *        profile can be one encrypted file while its app sleeps. Nothing in it is a test of the app: the log is the result.
 *
 * Who asks, for how long, how to read the lines, and why this program can look at nothing but what it has made itself: see Lab.h.
 *
 * QUESTIONS (disk_lab.exe [letters]; without letters all of them, in about eight minutes)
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
 *  T  What that costs, by the size and the number of the files, with files flushed by eight threads, by one, and by nobody. Whether the virus
 *     scanner was on while it was measured is in the log of the workflow.
 *     Decides when to flush: within the limits before the folder is used, else afterwards in the background.
 *  X  What a crash does to it. This program is ended at every single step of putting away and of getting back. And what a file does that
 *     somebody else has open, and an encrypted file that somebody has changed.
 *  Y  What the order has to stand: an older Comms Hub was used in between, Edge writes once more, Edge makes the folder anew.
 *     X and Y must lose nothing, or nothing is put away until that is repaired.
 *  R  Rights. Who else may read a new folder in %LOCALAPPDATA%, and one in the root of the disk? Does Edge work in a folder that is for this
 *     user and the system only? Decides whether the app sets such rights itself.
 *  K  Can another program of the user open what CryptProtectData gave this one? We expect that it can, and the README says so.
 *  D  Dumps. A page crashes, and then a program that shows pages, with and without WerSetFlags(NOHEAP). Is there a dump, and what of the
 *     page is in it? Decides whether the app has to delete Edge's dumps at its start.
 *
 * WHAT A CONTROL MEANS
 *  - W: the search has to find a plain file and a wide one, and the names of cookies, which are never encrypted. Else "nothing" means nothing.
 *  - S: with nothing put back everything must be lost, or Edge had kept it somewhere else.
 *  - X: the wrong order ("deleted before it was decided") must lose something, or the lab would not notice a loss.
 */
#include "Lab.h"
#include "SealedFolder.h"

#include <charconv>

using namespace lab;

namespace
{

constexpr double FreeMs = 20'000;    ///< The longest wait until Edge lets go of a profile.
constexpr double BackMs = 1'000;     ///< Getting back 1500 files of 50 MB.
constexpr double Back50Ms = 500;     ///< The same in 200 files.
constexpr double Back200Ms = 2'000;  ///< 200 MB.
constexpr double CostMs = 150'000;   ///< No new measurement after this.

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

/**
 * Who has it open, asked of the file system (FileProcessIdsUsingFileInformation, documented for drivers). Only the attributes are
 * opened for that, which stands in nobody's way. Not set: this system does not say.
 */
std::optional<bool> isTakenByAsking(const std::wstring& path)
{
    using Query = LONG (NTAPI*)(HANDLE, void*, void*, ULONG, int);
    static const auto query = function<Query>(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationFile");
    const File file(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING);
    struct Users { ULONG count; ULONG_PTR processes[512]; } users {};
    ULONG_PTR status[2] {};
    constexpr int ProcessIdsUsingFile = 47;
    if (!file || !query || query(file.get(), status, &users, sizeof users, ProcessIdsUsingFile) != 0) { return std::nullopt; }
    for (ULONG n = 0; n < users.count && n < 512; ++n) { if (users.processes[n] != GetCurrentProcessId()) { return true; } }
    return false;
}

/** The files of a folder that somebody has open. */
std::vector<std::string> held(const std::wstring& folder)
{
    std::vector<std::string> names;
    for (const std::wstring& name : filesIn(folder))
    {
        const std::wstring path = folder + L"\\" + name;
        const auto isTaken = isTakenByAsking(path);
        if (isTaken ? *isTaken : isTakenByOpening(path)) { names.push_back(narrow(name)); }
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
                if (isTakenByAsking(path)) { ++asking; }
                // Edge goes on working and may open or close one between the two questions. Then they agree the next time.
                const bool agrees = waitFor([&] { return isTakenByAsking(path).value_or(isTakenByOpening(path)) == isTakenByOpening(path); }, 1'000);
                differ += agrees ? 0 : 1;
            }
            decides("who has a file open can be asked without opening it", asking > 0 && differ == 0,
                    std::format("asked for {} files, the opening says something else for {}", asking, differ));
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

void putAway()
{
    const Server server;
    struct Way { const char* words; bool goesOn; bool restores; bool changes; };
    const Way ways[] = {
        { "browser ended", false, true, false },
        { "browser goes on with another app", true, true, false },
        { "browser goes on with another app, once more", true, true, false },
        { "nothing is put back", true, false, false },
        { "one byte was changed", true, true, true },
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

        sealing::Folder store { .live = profile, .box = folder + L"\\app.sealed" };
        double from = now();
        const bool isAway = store.seal();
        const double away = now() - from;
        for (int round = 0; round < 50 && store.empty() > 0; ++round) { pause(100); }
        const Scan hidden = scan(folder, marker);
        const auto trouble = [&] { return store.trouble.empty() ? "" : ", trouble: " + narrow(store.trouble); };
        const std::string details = std::format("free after {}, put away in {:.0f} ms, {} files deleted later{}, readable then: {}", took(free), away,
                                                store.left, trouble(), hidden.words());
        control(std::format("{}: there was something to find before", way.words), wasThere);
        if (way.restores && !way.changes)
        {
            decides(std::format("{}: put away, and nothing can be found any more", way.words), isAway && hidden.found.empty(), details);
        }
        if (way.goesOn && !way.changes)
        {
            pause(12'000);
            const auto anew = filesIn(profile);
            decides(std::format("{}: Edge makes no cookie file anew while the profile is away", way.words), !store.counts(),
                    anew.empty() ? "nothing" : std::format("{} files, such as {}", anew.size(), narrow(anew.front())));
        }
        if (way.changes)
        {
            std::string text = readAll(store.box).value_or("?");
            text[text.size() / 2] ^= 1;
            writeAll(store.box, text);
            const bool isRefused = !store.unseal();
            control("a changed file is refused, and leaves nothing half written", isAway && isRefused && scan(folder, marker).found.empty());
            continue;
        }
        from = now();
        const bool isBack = way.restores && store.unseal();
        const double opening = now() - from;
        if (!browser) { browser = std::make_unique<Browser>(folder); }
        from = now();
        page = browser->open(L"app");
        const double opened = now() - from;
        const Back back(page->visit(server.address("/look")), marker);
        if (way.restores)
        {
            decides(std::format("{}: every store that lasts is back", way.words), isBack && back.hasAll(LastingStores),
                    std::format("got back in {:.0f} ms, page after {:.0f} ms, {}{}", opening, opened, back.words, trouble()));
        }
        else { control("with nothing put back everything is lost", back.found.empty(), back.words); }
        page->close();
        other.reset();
    }
}

// ------------------------------------------------------------------------------------------------- T, X and Y: without Edge

void fill(const std::wstring& folder, int files, std::size_t bytes)
{
    CreateDirectoryW(longPath(folder).c_str(), nullptr);
    std::string data(bytes, '\0');
    for (int n = 0; n < files; ++n)
    {
        const std::wstring below = folder + L"\\" + std::to_wstring(n / 20);
        CreateDirectoryW(longPath(below).c_str(), nullptr);
        BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        writeAll(below + L"\\" + std::to_wstring(n) + L".ldb", std::string_view(data).substr(0, n % 7 == 0 ? bytes / 3 : bytes));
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

/** A folder of random files. The first of them stands for the cookies. */
sealing::Folder pretended(const std::wstring& name) { return { .live = fresh(name), .box = home() + L"\\" + name + L".sealed", .proof = L"0\\0.ldb" }; }

void whatItCosts()
{
    struct Case { int megabytes; int files; int flushers; double limit; }; // Without a limit it is only to see.
    static constexpr Case cases[] { // What decides something comes first, in case the time is up.
        { 50, 200, 8, Back50Ms }, { 50, 1500, 8, BackMs }, { 200, 400, 8, Back200Ms },
        { 50, 200, 0, Back50Ms }, { 50, 1500, 0, BackMs }, { 200, 400, 0, Back200Ms },
        { 5, 60, 8, 0 }, { 50, 1500, 1, 0 }, { 50, 5000, 8, 0 },
    };
    const double begin = now();
    for (const Case& one : cases)
    {
        std::vector<double> in;
        std::vector<double> out;
        bool isSame = true;
        for (int round = 0; round < (one.limit > 0 ? 3 : 1) && now() - begin < CostMs; ++round)
        {
            sealing::Folder store = pretended(L"cost");
            store.flushers = one.flushers;
            fill(store.live, one.files, static_cast<std::size_t>(one.megabytes) * 1'100'000 / static_cast<std::size_t>(one.files));
            const std::string before = sum(store.live);
            double from = now();
            const bool isAway = store.seal();
            in.push_back(now() - from);
            from = now();
            const bool isBack = store.unseal();
            out.push_back(now() - from);
            isSame = isSame && isAway && isBack && sum(store.live) == before;
            store.forget();
        }
        const std::string words = std::format("{} MB in {} files, {}", one.megabytes, one.files,
                                              one.flushers == 0 ? "nobody flushes" : one.flushers == 1 ? "one thread flushes" : "eight threads flush");
        if (in.empty()) { answer(words, "no time left"); continue; }
        std::ranges::sort(in);
        std::ranges::sort(out);
        const double middle = out[out.size() / 2];
        const std::string seen = std::format("got back in {:.0f} ms ({:.0f} to {:.0f}), put away in {:.0f} ms", middle, out.front(), out.back(),
                                             in[in.size() / 2]);
        if (one.limit > 0) { decides(std::format("{}: back within {:.0f} ms", words, one.limit), middle <= one.limit, seen); }
        else { answer(words, seen); }
        control(words + ": every byte is back", isSame);
    }
}

/** In the program that is ended: puts away or gets back, and ends itself at the given step. 0: it got through. */
int dieAt(const std::vector<std::string>& words)
{
    int last = 0;
    if (words.size() != 2 || std::from_chars(words[1].data(), words[1].data() + words[1].size(), last).ec != std::errc()) { return NoSuchRole; }
    int count = 0;
    sealing::Folder store { .live = home() + L"\\crash", .box = home() + L"\\crash.sealed", .proof = L"0\\0.ldb",
                            .step = [&] { if (++count == last) { TerminateProcess(GetCurrentProcess(), 77); } } };
    return (words[0] == "back" ? store.unseal() : store.seal(words[0] != "careless")) ? 0 : 1;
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
            sealing::Folder store = pretended(L"crash");
            store.forget();
            fill(store.live, 9, 700'000);
            const std::string before = sum(store.live);
            if (way.role == "back" && !store.seal()) { ++stuck; }
            const auto code = another(std::format("die {} {}", way.role, step));
            isThrough = code == 0;
            if (isThrough) { break; }
            ++steps;
            // As the next start of the program would.
            store.tidy();
            if (code != 77 || !store.unseal()) { ++stuck; }
            if (sum(store.live) != before) { ++lost; }
        }
        const std::string seen = std::format("{} steps, {} times something was lost, {} times something did not work", steps, lost, stuck);
        if (way.role == "careless") { control(way.words + ": that must lose something", lost > 0, seen); }
        else { decides(way.words + ": nothing is lost", isThrough && steps > 5 && lost == 0 && stuck == 0, seen); }
    }

    sealing::Folder store = pretended(L"crash");
    store.forget();
    fill(store.live, 9, 400'000);
    writeAll(store.live + L"\\0\\large.ldb", std::string(4 * sealing::Pieces::PieceBytes, 'x') + "end"); // Some pieces hold nothing but this.
    const std::string before = sum(store.live);
    {
        const File one(store.live + L"\\0\\3.ldb", GENERIC_READ, 0, OPEN_EXISTING);
        const bool isRefused = !store.seal();
        decides("while somebody has a file open for himself nothing is put away", isRefused && !store.isSealed(), narrow(store.trouble));
    }
    decides("and nothing was touched", sum(store.live) == before, "compared");
    {
        // As a virus scanner or a backup may do it.
        const File one(store.live + L"\\0\\3.ldb", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        const bool isAway = store.seal();
        answer("while somebody only reads a file", std::format("put away: {}, files that could not be deleted: {}", yes(isAway), store.left));
    }
    store.empty();
    if (!store.isSealed()) { store.seal(); }

    // Somebody changes the encrypted file, or a disk does.
    const std::string whole = readAll(store.box).value_or("");
    int accepted = 0;
    int tries = 0;
    const auto refuses = [&](const std::string& changed)
    {
        writeAll(store.box, changed);
        ++tries;
        if (store.unseal() || exists(store.live)) { ++accepted; }
    };
    const std::size_t piece = sealing::Pieces::PieceBytes + 4 + sealing::Pieces::TagBytes;
    const bool isEnough = whole.size() > 6 * piece;
    for (std::size_t n = 0; n < 60 && isEnough; ++n)
    {
        std::string changed = whole;
        changed[n < 30 ? n * 7 : (whole.size() - 1) / 29 * (n - 30)] ^= 1; // The first ones in the header, the others everywhere.
        refuses(changed);
    }
    for (std::size_t n = 0; n < 20 && isEnough; ++n) { refuses(whole.substr(0, whole.size() / 20 * n)); }
    refuses(whole + "x");
    // Two pieces have changed places.
    std::uint32_t header = 0;
    if (isEnough) { std::memcpy(&header, whole.data() + 8, sizeof header); }
    for (std::size_t at = 12 + header; isEnough && at + 2 * piece < whole.size(); at += piece)
    {
        refuses(whole.substr(0, at) + whole.substr(at + piece, piece) + whole.substr(at, piece) + whole.substr(at + 2 * piece));
    }
    decides("an encrypted file that was changed, cut off or put in another order is refused", isEnough && accepted == 0,
            std::format("{} of {} accepted", accepted, tries));
    writeAll(store.box, whole);
    const bool isBack = store.unseal();
    control("the unchanged one gives everything back", isBack && sum(store.live) == before, narrow(store.trouble));
}

void whatTheOrderStands()
{
    constexpr auto First = "the first sign-in";
    constexpr auto Newer = "a newer sign-in";
    const auto anew = [&](sealing::Folder& store, const char* signIn)
    {
        fill(store.live, 9, 200'000);
        writeAll(store.live + L"\\0\\token.log", signIn);
    };
    const auto written = [](const sealing::Folder& store) { return readAll(store.live + L"\\0\\token.log").value_or("nothing"); };
    const auto leftover = [](const sealing::Folder& store) // What Edge may write after the end.
    {
        CreateDirectoryW(store.live.c_str(), nullptr);
        writeAll(store.live + L"\\History-journal", "rest");
    };
    {
        // An older version knows nothing of the encrypted file. It makes the profile anew, and the user signs in there.
        sealing::Folder store = pretended(L"older");
        anew(store, First);
        const bool isAway = store.seal() && !exists(store.live);
        anew(store, Newer);
        store.tidy();
        const bool isBack = store.unseal();
        decides("a sign-in made with an older Comms Hub in between is kept", isAway && isBack && written(store) == Newer, written(store));
    }
    {
        // He may be refused, but may not believe that it was written.
        sealing::Folder store = pretended(L"late");
        anew(store, First);
        bool isLate = false;
        store.meanwhile = [&] { isLate = static_cast<bool>(File(store.live + L"\\0\\token.log", GENERIC_WRITE, FILE_SHARE_READ, OPEN_EXISTING)); };
        const bool isAway = store.seal();
        const bool isBack = store.unseal();
        decides("nobody can write to a folder that is being put away", isAway && !isLate && isBack && written(store) == First, written(store));
    }
    {
        // As on a full disk: it cannot be finished, here because somebody holds a file. And Edge has made the folder anew.
        sealing::Folder store = pretended(L"stuck");
        anew(store, First);
        std::unique_ptr<File> scanner;
        store.meanwhile = [&]
        {
            scanner = std::make_unique<File>(store.rest() + L"\\0\\3.ldb", GENERIC_READ, 0, OPEN_EXISTING);
            leftover(store);
        };
        const bool isAway = store.seal();
        const bool isThere = store.counts();
        scanner.reset();
        store.tidy();
        const bool isBack = store.unseal();
        decides("what could not be put away is still there", !isAway && isBack && written(store) == First,
                std::format("{}, at once: {}", written(store), yes(isThere)));
    }
    {
        sealing::Folder store = pretended(L"anew");
        anew(store, First);
        const bool isAway = store.seal() && !exists(store.live);
        leftover(store);
        store.tidy();
        const bool isBack = store.unseal();
        decides("a folder that Edge made anew, without cookies, does not hide the encrypted file", isAway && isBack && written(store) == First,
                written(store));
    }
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

const sealing::Bytes Secret(32, 7); ///< What the lab wraps: no key of anything.

/** In the other program. */
int unwrapIt(const std::vector<std::string>&)
{
    const std::string text = readAll(home() + L"\\key.bin").value_or("");
    return sealing::unwrap(sealing::Bytes(text.begin(), text.end()), sealing::Purpose) == Secret ? 0 : 1;
}

void whoHasTheKey()
{
    onlyAsOrdinaryUser();
    const double from = now();
    auto wrapped = sealing::wrap(Secret, sealing::Purpose);
    const double wrapping = now() - from;
    if (!wrapped) { control("CryptProtectData works", false, std::format("error {}", GetLastError())); return; }
    writeAll(home() + L"\\key.bin", { reinterpret_cast<const char*>(wrapped->data()), wrapped->size() });
    answer("another program of this user can unwrap it", std::format("{}, wrapped in {:.1f} ms", yes(another("unwrap") == 0), wrapping));
    control("not with another purpose", !sealing::unwrap(*wrapped, "something else"));
    (*wrapped)[wrapped->size() - 30] ^= 1;
    control("not when it was changed", !sealing::unwrap(*wrapped, sealing::Purpose));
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
    return run(count, values, 12,
               { { 'W', 90, true, whatLiesWhere },
                 { 'O', 120, true, whoHasItOpen },
                 { 'S', 300, true, putAway },
                 { 'T', 240, false, whatItCosts },
                 { 'X', 120, false, whatACrashDoes },
                 { 'Y', 30, false, whatTheOrderStands },
                 { 'R', 90, true, whoMayRead },
                 { 'K', 30, false, whoHasTheKey },
                 { 'D', 180, true, whatADumpHolds } },
               { { "die", dieAt }, { "unwrap", unwrapIt }, { "crash", crash } });
}
