/**
 * @file FolderCopy.cpp
 * @brief See FolderCopy.h.
 */
#include "vault/FolderCopy.h"

#include <QFile>
#include <QUuid>

#include <cerrno>
#include <cstring>
#include <memory>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace hub
{

namespace
{

constexpr std::size_t PieceBytes = 1024 * 1024;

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

} // namespace

fs::path FolderCopy::pathOf(const QString& path) { return fs::path(QFile::encodeName(path).constData()); }

bool FolderCopy::isThere(const Path& path)
{
    std::error_code error;
    return fs::symlink_status(path, error).type() != fs::file_type::not_found;
}

bool FolderCopy::isMarked(const Path& profile)
{
    std::error_code error;
    return fs::exists(fs::symlink_status(profile / DeleteMark, error));
}

/** A link to nowhere or to itself is nothing that could be kept. But what only can't be reached right now is not nothing. */
fs::file_type FolderCopy::kindOf(const fs::directory_entry& entry, int& error)
{
    std::error_code what;
    const fs::file_type kind = entry.status(what).type();
    error = kind == fs::file_type::none && what.value() != ELOOP ? what.value() : 0;
    return kind;
}

/** Only a mark, or what is downloaded again anyway. The network cache is the larger half of most profiles. */
bool FolderCopy::isLeftOut(const Path& name, int depth)
{
    return depth == 0 && (name == "cache" || name == DeleteMark);
}

FolderCopy::Size& FolderCopy::Size::operator+=(const Size& more)
{
    bytes += more.bytes;
    files += more.files;
    error = error != 0 ? error : more.error;
    return *this;
}

FolderCopy::Size FolderCopy::sizeOf(const Path& folder, bool any, int depth)
{
    Size size;
    std::error_code error;
    for (fs::directory_iterator entry(folder, error), end; !error && entry != end && !(any && size.files > 0); entry.increment(error))
    {
        if (isLeftOut(entry->path().filename(), depth)) { continue; }
        std::error_code ignored;
        Size more;
        const fs::file_type kind = kindOf(*entry, more.error);
        if (kind == fs::file_type::regular)
        {
            std::error_code unknown;
            const auto bytes = entry->file_size(unknown);
            more = { unknown ? 0 : qint64(bytes), 1, unknown.value() };
        }
        else if (kind == fs::file_type::directory && !entry->is_symlink(ignored)) { more = sizeOf(entry->path(), any, depth + 1); }
        size += more;
    }
    if (size.error == 0) { size.error = error.value(); }
    return size;
}

bool FolderCopy::hasRoom(const Path& folder, qint64 bytes)
{
    struct statvfs room {};
    return ::statvfs(folder.c_str(), &room) != 0 || qint64(room.f_bavail) * qint64(room.f_frsize) >= bytes;
}

bool FolderCopy::isFull() const { return m_error == ENOSPC || m_error == EDQUOT; }

bool FolderCopy::fail(const Path& path, int error)
{
    m_error = error;
    m_why = error ? path.filename().native() + ": " + std::strerror(error) : std::string();
    return false;
}

bool FolderCopy::syncDisk(const Path& path)
{
    const Handle folder(path, O_RDONLY | O_DIRECTORY);
    return (folder && ::syncfs(folder.number()) == 0) || fail(path, errno);
}

bool FolderCopy::syncFolder(const Path& path)
{
    const Handle folder(path, O_RDONLY | O_DIRECTORY);
    return (folder && (::fsync(folder.number()) == 0 || errno == EINVAL || errno == ENOTSUP)) || fail(path, errno);
}

bool FolderCopy::rename(const Path& from, const Path& to)
{
    std::error_code error;
    fs::rename(from, to, error);
    return !error || fail(from, error.value());
}

bool FolderCopy::throwAway(const Path& root, const Path& folder)
{
    const Path trash = root / Trash;
    std::error_code error;
    if (fs::is_symlink(trash, error)) { fs::remove(trash, error); } // Not ours, and the profile would be readable where it leads.
    ::mkdir(trash.c_str(), S_IRWXU);
    fs::rename(folder, trash / QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString(), error);
    if (error) { return fail(folder, error.value()); }
    static_cast<void>(syncFolder(root));                    // If that fails, it is out of the way all the same.
    begin();
    return true;
}

bool FolderCopy::copy(const Path& from, const Path& to, int depth)
{
    if (::mkdir(to.c_str(), S_IRWXU) != 0 && errno != EEXIST) { return fail(to, errno); }
    std::error_code error;
    fs::directory_iterator entry(from, error);
    for (const fs::directory_iterator end; !error && entry != end; entry.increment(error))
    {
        const fs::path name = entry->path().filename();
        if (isLeftOut(name, depth)) { continue; }
        int unknown = 0;
        const fs::file_type kind = kindOf(*entry, unknown);
        if (unknown != 0) { return fail(entry->path(), unknown); }
        if (kind == fs::file_type::directory)
        {
            // It could lead back here. Whoever has made it keeps the profile as it is.
            std::error_code ignored;
            if (entry->is_symlink(ignored)) { return fail(entry->path(), ELOOP); }
            if (!copy(entry->path(), to / name, depth + 1)) { return false; }
        }
        else if (kind == fs::file_type::regular)
        {
            if (!copyFile(entry->path(), to / name)) { return false; }
        }
        // Sockets, links to nowhere: nothing that could be kept.
    }
    return !error || fail(from, error.value());
}

bool FolderCopy::copyFile(const Path& from, const Path& to)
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

bool FolderCopy::compare(const Path& from, const Path& to, int depth)
{
    std::error_code error;
    fs::directory_iterator entry(from, error);
    for (const fs::directory_iterator end; !error && entry != end; entry.increment(error))
    {
        const fs::path name = entry->path().filename();
        if (isLeftOut(name, depth)) { continue; }
        int unknown = 0;
        const fs::file_type kind = kindOf(*entry, unknown);
        if (unknown != 0) { return fail(entry->path(), unknown); }
        if (kind == fs::file_type::directory && !compare(entry->path(), to / name, depth + 1)) { return false; }
        if (kind == fs::file_type::regular && !compareFile(entry->path(), to / name)) { return false; }
    }
    return !error || fail(from, error.value());
}

bool FolderCopy::compareFile(const Path& from, const Path& to)
{
    const Handle one(from, O_RDONLY);
    const Handle two(to, O_RDONLY);
    if (!one || !two) { return fail(one ? to : from, errno); }
    // Out of the kernel's memory, or it would only compare with what it has just been given, and not with what the helper or the disk has
    // made of it.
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

} // namespace hub
