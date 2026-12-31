/**
 * @file SealedProfile.cpp
 * @brief See SealedProfile.h.
 *
 * WHICH FOLDERS HAVE THE MANY FILES, and what becomes of them (read in Chromium's sources in December 2026):
 *  - `Cache\Cache_Data`, the network cache: `index` and `data_0` to `data_3`, which change all the time, and one `f_000123` for everything
 *    over 16 KB. It fills up to its limit of 64 MB, which is up to a thousand files. It holds answers of the services, so it is encrypted.
 *    Without it the app loads all of its scripts again and compiles them again, because a compiled script counts only together with its entry
 *    here. One missing `f_` is an error on the page, and one full of zeros is taken for the answer: nobody checks them.
 *  - `Service Worker\CacheStorage` and `ScriptCache`: one `0123456789abcdef_0` for each entry, with a check sum. Encrypted as well. An app
 *    believes that what it has put there is there. A worker without its script is thrown out, and with it goes its permission to push.
 *  - `Code Cache`, compiled scripts: many files, but no answers and no sign-ins. It lies beside, under another name.
 */
#include "vault/SealedProfile.h"

#include <QFile>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <system_error>
#include <thread>
#include <utility>

namespace hub
{

using disk::File;
using disk::Path;
using For = disk::File::For;

/** Nobody has signed in where there is none, and Edge makes it with the profile. */
const Path SealedProfile::Proof { "Network/Cookies" };
/** While Edge writes to it, or was ended by force, the end of it can be in the second one. */
constexpr std::array CookieFiles { "Network/Cookies", "Network/Cookies-journal", "Network/Cookies-wal" };
/** Not encrypted but only renamed: compiled scripts and shaders, and the addresses of the scripts. Edge makes them anew if they are gone. */
const std::vector<Path> SealedProfile::Code { "Code Cache", "GPUCache", "DawnGraphiteCache", "DawnWebGPUCache", "ShaderCache" };

namespace
{

constexpr std::size_t ReadBytes = 256 * 1024;
/** What the threads have not written yet may take this much memory. */
constexpr std::size_t MostWaiting = 16 * 1024 * 1024;
constexpr auto LookPause = std::chrono::milliseconds(100);
constexpr int MostLooks = 20;
constexpr int LongestPauseMs = 2560;                        ///< See disk::moveSurely().

/** As it stands in the encrypted file. */
std::u16string nameOf(const Path& path)
{
#ifdef _WIN32
    std::u16string name(path.native().begin(), path.native().end()); // Windows takes any 16 bits for a letter, so nothing is converted.
    std::ranges::replace(name, u'\\', u'/');
    return name;
#else
    return QFile::decodeName(path.c_str()).toStdU16String();
#endif
}

Path pathOf(const std::u16string& name)
{
#ifdef _WIN32
    return Path(std::wstring(name.begin(), name.end()));
#else
    return Path(QFile::encodeName(QString::fromStdU16String(name)).toStdString());
#endif
}

Path with(const QString& beside, const char* ending) { return pathOf(beside.toStdU16String()) += ending; }

/** We have written them ourselves. Still, nothing may ever land anywhere else. */
bool isBelow(const std::u16string& name)
{
    const std::u16string padded = u'/' + name + u'/';
    return padded.find(u"//") == padded.npos && padded.find(u"/../") == padded.npos && name.find(u'\\') == name.npos && name.find(u':') == name.npos;
}

std::u16string folderOf(const std::u16string& name)
{
    const auto end = name.rfind(u'/');
    return end == name.npos ? std::u16string() : name.substr(0, end);
}

using Clock = std::chrono::steady_clock;

/** Of all threads together, in nanoseconds. */
struct Tally
{
    std::atomic<std::int64_t> reading = 0;
    std::atomic<std::int64_t> opening = 0;
    std::atomic<std::int64_t> writing = 0;
    std::atomic<std::int64_t> handingOver = 0;
    std::atomic<std::int64_t> closing = 0;
    std::atomic<std::int64_t> renaming = 0;
};

template <class Work>
auto timed(std::atomic<std::int64_t>& into, const Work& work)
{
    const auto from = Clock::now();
    auto result = work();
    into += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - from).count();
    return result;
}

double msOf(std::int64_t nanoseconds) { return double(nanoseconds) / 1e6; }

double msSince(Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); }

/** A file to be written. Of a large one only its end is left. */
struct Job
{
    Path to;
    disk::Time changed = 0;
    bool isToDisk = false;
    SealedReader::Part part {};
    std::unique_ptr<File> open {};
};

/**
 * Files are written side by side. Each takes a millisecond or two on a Windows with a virus scanner, however small it is, and next to
 * nothing of that is work of ours.
 */
class Crew
{
public:
    Crew(int threads, Tally& tally, std::function<void()> written) : m_tally(tally), m_written(std::move(written))
    {
        for (int n = 1; n < threads; ++n)
        {
            try { m_threads.emplace_back([this] { work(); }); }
            catch (const std::system_error&) { break; }     // Then it takes longer.
        }
    }
    ~Crew() { finish(); }
    Crew(const Crew&) = delete;
    Crew& operator=(const Crew&) = delete;

    /** False: one of them did not work, and no more is needed. Waits while there is too much to do. */
    bool give(Job job)
    {
        if (m_threads.empty()) { return isGood() && run(job); }
        std::unique_lock lock(m_mutex);
        m_changed.wait(lock, [this] { return m_waiting < MostWaiting || m_error; });
        if (m_error) { return false; }
        m_waiting += job.part.bytes;
        m_jobs.push_back(std::move(job));
        lock.unlock();
        m_changed.notify_all();
        return true;
    }
    /** All are written and closed, or nobody has any of them open any more. */
    bool finish()
    {
        {
            const std::lock_guard lock(m_mutex);
            m_isOver = true;
        }
        m_changed.notify_all();
        for (std::thread& one : m_threads) { one.join(); }
        m_threads.clear();
        return isGood();
    }
    bool fail(const Path& where, int error)
    {
        const std::lock_guard lock(m_mutex);
        if (!m_error) { m_error = error; m_where = where; }
        return false;
    }
    int error() const { return m_error; }                   ///< After finish(), like where().
    const Path& where() const { return m_where; }

private:
    bool isGood()
    {
        const std::lock_guard lock(m_mutex);
        return !m_error;
    }
    void work()
    {
        for (std::unique_lock lock(m_mutex);;)
        {
            m_changed.wait(lock, [this] { return !m_jobs.empty() || m_isOver; });
            if (m_jobs.empty()) { return; }
            Job job = std::move(m_jobs.front());
            m_jobs.pop_front();
            const bool isNeeded = !m_error;
            lock.unlock();
            const std::size_t bytes = job.part.bytes;
            if (isNeeded) { run(job); }
            job.part = {};
            job.open.reset();
            lock.lock();
            m_waiting -= bytes;
            m_changed.notify_all();
        }
    }
    bool run(Job& job)
    {
        std::unique_ptr<File> file = std::move(job.open);
        if (!file)
        {
            file = timed(m_tally.opening, [&] { return std::make_unique<File>(job.to, For::Making); });
            if (!*file || !timed(m_tally.writing, [&] { return file->write(job.part.data, job.part.bytes); })) { return fail(job.to, file->error()); }
        }
        const bool isWhole = timed(m_tally.writing, [&] { return file->setTime(job.changed); })
                          && (!job.isToDisk || timed(m_tally.handingOver, [&] { return file->handOver(); }))
                          && timed(m_tally.closing, [&] { return file->close(); });
        if (!isWhole) { return fail(job.to, file->error()); }
        m_written();
        return true;
    }

    Tally& m_tally;
    const std::function<void()> m_written;
    std::vector<std::thread> m_threads;
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::deque<Job> m_jobs;
    std::size_t m_waiting = 0;
    bool m_isOver = false;
    int m_error = 0;
    Path m_where;
};

template <class T>
bool add(SealedWriter& writer, T number) { return writer.add(&number, sizeof number); }

} // namespace

bool SealedProfile::isWrittenOnce(const Path& name)
{
    const std::u16string whole = nameOf(name);
    const std::u16string_view file = std::u16string_view(whole).substr(whole.rfind(u'/') + 1);
    const auto isNumber = [](std::u16string_view text)
    {
        return std::ranges::all_of(text, [](char16_t c) { return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f'); });
    };
    // Of the network cache. Then one for each entry of the other caches: "_s" is written bit by bit.
    if (file.starts_with(u"f_")) { return file.size() >= 8 && isNumber(file.substr(2)); }
    return file.size() == 18 && file[16] == u'_' && (file[17] == u'0' || file[17] == u'1') && isNumber(file.substr(0, 16));
}

SealedProfile::SealedProfile(const Places& places, MasterKeys keys)
    : m_keys(std::move(keys)), m_live(pathOf(places.folder.toStdU16String())), m_sealed(with(places.beside, ".sealed")),
      m_rest(with(places.beside, ".rest")), m_new(with(places.beside, ".new")), m_coming(with(places.beside, ".coming")),
      m_open(with(places.beside, ".open")), m_code(with(places.beside, ".code")), m_over(with(places.beside, ".over")),
      m_failed(with(places.beside, ".failed")), m_damaged(with(places.beside, ".damaged")), m_slow(with(places.beside, ".slow")),
      m_beside(with(places.folder, ".coming"))
{
}

bool SealedProfile::fail(const Path& what, int error)
{
    m_error = error;
    m_why = QString::fromStdU16String(nameOf(what.filename())).toStdString() + ": " + disk::words(error);
    return false;
}

SealedProfile::Result SealedProfile::failed(Outcome outcome) const
{
    if (disk::isFull(m_error)) { return { Outcome::NoRoom, m_needed, QString::fromStdString(m_why) }; }
    return { outcome, 0, QString::fromStdString(m_why) };
}

SealedProfile::Result SealedProfile::failed(const SealedReader& reader, const Path& what)
{
    switch (reader.problem())
    {
    case SealedReader::Problem::None:                       // Then it was the disk that it should go to, or it holds what we never write.
        if (m_error == 0) { return { Outcome::Damaged, 0, {} }; }
        break;
    case SealedReader::Problem::Disk:
        fail(what, reader.error());
        if (disk::isBroken(m_error)) { return { Outcome::Damaged, 0, {} }; } // To try again for ever is no way on.
        break;
    case SealedReader::Problem::Damaged: return { Outcome::Damaged, 0, {} };
    case SealedReader::Problem::NoKey: return { Outcome::NoKey, 0, {} };
    }
    return failed();
}

bool SealedProfile::needsGettingBack() const
{
    if (counts()) { return !m_isKnown && (disk::exists(m_open) || disk::exists(m_sealed)); }
    return disk::exists(m_sealed) || restCounts() || disk::exists(m_open);
}

std::uint64_t SealedProfile::bytes() const
{
    std::vector<disk::Entry> found;
    static_cast<void>(disk::list(m_live, found));
    return std::accumulate(found.begin(), found.end(), std::uint64_t(0), [](std::uint64_t sum, const disk::Entry& entry) { return sum + entry.size; });
}

/** Whatever has the name of a folder and cannot be looked into counts as well. An empty one says nothing about anybody. */
bool SealedProfile::hasFiles(const Path& folder)
{
    if (!disk::exists(folder) || disk::isLink(folder)) { return false; }
    std::vector<disk::Entry> found;
    return disk::list(folder, found) != 0 || !std::ranges::all_of(found, &disk::Entry::isFolder);
}

bool SealedProfile::isReadable() const
{
    // Cookies without ours beside the encrypted file are the browser's. If nobody can say, they may be the newer ones, unless we were here since.
    const bool isLive = hasCookies() ? counts() || (!m_hasSlept && !isMarked(m_live)) : disk::exists(m_sealed) && hasFiles(m_live);
    const std::initializer_list<const Path*> others { &m_rest, &m_coming, &m_beside, &m_over, &m_failed };
    return isLive || std::ranges::any_of(others, [](const Path* folder) { return hasFiles(*folder); });
}

// ------------------------------------------------------------------------------------------------------------------- our cookie

namespace
{

/** Finds a word that comes in pieces. */
class Search
{
public:
    bool isIn(const void* data, std::size_t bytes)
    {
        m_text.append(static_cast<const char*>(data), bytes);
        const bool isFound = m_text.find(MarkHost) != m_text.npos;
        const std::size_t kept = std::min(m_text.size(), MarkHost.size() - 1);
        m_text.erase(0, m_text.size() - kept);
        return isFound;
    }

private:
    std::string m_text;
};

} // namespace

std::optional<bool> SealedProfile::isMarked(const Path& folder, For how)
{
    bool isWhole = true;
    ClearBytes part(ReadBytes);
    for (const char* const name : CookieFiles)
    {
        File file(folder / name, how);
        if (!file) { isWhole = isWhole && !disk::exists(folder / name); continue; }
        Search search;
        std::size_t got = 0;
        do
        {
            if (!file.read(part.data(), part.size(), got)) { isWhole = false; break; }
            if (search.isIn(part.data(), got)) { return true; }
        } while (got == part.size());
    }
    return isWhole ? std::optional(false) : std::nullopt;
}

std::optional<bool> SealedProfile::isMarkedInside(const Path& sealed)
{
    step(Step::Searched);
    SealedReader reader(sealed, m_keys);
    Index index;
    bool isFound = false;
    Search search;
    const auto look = [&](const Item& item, const SealedReader::Part& part, bool isFirst, bool)
    {
        if (isFirst) { search = {}; }
        const Path name = pathOf(item.name);
        const bool isOne = std::ranges::any_of(CookieFiles, [&name](const char* one) { return name == Path(one); });
        isFound = isOne && search.isIn(part.data, part.bytes);
        return !isFound;
    };
    if (readIndex(reader, index)) { readContents(reader, index, look); }
    if (isFound) { return true; }
    switch (reader.problem())
    {
    case SealedReader::Problem::Disk:
        if (disk::isBroken(reader.error())) { break; }
        fail(sealed, reader.error());
        return std::nullopt;
    case SealedReader::Problem::NoKey:
        m_error = 0;
        m_why = "what it was made of needs another key";
        return std::nullopt;
    case SealedReader::Problem::None:
    case SealedReader::Problem::Damaged: break;             // Nobody gets anything out of that one.
    }
    return false;
}

std::optional<bool> SealedProfile::isWorse(const Path& folder)
{
    // Once. Should a later Edge refuse our cookie, everything after that would be thrown away again and again.
    if (!disk::exists(m_open) || disk::exists(m_failed)) { return false; }
    const std::optional<bool> isHere = isMarked(folder);
    if (!isHere) { fail(Proof, disk::InUse); return std::nullopt; }
    return *isHere ? false : isMarkedInside(m_open);
}

// ------------------------------------------------------------------------------------------------------------------ putting away

/** The renaming comes first, see WHO HAS IT. So nothing can change while it is read. */
SealedProfile::Result SealedProfile::putAway(const std::function<bool()>& goOn)
{
    if (m_keys.empty()) { return { Outcome::NoKey, 0, {} }; }
    const auto isAway = [&]() -> Result
    {
        Result away;
        if (!disk::exists(m_sealed) && !disk::exists(m_open)) { away.outcome = Outcome::NotNow; } // There is none yet.
        // Only under this name it counts whatever the browser makes.
        else if (const int error = disk::exists(m_sealed) ? 0 : disk::moveSurely(m_open, m_sealed)) { fail(m_open, error); return refused(); }
        away.isRestLeft = clearAway(goOn);
        return away;
    };
    if (isHalfway() && !takeBack()) { return refused(); }   // The last one could not undo what it had begun.
    if (!counts()) { return isAway(); }
    // Somebody keeps this profile elsewhere. Only the link could be moved and deleted, and all the files would stay readable.
    if (disk::isLink(m_live)) { fail(m_live, disk::OnlyALink); return failed(); }
    if (!m_isKnown && !isSettled())                         // Then check() reads the cookies.
    {
        step(Step::Asked);
        if (disk::isTaken(m_live / Proof)) { fail(Proof, disk::InUse); return failed(Outcome::NotNow); }
    }
    check();
    if (!counts()) { return isAway(); }                     // It was not the right one.
    if (wipeFolder(m_rest) > 0) { fail(m_rest, disk::InUse); return failed(Outcome::NotNow); }
    step(Step::Emptied);
    // An old one may not win over the folder that is renamed next.
    if (const int error = disk::exists(m_sealed) ? disk::move(m_sealed, m_open) : 0) { fail(m_sealed, error); return failed(); }
    step(Step::PutAside);
    if (const int error = disk::moveSurely(m_live, m_rest)) // A virus scanner may be in it for a moment.
    {
        fail(m_live, error);
        return refused();
    }
    step(Step::Taken);
    m_isKnown = false;                                      // What the browser makes in its place now is something else.
    const std::optional<bool> isLost = isWorse(m_rest);
    if (isLost == true && preferTheOneBefore()) { return isAway(); }
    if (isLost != false)
    {
        const Result notYet = refused();
        m_isKnown = takeBack();
        return notYet;
    }
    wipeFolder(m_code);
    moveCode(m_rest, m_code);
    step(Step::CodeMoved);

    Result result = write(goOn);
    if (const int error = result.outcome == Outcome::Done ? disk::moveSurely(m_new, m_sealed) : 0) // THE DECISION.
    {
        fail(m_sealed, error);
        result = failed();
    }
    if (result.outcome != Outcome::Done)
    {
        if (result.outcome == Outcome::Failed && disk::isInUse(m_error)) { result.outcome = Outcome::NotNow; }
        result.hasWritten = true;
        disk::remove(m_new, false);
        m_isKnown = takeBack();                             // If somebody is in its way, it counts all the same, and whoever comes next tries again.
        return result;
    }
    step(Step::Sealed);
    m_hasSlept = true;
    disk::remove(m_open, false);
    wipeFolder(m_failed);
    step(Step::OldDeleted);
    result.isRestLeft = clearAway(goOn);
    return result;
}

SealedProfile::Result SealedProfile::write(const std::function<bool()>& goOn)
{
    std::vector<disk::Entry> found;
    Path where;
    if (const int error = disk::list(m_rest, found, &where)) { fail(where, error); return failed(); }
    Index index;
    std::uint64_t bytes = SpareBytes;
    for (const disk::Entry& entry : found)
    {
        if (isCode(entry.name)) { continue; }               // It could not be moved. Edge makes it anew.
        index.push_back({ nameOf(entry.name), entry.isFolder, entry.size, entry.changed });
        // On Linux a name can be something that is no text.
        if (pathOf(index.back().name) != entry.name || index.back().name.size() > 0xffff)
        {
            fail(entry.name, disk::NoSuchName);
            return failed();
        }
        bytes += entry.size;
    }
    m_needed = bytes;
    if (disk::freeBytes(m_rest) < bytes) { return { Outcome::NoRoom, bytes, {} }; }

    disk::remove(m_new, false);
    SealedWriter writer(m_new, m_keys.back());              // Checked at the end, whatever goes wrong until then.
    add(writer, std::uint32_t(index.size()));
    for (const Item& item : index)
    {
        add(writer, std::uint8_t(item.isFolder));
        add(writer, std::uint16_t(item.name.size()));
        writer.add(item.name.data(), item.name.size() * sizeof(char16_t));
        add(writer, item.size);
        add(writer, item.changed);
    }
    ClearBytes part(ReadBytes);
    for (const Item& item : index)
    {
        if (item.isFolder) { continue; }
        if (goOn && !goOn()) { return { Outcome::Stopped, 0, {} }; }
        File file(m_rest / pathOf(item.name), For::Reading);
        if (!file) { fail(pathOf(item.name), file.error()); return failed(); }
        if (item.size <= SealedFile::PieceBytes) { writer.keepTogether(std::size_t(item.size)); }
        std::uint64_t all = 0;
        for (std::size_t got = part.size(); got == part.size(); all += got)
        {
            if (!file.read(part.data(), part.size(), got)) { fail(pathOf(item.name), file.error()); return failed(); }
            writer.add(part.data(), got);
        }
        if (all != item.size) { fail(pathOf(item.name), disk::NotTheSame); return failed(); }
        step(Step::FileRead);
    }
    if (!writer.finish()) { fail(m_new, writer.error()); return failed(); }
    step(Step::Written);

    // What is deleted next cannot be asked again.
    if (!compare(m_new, index, m_rest, goOn))
    {
        if (goOn && !goOn()) { return { Outcome::Stopped, 0, {} }; }
        fail(m_new, disk::NotTheSame);
        return failed();
    }
    step(Step::Compared);
    if (goOn && !goOn()) { return { Outcome::Stopped, 0, {} }; }
    return {};
}

bool SealedProfile::compare(const Path& sealed, const Index& written, const Path& folder, const std::function<bool()>& goOn)
{
    SealedReader reader(sealed, m_keys);
    Index index;
    if (!readIndex(reader, index) || index != written) { return false; }
    std::unique_ptr<File> file;
    ClearBytes there(SealedFile::PieceBytes);
    return readContents(reader, index, [&](const Item& item, const SealedReader::Part& part, bool isFirst, bool isLast)
    {
        if (isFirst && goOn && !goOn()) { return false; }
        if (isFirst) { file = std::make_unique<File>(folder / pathOf(item.name), For::Reading); }
        return isSame(*file, part, isLast, there);
    });
}

/** Of the next part of a file. */
bool SealedProfile::isSame(File& file, const SealedReader::Part& part, bool isLast, ClearBytes& there)
{
    std::size_t got = 0;
    if (!file || !file.read(there.data(), part.bytes, got) || got != part.bytes) { return false; }
    if (part.bytes > 0 && std::memcmp(there.data(), part.data, part.bytes) != 0) { return false; }
    return !isLast || (file.read(there.data(), 1, got) && got == 0);
}

// ------------------------------------------------------------------------------------------------------------------ getting back

SealedProfile::Result SealedProfile::getBack()
{
    Result result = bringBack();
    result.hasOurs = result.outcome == Outcome::Done && !isSettled() && isMarked(m_live).value_or(false);
    return result;
}

SealedProfile::Result SealedProfile::bringBack()
{
    m_error = 0;
    // Somebody is reading the cookies, such as a virus scanner, and until then nobody can say which of them counts.
    for (int n = 0; n < MostLooks && !counts() && hasCookies() && !isMarked(m_live); ++n) { std::this_thread::sleep_for(LookPause); }
    if (!counts() && hasCookies() && !isMarked(m_live))
    {
        fail(Proof, disk::InUse);
        return failed();
    }
    if (!counts() && !disk::exists(m_sealed) && restCounts() && !takeBack()) { return failed(); }
    if (counts()) { check(); }
    if (counts()) { return {}; }                            // It can have shown that the one before it is better.
    if (!disk::exists(m_sealed))
    {
        if (!disk::exists(m_open)) { return {}; }           // An app that was never opened.
        if (const int error = disk::moveSurely(m_open, m_sealed)) { fail(m_open, error); return failed(); }
    }
    const Result result = getBackOver(m_coming);
    // Somebody has moved the profiles to another disk meanwhile, and left a link there.
    return result.outcome == Outcome::Failed && m_error == disk::OtherDisk ? getBackOver(m_beside) : result;
}

SealedProfile::Result SealedProfile::getBackOver(const Path& coming)
{
    const auto from = Clock::now();
    m_cost = {};
    m_error = 0;
    m_needed = disk::size(m_sealed) + SpareBytes;
    if (!makeWay()) { return failed(); }                    // Before all the work.
    wipeFolder(coming);
    step(Step::Begun);
    {
        SealedReader reader(m_sealed, m_keys);
        if (!unpack(reader, coming))
        {
            const Result result = failed(reader, m_sealed);
            wipeFolder(coming);
            return result;
        }
    }
    step(Step::HandedOver);
    const auto renaming = Clock::now();
    moveCode(m_code, coming);
    // THE DECISION. With more patience than elsewhere: whoever tries again writes all the files again, and a virus scanner reads all of them again.
    const int error = makeWay() ? disk::moveSurely(coming, m_live, LongestPauseMs) : m_error;
    if (error)
    {
        fail(m_live, error);
        wipeFolder(coming);
        return failed();
    }
    step(Step::Renamed);
    m_isKnown = false;
    const int held = disk::moveSurely(m_sealed, m_open);
    // Then the folder counts all the same. But without our cookie it does not at the next start, and a new sign-in in it would be lost.
    if (disk::exists(m_sealed) && !counts())
    {
        fail(m_sealed, held);
        wipeFolder(m_live);
        return failed();
    }
    m_isKnown = true;
    m_cost.renaming = msSince(renaming);
    m_cost.all = msSince(from);
    step(Step::Kept);
    noteTime();
    clearAway();                                            // An old `.rest`, too: it could be taken for the only one there is.
    return {};
}

bool SealedProfile::unpack(SealedReader& reader, const Path& into)
{
    Tally tally;
    Index index;
    const auto from = Clock::now();
    if (!readIndex(reader, index)) { return false; }
    // Each of them is made here: in one that was there already, a link could lead the files out of it.
    if (const int error = disk::makeFolder(into)) { return fail(into, error); }
    for (const Item& item : index)
    {
        const Path path = into / pathOf(item.name);
        const int error = item.isFolder ? timed(tally.opening, [&] { return disk::makeFolder(path); }) : 0;
        if (error) { return fail(path, error); }
    }

    Crew crew(way.threads, tally, [this] { step(Step::FileWritten); });
    std::unique_ptr<File> large;
    std::int64_t given = 0;
    const bool isRead = readContents(reader, index, [&](const Item& item, const SealedReader::Part& part, bool isFirst, bool isLast)
    {
        const auto begin = Clock::now();
        const Path path = into / pathOf(item.name);
        const bool isToDisk = way.flush == Flush::Everything || (way.flush == Flush::Lasting && !isWrittenOnce(path));
        Job job { path, item.changed, isToDisk };
        bool isOk = true;
        if (isFirst && isLast) { job.part = part; }
        else
        {
            if (isFirst)
            {
                large = timed(tally.opening, [&] { return std::make_unique<File>(path, For::Making); });
                if (*large) { large->expect(item.size); }
            }
            isOk = (*large && timed(tally.writing, [&] { return large->write(part.data, part.bytes); })) || crew.fail(path, large->error());
            if (isLast) { job.open = std::move(large); }
        }
        isOk = isOk && (!isLast || crew.give(std::move(job)));
        given += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count();
        return isOk;
    });
    m_cost.reading = msSince(from) - msOf(given);
    large.reset();
    if (!crew.finish()) { return fail(crew.where(), crew.error()); }
    if (!isRead) { return false; }
    step(Step::Unpacked);

    // Chromium believes its lists of what is in a cache only if the folder is not newer than they are.
    for (const Item& item : index)
    {
        m_cost.files += item.isFolder ? 0 : 1;
        m_cost.bytes += item.size;
        if (item.isFolder) { timed(tally.closing, [&] { return disk::setTime(into / pathOf(item.name), item.changed); }); }
    }
    if (way.flush != Flush::Nothing)
    {
        // One for all: the disk now writes what every one of the files has handed over.
        File last(into / Proof, For::Flushing);
        if (!last || !timed(tally.handingOver, [&] { return last.sync() && last.close(); })) { return fail(Proof, last.error()); }
    }
    if (way.isCompared && !compare(m_sealed, index, into, {})) { return fail(m_sealed, disk::NotTheSame); }
    m_cost.opening = msOf(tally.opening);
    m_cost.writing = msOf(tally.writing);
    m_cost.handingOver = msOf(tally.handingOver);
    m_cost.closing = msOf(tally.closing);
    return true;
}

SealedProfile::Result SealedProfile::giveBack()
{
    // Whatever is encrypted is deleted after this, so getBack() must not be content with a folder that has lost something.
    const std::optional<bool> isLost = counts() ? isWorse(m_live) : false;
    if (isLost == true) { static_cast<void>(goBack()); }
    if (isLost != false && counts()) { return refused(); }
    const bool wasInTheClear = counts();
    const Way before = std::exchange(way, { way.threads, Flush::Everything, true });
    Result result = getBack();
    way = before;
    if (result.outcome == Outcome::Failed && disk::isInUse(m_error)) { result.outcome = Outcome::NotNow; }
    if (result.outcome != Outcome::Done || !counts()) { return result; }
    m_isGiven = m_isGiven || !wasInTheClear;
    // Got back earlier, without waiting for the disk. Who has it open can only be a browser that is ending.
    if (wasInTheClear && !isSettled() && !toDisk(m_live)) { return failed(disk::isInUse(m_error) ? Outcome::NotNow : Outcome::Failed); }
    step(Step::GivenBack);
    return result;
}

bool SealedProfile::toDisk(const Path& folder)
{
    std::vector<disk::Entry> found;
    Path where;
    if (const int error = disk::list(folder, found, &where)) { return fail(where, error); }
    for (const disk::Entry& entry : found)
    {
        if (entry.isFolder || isCode(entry.name)) { continue; }
        File file(folder / entry.name, For::Flushing);
        if (!file || !file.handOver() || !file.close()) { return fail(entry.name, file.error()); }
    }
    File last(folder / Proof, For::Flushing);
    return (last && last.sync() && last.close()) || fail(Proof, last.error());
}

void SealedProfile::undoGiveBack()
{
    // One that was in the clear before may be newer than the file.
    if (!std::exchange(m_isGiven, false) || !counts() || !(disk::exists(m_open) || disk::exists(m_sealed))) { return; }
    moveCode(m_live, m_code);
    if (disk::exists(m_sealed)) { disk::remove(m_open, false); }
    else if (disk::move(m_open, m_sealed) != 0) { return; }
    m_isKnown = false;
    wipeFolder(m_live);                                     // The cookies first, and then the file counts.
}

/** One that takes long right after the start says nothing about waking: the PC is busy and has nothing in its memory yet. A quick one does. */
void SealedProfile::noteTime()
{
    if (m_cost.all <= SlowMs) { disk::remove(m_slow, false); }
    if (m_cost.all <= SlowMs || !m_hasSlept) { return; }
    disk::remove(m_slow, false);
    const std::string text = std::to_string(int(m_cost.all)) + " ms\n";
    File file(m_slow, For::Making);
    if (file) { static_cast<void>(file.write(text.data(), text.size())); }
}

// ------------------------------------------------------------------------------------------------- after the PC may have gone off

/** See NOT EVERYTHING IS ON THE DISK. Only files of the caches are ever written again, never one with a sign-in in it: when Windows went
 *  down, the time of a file that the browser has open may still have been the old one. */
void SealedProfile::check()
{
    if (m_isKnown) { return; }
    m_isKnown = true;
    // Ended right after the renaming, or an older Comms Hub was here in between.
    if (disk::exists(m_sealed) && disk::moveSurely(m_sealed, m_open) != 0) { return; }
    if (!disk::exists(m_open)) { return; }
    if (isWorse(m_live) == true) { static_cast<void>(goBack()); }
    if (!counts()) { return; }
    Index index;
    {
        SealedReader reader(m_open, m_keys);
        if (!readIndex(reader, index)) { return; }          // Then it is no help, and the folder is what there is.
    }
    std::vector<disk::Entry> found;
    static_cast<void>(disk::list(m_live, found));
    std::map<std::u16string, disk::Time> live;
    for (const disk::Entry& entry : found) { if (!isCode(entry.name)) { live.emplace(nameOf(entry.name), entry.changed); } }
    const auto isSameTime = [&live](const Item& item)
    {
        const auto now = live.find(item.name);
        return now != live.end() && now->second == item.changed;
    };
    Doubts doubts;
    for (const Item& item : index) { if (item.isFolder && isSameTime(item)) { doubts.untouched.emplace(item.name, item.changed); } }
    for (const Item& item : index)
    {
        if (item.isFolder || !isWrittenOnce(pathOf(item.name))) { continue; }
        // One that is missing was deleted by the browser, unless nobody has touched its folder.
        const bool isLost = !live.contains(item.name) && doubts.untouched.contains(folderOf(item.name));
        if (isLost || isSameTime(item)) { doubts.files.insert(item.name); }
    }
    repair(doubts);
}

/** Of these files, those that are not what they were. */
void SealedProfile::repair(const Doubts& doubts)
{
    std::set<std::u16string> wrong;
    std::unique_ptr<File> file;
    ClearBytes there(SealedFile::PieceBytes);
    bool isGood = true;
    const auto readOpen = [this](const std::set<std::u16string>& which, const EachPart& each)
    {
        SealedReader reader(m_open, m_keys);
        Index index;
        if (which.empty() || !readIndex(reader, index)) { return; }
        readContents(reader, index, [&](const Item& item, const SealedReader::Part& part, bool isFirst, bool isLast)
        {
            return !which.contains(item.name) || each(item, part, isFirst, isLast);
        });
    };
    readOpen(doubts.files, [&](const Item& item, const SealedReader::Part& part, bool isFirst, bool isLast)
    {
        const Path place = m_live / pathOf(item.name);
        if (isFirst) { file = std::make_unique<File>(place, For::Reading); }
        isGood = (isFirst || isGood) && isSame(*file, part, isLast, there);
        // One that somebody holds is not known to be wrong.
        if (isLast && !isGood && (*file || !disk::exists(place))) { wrong.insert(item.name); }
        if (isLast) { file.reset(); }
        return true;
    });
    // Each of them beside its place first, so that a half one never gets there.
    readOpen(wrong, [&](const Item& item, const SealedReader::Part& part, bool isFirst, bool isLast)
    {
        if (isFirst)
        {
            disk::remove(m_new, false);
            file = std::make_unique<File>(m_new, For::Making);
        }
        isGood = (isFirst ? bool(*file) : isGood) && file->write(part.data, part.bytes);
        if (!isLast) { return true; }
        isGood = isGood && file->setTime(item.changed) && file->sync() && file->close();
        file.reset();
        const Path place = m_live / pathOf(item.name);
        // An entry of a cache that is missing is better than a wrong one.
        if (!isGood || disk::moveSurely(m_new, place) != 0) { disk::remove(place, false); }
        const auto folder = doubts.untouched.find(folderOf(item.name));
        if (folder != doubts.untouched.end()) { static_cast<void>(disk::setTime(place.parent_path(), folder->second)); }
        ++m_cost.repaired;
        step(Step::Repaired);
        return true;
    });
    disk::remove(m_new, false);
}

// ------------------------------------------------------------------------------------------------------------ later, and the rest

void SealedProfile::settle()
{
    if (!m_isKnown || isSettled() || isMarked(m_live, For::Looking) == false) { return; }
    if (disk::exists(m_sealed) && disk::moveSurely(m_sealed, m_open) != 0) { return; }
    {
        // What the system has given to the disk so far goes with it.
        File file(m_open, For::Flushing);
        if (!file || !file.sync()) { return; }
    }
    disk::remove(m_open, false);
    wipeFolder(m_failed);
}

SealedProfile::Outcome SealedProfile::goBack()
{
    if (!counts() && !disk::exists(m_sealed)) { return Outcome::Failed; }
    if (counts())
    {
        if (isSettled() || disk::exists(m_failed)) { return Outcome::Failed; }
        // The browser says that our cookie is gone. If it is in the file all the same, it only did not get at that, and there is the newer sign-in.
        const std::optional<bool> isHere = isMarked(m_live);
        if (!isHere) { fail(Proof, disk::InUse); return Outcome::NotNow; }
        if (*isHere) { return Outcome::Failed; }
        // There is something to go back to. Nobody may sign in to the empty one, whatever keeps this from working.
        if (!preferTheOneBefore()) { return Outcome::NotNow; }
    }
    if (!makeWay()) { return Outcome::NotNow; }             // The browser is still ending. It is decided already, and the next try goes on here.
    wipeFolder(m_over);
    return Outcome::Done;
}

/** THE DECISION: only a renaming, so whoever is ended before or after it leaves something that counts. The folder goes after that, wherever it
 *  lies. Under this name the file counts even if the browser makes the folder anew. */
bool SealedProfile::preferTheOneBefore()
{
    if (const int error = disk::exists(m_sealed) ? 0 : disk::moveSurely(m_open, m_sealed)) { return fail(m_open, error); }
    m_isKnown = false;
    static_cast<void>(disk::makeFolder(m_failed));
    step(Step::WentBack);
    return true;
}

bool SealedProfile::setAside()
{
    return disk::moveSurely(m_sealed, m_damaged) == 0;
}

void SealedProfile::tidy()
{
    disk::remove(m_new, false);
    if (isHalfway()) { takeBack(); }                        // Ended before it was decided.
    // The folder was deleted, or an earlier Comms Hub was ended while it went back. Else what the browser makes next would count.
    else if (!hasCookies() && !disk::exists(m_sealed) && disk::exists(m_open)) { static_cast<void>(disk::moveSurely(m_open, m_sealed)); }
    clearAway();
    if (!disk::exists(m_open) && !disk::exists(m_sealed)) { wipeFolder(m_failed); } // Else it says that going back was tried.
    if (counts())
    {
        moveCode(m_code, m_live);
        wipeFolder(m_code);
    }
}

bool SealedProfile::clearAway(const std::function<bool()>& goOn)
{
    if (!isHalfway()) { wipeFolder(m_rest, goOn); }
    for (const Path* folder : { &m_coming, &m_beside, &m_over }) { wipeFolder(*folder, goOn); }
    // Only its name counts. Until December 2026 the folder itself was kept there. If our cookie is in it, it waits for the next putAway().
    if (hasFiles(m_failed) && isMarked(m_failed) == false && wipeFolder(m_failed, goOn) == 0) { static_cast<void>(disk::makeFolder(m_failed)); }
    // What the browser has made where the folder was. getBack() would do the same.
    if (disk::exists(m_live) && disk::exists(m_sealed) && !counts() && makeWay()) { wipeFolder(m_over, goOn); }
    return isReadable();
}

bool SealedProfile::forget()
{
    // The encrypted ones last: as long as one of them is there, whoever is interrupted here finds something to go on with.
    for (const Path* folder : { &m_rest, &m_coming, &m_beside, &m_over, &m_code, &m_failed }) { wipeFolder(*folder); }
    const std::initializer_list<const Path*> files { &m_new, &m_damaged, &m_slow, &m_open, &m_sealed };
    for (const Path* file : files) { disk::remove(*file, false); }
    const std::initializer_list<const Path*> all { &m_rest, &m_coming, &m_beside, &m_over, &m_code, &m_failed,
                                                   &m_new, &m_damaged, &m_slow, &m_open, &m_sealed };
    return std::ranges::none_of(all, [](const Path* path) { return disk::exists(*path); });
}

bool SealedProfile::erase()
{
    const bool isGone = forget();
    return wipeFolder(m_live) == 0 && isGone;
}

bool SealedProfile::isCode(const Path& name) { return std::ranges::find(Code, *name.begin()) != Code.end(); }

/** What `to` has of that is the newer one. */
void SealedProfile::moveCode(const Path& from, const Path& to)
{
    if (disk::isLink(m_code)) { return; }                   // Not ours, whatever is in there.
    for (const Path& name : Code)
    {
        if (!disk::exists(from / name) || disk::exists(to / name)) { continue; }
        if (to == m_code) { static_cast<void>(disk::makeFolder(to)); }
        static_cast<void>(disk::move(from / name, to / name)); // Edge makes it anew.
    }
    if (from == m_code) { disk::remove(m_code, true); }     // Only when it is empty.
}

/** What Edge has written after the end is in the way. There is no sign-in in it. As long as nobody can say that, it stays. */
bool SealedProfile::makeWay()
{
    if (!disk::exists(m_live))
    {
        // Somebody has tidied up there, or copied everything but the empty folders.
        if (const Path parent = m_live.parent_path(); !disk::exists(parent)) { static_cast<void>(disk::makeFolder(parent)); }
        return true;
    }
    if (hasCookies() && isMarked(m_live) != false) { return fail(Proof, disk::InUse); }
    wipeFolder(m_over);
    int error = disk::moveSurely(m_live, m_over);
    if (error == disk::OtherDisk && wipeFolder(m_live) == 0) { error = 0; }
    step(Step::Cleared);
    return error == 0 || fail(m_live, error);
}

bool SealedProfile::takeBack()
{
    if (!makeWay()) { return false; }
    moveCode(m_code, m_rest);
    const int error = disk::moveSurely(m_rest, m_live);
    if (error) { return fail(m_live, error); }
    wipeFolder(m_over);
    return true;
}

/** How much of it is still there. The cookies go first, so half a folder never counts as a whole one. Whoever has put a link into it, or in
 *  its place, loses the link and nothing else. */
int SealedProfile::wipeFolder(const Path& folder, const std::function<bool()>& goOn)
{
    std::vector<disk::Entry> found;
    if (!disk::exists(folder)) { return 0; }
    if (disk::isLink(folder)) { return disk::removeLink(folder) == 0 ? 0 : 1; }
    static_cast<void>(disk::list(folder, found));
    if (!isLinked(folder) && disk::remove(folder / Proof, false) != 0) { return int(found.size()); }
    int stayed = 0;
    for (auto entry = found.rbegin(); entry != found.rend(); ++entry)
    {
        if (goOn && !goOn()) { return int(found.rend() - entry) + stayed; }
        stayed += disk::remove(folder / entry->name, entry->isFolder) == 0 ? 0 : 1;
        step(Step::FileDeleted);
    }
    return disk::remove(folder, true) == 0 ? 0 : std::max(stayed, 1);
}

bool SealedProfile::readIndex(SealedReader& reader, Index& index)
{
    std::uint32_t count = 0;
    if (!reader.take(&count, sizeof count)) { return false; }
    for (; count > 0; --count)
    {
        Item item;
        std::uint8_t kind = 0;
        std::uint16_t length = 0;
        if (!reader.take(&kind, sizeof kind) || !reader.take(&length, sizeof length)) { return false; }
        item.isFolder = kind != 0;
        item.name.resize(length);
        if (!reader.take(item.name.data(), length * sizeof(char16_t)) || !reader.take(&item.size, sizeof item.size)
            || !reader.take(&item.changed, sizeof item.changed) || !isBelow(item.name))
        {
            return false;
        }
        index.push_back(std::move(item));
    }
    return true;
}

bool SealedProfile::readContents(SealedReader& reader, const Index& index, const EachPart& each)
{
    for (const Item& item : index)
    {
        if (item.isFolder) { continue; }
        SealedReader::Part part;
        if (item.size <= SealedFile::PieceBytes)
        {
            if (!reader.takeTogether(std::size_t(item.size), part) || !each(item, part, true, true)) { return false; }
            continue;
        }
        for (std::uint64_t still = item.size; still > 0; still -= part.bytes)
        {
            if (!reader.takeSome(still, part) || !each(item, part, still == item.size, part.bytes == still)) { return false; }
        }
    }
    return reader.isAtEnd();
}

} // namespace hub
