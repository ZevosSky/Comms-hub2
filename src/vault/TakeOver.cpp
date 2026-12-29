/**
 * @file TakeOver.cpp
 * @brief See TakeOver.h.
 */
#include "vault/TakeOver.h"

#include <QFile>
#include <QUuid>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <memory>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace fs = std::filesystem;

namespace hub
{

namespace
{

constexpr std::size_t PieceBytes = 1024 * 1024;
/** The disk is never filled to the last byte: the browser wants to write as well. */
constexpr qint64 SpareBytes = 200 * 1024 * 1024;
/** What an encrypted file takes beyond its contents, at most. */
constexpr qint64 PerFileBytes = 8192;

const fs::path Trash { ".trash" };
const fs::path Cookies { "data/Cookies" };
constexpr const char* Coming = ".coming";
constexpr const char* Aside = ".aside";

class Handle
{
public:
    Handle(const fs::path& path, int flags) : m_number(::open(path.c_str(), flags | O_CLOEXEC, 0600)) {}
    ~Handle() { close(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return m_number >= 0; }
    int number() const { return m_number; }
    /** Writes what is still waiting, so it can fail. */
    bool close() { return m_number < 0 || ::close(std::exchange(m_number, -1)) == 0; }

private:
    int m_number;
};

fs::path pathOf(const QString& path) { return fs::path(QFile::encodeName(path).constData()); }

fs::path with(const fs::path& folder, const char* ending) { return fs::path(folder.native() + ending); }

bool isThere(const fs::path& path)
{
    std::error_code error;
    return fs::symlink_status(path, error).type() != fs::file_type::not_found;
}

/** Only a mark, or what is downloaded again anyway. The network cache is the larger half of most profiles. */
bool isLeftOut(const fs::path& name, int depth)
{
    return depth == 0 && (name == "cache" || name == TakeOver::DeleteMark.data());
}

struct Size
{
    qint64 bytes = 0;
    qint64 files = 0;
};

/** Of what copy() would copy. `any`: it is enough to know whether there is a file at all. */
Size sizeOf(const fs::path& folder, bool any = false, int depth = 0)
{
    Size size;
    std::error_code error;
    for (fs::directory_iterator entry(folder, error), end; !error && entry != end && !(any && size.files > 0); entry.increment(error))
    {
        if (isLeftOut(entry->path().filename(), depth)) { continue; }
        std::error_code ignored;
        if (entry->is_regular_file(ignored))
        {
            size.bytes += qint64(entry->file_size(ignored));
            ++size.files;
        }
        else if (entry->is_directory(ignored) && !entry->is_symlink(ignored))
        {
            const Size below = sizeOf(entry->path(), any, depth + 1);
            size.bytes += below.bytes;
            size.files += below.files;
        }
    }
    return size;
}

/** Some network disks can't do that with folders, and nothing better is to be had there. */
bool syncFolder(const fs::path& path)
{
    const Handle folder(path, O_RDONLY | O_DIRECTORY);
    return folder && (::fsync(folder.number()) == 0 || errno == EINVAL || errno == ENOTSUP);
}

/** How much was there, less only at the end of the file. */
ssize_t readPiece(int file, char* out, std::size_t bytes)
{
    std::size_t have = 0;
    while (have < bytes)
    {
        const ssize_t more = ::read(file, out + have, bytes - have);
        if (more < 0 && errno == EINTR) { continue; }
        if (more < 0) { return -1; }
        if (more == 0) { break; }
        have += std::size_t(more);
    }
    return ssize_t(have);
}

/** False as well when the file could no longer be read. The helper shows it as empty then. */
bool hasCookies(const fs::path& profile)
{
    std::error_code error;
    const auto bytes = fs::file_size(profile / Cookies, error);
    return !error && bytes > 0;
}

/** From the day the folder was made to the last change in it. 0: this disk does not note the first. */
std::chrono::seconds usedFor(const fs::path& profile)
{
    struct statx made {};
    struct stat data {};
    struct stat cookies {};
    if (::statx(AT_FDCWD, profile.c_str(), 0, STATX_BTIME, &made) != 0 || !(made.stx_mask & STATX_BTIME)) { return {}; }
    if (::stat((profile / Cookies.parent_path()).c_str(), &data) != 0 || ::stat((profile / Cookies).c_str(), &cookies) != 0) { return {}; }
    return std::chrono::seconds(std::max(data.st_mtim.tv_sec, cookies.st_mtim.tv_sec) - made.stx_btime.tv_sec);
}

/** Whether the one in the clear takes the place of the encrypted one, see TakeOver.h. */
bool counts(const fs::path& plain, const fs::path& encrypted)
{
    return !hasCookies(encrypted) || (hasCookies(plain) && usedFor(plain) > std::chrono::days(TakeOver::OlderDays));
}

bool isProfileName(const std::string& name)
{
    return !name.empty() && name.find('.') == std::string::npos; // The engine never makes one with a dot. Ours have one.
}

} // namespace

TakeOver::TakeOver(Folders folders, std::function<bool()> goOn)
    : m_plain(pathOf(folders.plain)), m_shown(pathOf(folders.shown)), m_stored(pathOf(folders.stored)), m_goOn(std::move(goOn))
{
}

QStringList TakeOver::waiting() const
{
    QStringList names;
    std::error_code error;
    for (fs::directory_iterator entry(m_plain, error), end; !error && entry != end; entry.increment(error))
    {
        const std::string name = entry->path().filename().native();
        std::error_code ignored;
        if (!isProfileName(name) || !entry->is_directory(ignored) || isThere(entry->path() / DeleteMark.data())) { continue; }
        if (sizeOf(entry->path(), true).files > 0) { names.append(QFile::decodeName(name.c_str())); }
    }
    return names;
}

bool TakeOver::wouldCount(const QString& name) const { return counts(m_plain / pathOf(name), m_shown / pathOf(name)); }

bool TakeOver::fail(const Path& path, int error)
{
    m_error = error;
    m_why = error ? path.filename().native() + ": " + std::strerror(error) : std::string();
    return false;
}

TakeOver::Result TakeOver::take(const QString& name)
{
    const fs::path from = m_plain / pathOf(name);
    const fs::path to = m_shown / pathOf(name);
    const fs::path coming = with(to, Coming);
    m_error = 0;
    m_why.clear();
    std::error_code ignored;
    fs::remove_all(coming, ignored);
    if (!isReached(Step::Emptied)) { return { Outcome::Stopped, 0, {} }; }

    const bool isKept = !counts(from, to);
    const Size size = sizeOf(from);
    const qint64 needed = size.bytes + size.files * PerFileBytes + SpareBytes;
    struct statvfs room {};
    if (::statvfs(m_shown.c_str(), &room) == 0 && qint64(room.f_bavail) * qint64(room.f_frsize) < needed)
    {
        return { isKept ? Outcome::Kept : Outcome::NoRoom, needed, {} };
    }

    const auto rename = [this](const fs::path& old, const fs::path& place)
    {
        std::error_code error;
        fs::rename(old, place, error);
        return !error || fail(old, error.value());
    };
    fs::path aside;                                         // Once something has been put there.
    bool isRenamed = false;
    const auto giveUp = [&]() -> Result
    {
        // All as it was: next time a copy must not look as if somebody had used it.
        if (isRenamed) { fs::rename(to, coming, ignored); }
        if (!aside.empty()) { fs::rename(aside, isKept ? coming : to, ignored); }
        if (!m_goOn()) { return { Outcome::Stopped, 0, {} }; }
        fs::remove_all(coming, ignored);
        if (isKept) { return { Outcome::Kept, 0, QString::fromStdString(m_why) }; }
        if (m_error == ENOSPC || m_error == EDQUOT) { return { Outcome::NoRoom, needed, {} }; }
        return { Outcome::Failed, 0, QString::fromStdString(m_why) };
    };
    if (!copy(from, coming, 0)) { return giveUp(); }
    if (!isReached(Step::Copied)) { return { Outcome::Stopped, 0, {} }; }
    if (!compare(from, coming, 0)) { return giveUp(); }
    // The files are closed, so all of it has gone through the helper. Now it goes to the disk, all at once.
    const Handle stored(m_stored, O_RDONLY | O_DIRECTORY);
    if (!stored || ::syncfs(stored.number()) != 0) { fail(m_stored, errno); return giveUp(); }
    if (!m_goOn()) { return giveUp(); }                     // That can have taken a while.
    if (!isReached(Step::Compared)) { return { Outcome::Stopped, 0, {} }; }

    if (isKept || isThere(to))
    {
        // Its time is that of the day it is put aside.
        const fs::path place = with(to, Aside) += "-" + QUuid::createUuid().toString(QUuid::Id128).first(8).toStdString();
        const fs::path& old = isKept ? coming : to;
        ::utimensat(AT_FDCWD, old.c_str(), nullptr, 0);
        if (!rename(old, place)) { return giveUp(); }
        aside = place;
    }
    if (!isReached(Step::PutAside)) { return { Outcome::Stopped, 0, {} }; }
    if (!isKept)
    {
        if (!rename(coming, to)) { return giveUp(); }
        isRenamed = true;
    }
    if (!syncFolder(m_shown)) { fail(m_shown, errno); return giveUp(); }
    if (!isReached(Step::Renamed)) { return { Outcome::Stopped, 0, {} }; }

    // From here on the encrypted one counts, and that has to be on the disk before anybody uses it. After a power cut the next start would
    // otherwise find the old one again, and take it for the newer.
    if (!throwAway(m_plain, from)) { return giveUp(); }
    if (!isReached(Step::Moved)) { return { Outcome::Stopped, 0, {} }; }
    fs::remove_all(m_plain / Trash, ignored);
    isReached(Step::Deleted);
    return {};
}

/** Out of the way in one step. Deleting comes later and may break off. */
bool TakeOver::throwAway(const Path& root, const Path& folder)
{
    std::error_code error;
    const fs::path trash = root / Trash;
    if (fs::is_symlink(trash, error)) { fs::remove(trash, error); } // Not ours, and the profile would be readable where it leads.
    fs::create_directory(trash, error);
    fs::rename(folder, trash / QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString(), error);
    if (error) { return fail(folder, error.value()); }
    syncFolder(root);                                       // If that fails, it is out of the way all the same.
    return true;
}

bool TakeOver::copy(const Path& from, const Path& to, int depth)
{
    std::error_code error;
    if (!fs::create_directory(to, error) && error) { return fail(to, error.value()); }
    fs::directory_iterator entry(from, error);
    for (const fs::directory_iterator end; !error && entry != end; entry.increment(error))
    {
        const fs::path name = entry->path().filename();
        if (isLeftOut(name, depth)) { continue; }
        std::error_code ignored;
        const fs::file_status status = entry->status(ignored); // Of what a link leads to.
        if (fs::is_directory(status))
        {
            // It could lead back here. Whoever has made it keeps the profile as it is.
            if (entry->is_symlink(ignored)) { return fail(entry->path(), ELOOP); }
            if (!copy(entry->path(), to / name, depth + 1)) { return false; }
        }
        else if (fs::is_regular_file(status))
        {
            if (!copyFile(entry->path(), to / name)) { return false; }
        }
        // Sockets, links to nowhere: nothing that could be kept.
    }
    return !error || fail(from, error.value());
}

bool TakeOver::copyFile(const Path& from, const Path& to)
{
    const Handle in(from, O_RDONLY);
    if (!in) { return fail(from, errno); }
    Handle out(to, O_WRONLY | O_CREAT | O_EXCL);
    if (!out) { return fail(to, errno); }
    const auto piece = std::make_unique_for_overwrite<char[]>(PieceBytes);
    for (;;)
    {
        if (!m_goOn()) { return fail(from, EINTR); }
        const ssize_t got = readPiece(in.number(), piece.get(), PieceBytes);
        if (got < 0) { return fail(from, errno); }
        for (ssize_t done = 0; done < got;)
        {
            const ssize_t more = ::write(out.number(), piece.get() + done, std::size_t(got - done));
            if (more < 0 && errno == EINTR) { continue; }
            if (more <= 0) { return fail(to, more < 0 ? errno : ENOSPC); }
            done += more;
        }
        if (std::size_t(got) < PieceBytes) { break; }
    }
    // Pages can keep files with the time of their last change, and the browser refuses those where that has moved.
    struct stat now {};
    if (::fstat(in.number(), &now) != 0) { return fail(from, errno); }
    const timespec times[2] = { now.st_atim, now.st_mtim };
    // What the kernel still holds back can turn out not to fit, and only this tells.
    if (::futimens(out.number(), times) != 0 || !out.close()) { return fail(to, errno); }
    return true;
}

bool TakeOver::compare(const Path& from, const Path& to, int depth)
{
    std::error_code error;
    fs::directory_iterator entry(from, error);
    for (const fs::directory_iterator end; !error && entry != end; entry.increment(error))
    {
        const fs::path name = entry->path().filename();
        if (isLeftOut(name, depth)) { continue; }
        std::error_code ignored;
        const fs::file_status status = entry->status(ignored);
        if (fs::is_directory(status) && !compare(entry->path(), to / name, depth + 1)) { return false; }
        if (fs::is_regular_file(status) && !compareFile(entry->path(), to / name)) { return false; }
    }
    return !error || fail(from, error.value());
}

bool TakeOver::compareFile(const Path& from, const Path& to)
{
    const Handle one(from, O_RDONLY);
    const Handle two(to, O_RDONLY);
    if (!one || !two) { return fail(one ? to : from, errno); }
    // Out of the kernel's memory, or it would only compare with what it has just been given, and not with what the helper has made of it.
    ::posix_fadvise(two.number(), 0, 0, POSIX_FADV_DONTNEED);
    const auto first = std::make_unique_for_overwrite<char[]>(PieceBytes);
    const auto second = std::make_unique_for_overwrite<char[]>(PieceBytes);
    for (;;)
    {
        if (!m_goOn()) { return fail(from, EINTR); }
        const ssize_t got = readPiece(one.number(), first.get(), PieceBytes);
        if (got < 0) { return fail(from, errno); }
        const ssize_t there = readPiece(two.number(), second.get(), PieceBytes);
        if (there < 0) { return fail(to, errno); }
        if (got != there || std::memcmp(first.get(), second.get(), std::size_t(got)) != 0) { return fail(to, EIO); }
        if (std::size_t(got) < PieceBytes) { return true; }
    }
}

/** The copies of this profile that nobody uses. */
std::vector<fs::path> TakeOver::beside(const QString& name) const
{
    const std::string start = pathOf(name).native() + '.';
    std::vector<fs::path> found;
    std::error_code error;
    for (fs::directory_iterator entry(m_shown, error), end; !error && entry != end; entry.increment(error))
    {
        if (entry->path().filename().native().starts_with(start)) { found.push_back(entry->path()); }
    }
    return found;
}

bool TakeOver::hasMore(const QString& name, bool isPlain) const
{
    return isThere((isPlain ? m_shown : m_plain) / pathOf(name)) || !beside(name).empty();
}

void TakeOver::markForDeletion(const QString& name) const
{
    for (const fs::path& root : { m_plain, m_shown })
    {
        if (isThere(root / pathOf(name))) { const Handle mark(root / pathOf(name) / DeleteMark.data(), O_WRONLY | O_CREAT); }
    }
}

void TakeOver::forget(const QString& name, bool isPlain)
{
    std::error_code ignored;
    for (const fs::path& folder : beside(name)) { fs::remove_all(folder, ignored); }
    const fs::path& root = isPlain ? m_shown : m_plain;
    if (!isThere(root / pathOf(name))) { return; }
    throwAway(root, root / pathOf(name));
    fs::remove_all(root / Trash, ignored);
}

void TakeOver::clearAway()
{
    std::error_code error;
    std::vector<fs::path> doomed;
    for (fs::directory_iterator entry(m_plain, error), end; !error && entry != end; entry.increment(error))
    {
        if (isProfileName(entry->path().filename().native()) && isThere(entry->path() / DeleteMark.data())) { doomed.push_back(entry->path()); }
    }
    for (const fs::path& folder : doomed) { throwAway(m_plain, folder); }

    const auto oldest = fs::file_time_type::clock::now() - std::chrono::days(AsideDays);
    std::vector<fs::path> old { m_plain / Trash };
    for (fs::directory_iterator entry(m_shown, error), end; !error && entry != end; entry.increment(error))
    {
        const std::string name = entry->path().filename().native();
        std::error_code ignored;
        const auto dot = name.find('.', 1);
        if (dot == std::string::npos) { continue; }
        const bool isAside = std::string_view(name).substr(dot).starts_with(Aside);
        if (name.ends_with(Coming) || (isAside && entry->last_write_time(ignored) < oldest && !ignored)) { old.push_back(entry->path()); }
    }
    for (const fs::path& folder : old)
    {
        if (!m_goOn()) { return; }
        fs::remove_all(folder, error);
    }
}

} // namespace hub
