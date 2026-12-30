/**
 * @file Disk.cpp
 * @brief See Disk.h.
 */
#include "vault/Disk.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <system_error>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace hub::disk
{

namespace
{

/** How much one call may take. */
constexpr std::size_t MostAtOnce = std::size_t(1) << 26;

#ifdef _WIN32

int lastError() { return int(GetLastError()); }

/** The form without the limit of 260 letters, which profiles of Edge go past. */
std::wstring whole(const Path& path)
{
    std::wstring text = path.native();
    std::replace(text.begin(), text.end(), L'/', L'\\');
    if (text.starts_with(L"\\\\?\\")) { return text; }
    if (text.starts_with(L"\\\\")) { return L"\\\\?\\UNC" + text.substr(1); }
    return text.size() > 2 && text[1] == L':' && text[2] == L'\\' ? L"\\\\?\\" + text : text;
}

Time timeOf(const FILETIME& time) { return Time((std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime); }

FILETIME fileTime(Time time) { return { DWORD(std::uint64_t(time)), DWORD(std::uint64_t(time) >> 32) }; }

/** Null if this Windows has none of that name. */
template <class Function>
Function systemCall(const char* name)
{
    const HMODULE library = GetModuleHandleW(L"ntdll.dll");
    return reinterpret_cast<Function>(reinterpret_cast<void*>(library ? GetProcAddress(library, name) : nullptr));
}

/** A folder, or only what is known about it. */
HANDLE openFolder(const Path& path, DWORD access)
{
    return CreateFileW(whole(path).c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                       FILE_FLAG_BACKUP_SEMANTICS, nullptr);
}

bool leadsAway(const WIN32_FIND_DATAW& entry)
{
    return (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && IsReparseTagNameSurrogate(entry.dwReserved0);
}

/** What the list of the folder above says can be an old one: Windows writes it there later. */
FILETIME folderTime(const Path& path, FILETIME listed)
{
    const HANDLE folder = openFolder(path, FILE_READ_ATTRIBUTES);
    if (folder == INVALID_HANDLE_VALUE) { return listed; }
    FILETIME time = listed;
    GetFileTime(folder, nullptr, nullptr, &time);
    CloseHandle(folder);
    return time;
}

/** What IO_STATUS_BLOCK is. */
struct Status { void* status; ULONG_PTR information; };

#else

int lastError() { return errno; }

constexpr Time PerSecond = 1'000'000'000;

Time timeOf(const timespec& time) { return Time(time.tv_sec) * PerSecond + time.tv_nsec; }

struct Times
{
    explicit Times(Time time) : both { { 0, UTIME_OMIT }, { time_t(time / PerSecond), long(time % PerSecond) } } {}
    timespec both[2];
};

#endif

int listBelow(const Path& folder, const Path& below, std::vector<Entry>& found, Path* where)
{
    int problem = 0;
    const auto complain = [&](const Path& name, int error)
    {
        if (problem == 0 && where) { *where = name; }
        if (problem == 0) { problem = error; }
    };
#ifdef _WIN32
    WIN32_FIND_DATAW entry;
    const HANDLE search = FindFirstFileExW(whole(folder / below / L"*").c_str(), FindExInfoBasic, &entry, FindExSearchNameMatch, nullptr,
                                           FIND_FIRST_EX_LARGE_FETCH);
    if (search == INVALID_HANDLE_VALUE) { complain(below, lastError()); return problem; }
    do
    {
        const std::wstring_view name = entry.cFileName;
        if (name == L"." || name == L"..") { continue; }
        const bool isFolder = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (leadsAway(entry))
        {
            found.push_back({ below / name, isFolder, true });
            complain(below / name, OnlyALink);
            continue;
        }
        const FILETIME changed = isFolder ? folderTime(folder / below / name, entry.ftLastWriteTime) : entry.ftLastWriteTime;
        found.push_back({ below / name, isFolder, false, (std::uint64_t(entry.nFileSizeHigh) << 32) | entry.nFileSizeLow, timeOf(changed) });
        if (!isFolder) { continue; }
        Path deeper;
        if (const int error = listBelow(folder, below / name, found, &deeper)) { complain(deeper, error); }
    }
    while (FindNextFileW(search, &entry));
    if (const int error = lastError(); error != ERROR_NO_MORE_FILES) { complain(below, error); }
    FindClose(search);
#else
    std::error_code error;
    std::filesystem::directory_iterator entry(folder / below, error);
    for (const std::filesystem::directory_iterator end; !error && entry != end; entry.increment(error))
    {
        const Path name = below / entry->path().filename();
        struct stat now {};
        if (::lstat(entry->path().c_str(), &now) != 0) { complain(name, lastError()); continue; }
        if (!S_ISDIR(now.st_mode) && !S_ISREG(now.st_mode))
        {
            found.push_back({ name, false, true });
            complain(name, OnlyALink);
            continue;
        }
        found.push_back({ name, S_ISDIR(now.st_mode), false, std::uint64_t(now.st_size), timeOf(now.st_mtim) });
        if (!S_ISDIR(now.st_mode)) { continue; }
        Path deeper;
        if (const int below2 = listBelow(folder, name, found, &deeper)) { complain(deeper, below2); }
    }
    if (error) { complain(below, error.value()); }
#endif
    return problem;
}

int moveWith(const Path& from, const Path& to, bool isToDisk)
{
#ifdef _WIN32
    const DWORD how = MOVEFILE_REPLACE_EXISTING | (isToDisk ? MOVEFILE_WRITE_THROUGH : 0);
    return MoveFileExW(whole(from).c_str(), whole(to).c_str(), how) ? 0 : lastError();
#else
    static_cast<void>(isToDisk);                            // Linux wants the folder to be flushed for that. No profile lies here.
    return std::rename(from.c_str(), to.c_str()) == 0 ? 0 : lastError();
#endif
}

} // namespace

int list(const Path& folder, std::vector<Entry>& found, Path* where)
{
    found.clear();
    return listBelow(folder, {}, found, where);
}

int move(const Path& from, const Path& to) { return moveWith(from, to, false); }

int moveSurely(const Path& from, const Path& to, int longestPause)
{
    for (int pause = 10;; pause *= 2)
    {
        const int error = moveWith(from, to, true);
        if (!isInUse(error) || pause > longestPause) { return error; }
        std::this_thread::sleep_for(std::chrono::milliseconds(pause));
    }
}

std::string words(int error) { return std::system_category().message(error) + " (" + std::to_string(error) + ")"; }

#ifdef _WIN32

bool exists(const Path& path) { return GetFileAttributesW(whole(path).c_str()) != INVALID_FILE_ATTRIBUTES; }

bool isLink(const Path& path)
{
    WIN32_FIND_DATAW entry;
    const HANDLE search = FindFirstFileW(whole(path).c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) { return false; }
    FindClose(search);
    return leadsAway(entry);
}

std::uint64_t size(const Path& path)
{
    WIN32_FILE_ATTRIBUTE_DATA now {};
    if (!GetFileAttributesExW(whole(path).c_str(), GetFileExInfoStandard, &now)) { return 0; }
    return (std::uint64_t(now.nFileSizeHigh) << 32) | now.nFileSizeLow;
}

std::uint64_t freeBytes(const Path& path)
{
    ULARGE_INTEGER bytes {};
    return GetDiskFreeSpaceExW(whole(path).c_str(), &bytes, nullptr, nullptr) ? bytes.QuadPart : std::numeric_limits<std::uint64_t>::max();
}

int makeFolder(const Path& path) { return CreateDirectoryW(whole(path).c_str(), nullptr) ? 0 : lastError(); }

int setTime(const Path& path, Time changed)
{
    const HANDLE folder = openFolder(path, FILE_WRITE_ATTRIBUTES);
    if (folder == INVALID_HANDLE_VALUE) { return lastError(); }
    const FILETIME time = fileTime(changed);
    const int error = SetFileTime(folder, nullptr, nullptr, &time) ? 0 : lastError();
    CloseHandle(folder);
    return error;
}

int remove(const Path& path, bool isFolder)
{
    const std::wstring name = whole(path);
    const auto isGone = [&] { return isFolder ? RemoveDirectoryW(name.c_str()) : DeleteFileW(name.c_str()); };
    if (isGone()) { return 0; }
    int error = lastError();
    // Nobody can delete a file that is marked as read-only, not even its owner.
    if (error == ERROR_ACCESS_DENIED && SetFileAttributesW(name.c_str(), FILE_ATTRIBUTE_NORMAL)) { error = isGone() ? 0 : lastError(); }
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : error;
}

int removeLink(const Path& path)
{
    const DWORD now = GetFileAttributesW(whole(path).c_str());
    return remove(path, now != INVALID_FILE_ATTRIBUTES && (now & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

bool isFull(int error) { return error == ERROR_DISK_FULL || error == ERROR_HANDLE_DISK_FULL || error == ERROR_DISK_QUOTA_EXCEEDED; }

bool isInUse(int error)
{
    return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED || error == ERROR_USER_MAPPED_FILE;
}

bool isBroken(int error)
{
    return error == ERROR_CRC || error == ERROR_SECTOR_NOT_FOUND || error == ERROR_FILE_CORRUPT || error == ERROR_DISK_CORRUPT;
}

bool isTaken(const Path& path)
{
    // FileProcessIdsUsingFileInformation: documented for drivers, and open to everybody.
    using Query = LONG (NTAPI*)(HANDLE, Status*, void*, ULONG, int);
    static const auto query = systemCall<Query>("NtQueryInformationFile");
    constexpr int ProcessIdsUsingFile = 47;
    constexpr ULONG Most = 512;
    struct Users { ULONG count; ULONG_PTR processes[Most]; } users {};
    // Only the attributes are opened, which stands in nobody's way.
    const HANDLE file = CreateFileW(whole(path).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) { return false; }
    Status status {};
    const bool isKnown = query && query(file, &status, &users, sizeof users, ProcessIdsUsingFile) == 0;
    CloseHandle(file);
    const auto end = users.processes + (std::min)(users.count, Most);
    return isKnown && std::any_of(users.processes, end, [](ULONG_PTR process) { return process != GetCurrentProcessId(); });
}

File::File(const Path& path, For what)
{
    const bool isRead = what == For::Reading || what == For::Looking;
    const DWORD access = isRead ? GENERIC_READ : GENERIC_WRITE;
    // Whoever reads lets others read, but nobody write. Whoever only looks is in nobody's way.
    const DWORD share = what == For::Reading ? FILE_SHARE_READ | FILE_SHARE_DELETE : what == For::Making ? 0
                                                                                        : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    const auto open = [&]
    {
        m_handle = CreateFileW(whole(path).c_str(), access, share, nullptr, what == For::Making ? CREATE_NEW : OPEN_EXISTING,
                               isRead ? FILE_FLAG_SEQUENTIAL_SCAN : FILE_ATTRIBUTE_NORMAL, nullptr);
        return m_handle != None || fail();
    };
    // Windows flushes only what may be written, and somebody has marked it as read-only.
    if (!open() && m_error == ERROR_ACCESS_DENIED && what == For::Flushing && SetFileAttributesW(whole(path).c_str(), FILE_ATTRIBUTE_NORMAL)) { open(); }
}

bool File::fail()
{
    m_error = lastError();
    return false;
}

void File::expect(std::uint64_t bytes)
{
    FILE_ALLOCATION_INFO room {};
    room.AllocationSize.QuadPart = LONGLONG(bytes);
    SetFileInformationByHandle(m_handle, FileAllocationInfo, &room, sizeof room);
}

bool File::write(const void* from, std::size_t bytes)
{
    const auto* at = static_cast<const char*>(from);
    while (bytes > 0)
    {
        DWORD done = 0;
        if (!WriteFile(m_handle, at, DWORD((std::min)(bytes, MostAtOnce)), &done, nullptr)) { return fail(); }
        at += done;
        bytes -= done;
    }
    return true;
}

bool File::read(void* into, std::size_t bytes, std::size_t& got)
{
    for (got = 0; got < bytes;)
    {
        DWORD done = 0;
        if (!ReadFile(m_handle, static_cast<char*>(into) + got, DWORD((std::min)(bytes - got, MostAtOnce)), &done, nullptr)) { return fail(); }
        if (done == 0) { break; }
        got += done;
    }
    return true;
}

bool File::setTime(Time changed)
{
    const FILETIME time = fileTime(changed);
    return SetFileTime(m_handle, nullptr, nullptr, &time) || fail();
}

bool File::handOver()
{
    // Of Windows 8 and later. Not every file system knows it.
    using FlushEx = LONG (NTAPI*)(HANDLE, ULONG, void*, ULONG, Status*);
    static const auto flush = systemCall<FlushEx>("NtFlushBuffersFileEx");
    constexpr ULONG WithoutSync = 2;                        // FLUSH_FLAGS_NO_SYNC
    Status status {};
    return (flush && flush(m_handle, WithoutSync, nullptr, 0, &status) == 0) || sync();
}

bool File::sync() { return FlushFileBuffers(m_handle) || fail(); }

bool File::close() { return m_handle == None || CloseHandle(std::exchange(m_handle, None)) || fail(); }

#else

bool exists(const Path& path)
{
    struct stat now {};
    return ::lstat(path.c_str(), &now) == 0;
}

bool isLink(const Path& path)
{
    struct stat now {};
    return ::lstat(path.c_str(), &now) == 0 && S_ISLNK(now.st_mode);
}

std::uint64_t size(const Path& path)
{
    struct stat now {};
    return ::stat(path.c_str(), &now) == 0 ? std::uint64_t(now.st_size) : 0;
}

std::uint64_t freeBytes(const Path& path)
{
    std::error_code error;
    const auto space = std::filesystem::space(path, error);
    return error ? std::numeric_limits<std::uint64_t>::max() : std::uint64_t(space.available);
}

int makeFolder(const Path& path) { return ::mkdir(path.c_str(), 0700) == 0 ? 0 : lastError(); }

int setTime(const Path& path, Time changed) { return ::utimensat(AT_FDCWD, path.c_str(), Times(changed).both, 0) == 0 ? 0 : lastError(); }

int remove(const Path& path, bool isFolder)
{
    return (isFolder ? ::rmdir(path.c_str()) : ::unlink(path.c_str())) == 0 || errno == ENOENT ? 0 : lastError();
}

int removeLink(const Path& path) { return remove(path, false); }

bool isFull(int error) { return error == ENOSPC || error == EDQUOT; }

bool isInUse(int error) { return error == EBUSY || error == ETXTBSY; }

bool isBroken(int error) { return error == EIO; }

bool isTaken(const Path&) { return false; }

File::File(const Path& path, For what)
    : m_handle(::open(path.c_str(), (what == For::Making ? O_WRONLY | O_CREAT | O_EXCL : O_RDONLY) | O_CLOEXEC, 0600))
{
    if (m_handle == None) { fail(); }
}

bool File::fail()
{
    m_error = lastError();
    return false;
}

void File::expect(std::uint64_t) {}

bool File::write(const void* from, std::size_t bytes)
{
    const auto* at = static_cast<const char*>(from);
    while (bytes > 0)
    {
        const ssize_t done = ::write(m_handle, at, std::min(bytes, MostAtOnce));
        if (done < 0 && errno == EINTR) { continue; }
        if (done < 0) { return fail(); }
        at += done;
        bytes -= std::size_t(done);
    }
    return true;
}

bool File::read(void* into, std::size_t bytes, std::size_t& got)
{
    for (got = 0; got < bytes;)
    {
        const ssize_t done = ::read(m_handle, static_cast<char*>(into) + got, std::min(bytes - got, MostAtOnce));
        if (done < 0 && errno == EINTR) { continue; }
        if (done < 0) { return fail(); }
        if (done == 0) { break; }
        got += std::size_t(done);
    }
    return true;
}

bool File::setTime(Time changed) { return ::futimens(m_handle, Times(changed).both) == 0 || fail(); }

bool File::handOver() { return ::fdatasync(m_handle) == 0 || fail(); }

bool File::sync() { return ::fsync(m_handle) == 0 || fail(); }

bool File::close() { return m_handle == None || ::close(std::exchange(m_handle, None)) == 0 || fail(); }

#endif

} // namespace hub::disk
