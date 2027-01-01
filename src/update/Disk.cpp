/**
 * @file Disk.cpp
 * @brief See Disk.h.
 */
#include "update/Disk.h"

#include <algorithm>
#include <chrono>
#include <set>
#include <system_error>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace hub::update
{

namespace
{

constexpr std::size_t MaxTextBytes = 4 * 1024 * 1024;
constexpr int LockAttempts = 100;
constexpr std::chrono::milliseconds LockPause(50);

#ifdef _WIN32

class File
{
public:
    File(const Path& path, DWORD access, DWORD share, DWORD how, DWORD flags = FILE_ATTRIBUTE_NORMAL)
        : m_handle(::CreateFileW(path.c_str(), access, share, nullptr, how, flags, nullptr)) {}
    ~File() { if (isOpen()) { ::CloseHandle(m_handle); } }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    bool isOpen() const { return m_handle != INVALID_HANDLE_VALUE; }
    long read(char* data, std::size_t size) const
    {
        DWORD got = 0;
        return ::ReadFile(m_handle, data, static_cast<DWORD>(size), &got, nullptr) ? static_cast<long>(got) : -1L;
    }
    bool writeAll(const std::string& text) const
    {
        DWORD written = 0;
        return ::WriteFile(m_handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
    }
    bool flush() const { return ::FlushFileBuffers(m_handle) != 0; }

private:
    HANDLE m_handle;
};

#else

class File
{
public:
    File(const Path& path, int flags) : m_descriptor(::open(path.c_str(), flags | O_CLOEXEC, 0600)) {}
    ~File() { if (isOpen()) { ::close(m_descriptor); } }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    bool isOpen() const { return m_descriptor >= 0; }
    long read(char* data, std::size_t size) const { return static_cast<long>(::read(m_descriptor, data, size)); }
    bool writeAll(const std::string& text) const
    {
        std::size_t done = 0;
        while (done < text.size())
        {
            const ssize_t written = ::write(m_descriptor, text.data() + done, text.size() - done);
            if (written < 0 && errno == EINTR) { continue; }
            if (written <= 0) { return false; }
            done += static_cast<std::size_t>(written);
        }
        return true;
    }
    bool flush() const { return ::fsync(m_descriptor) == 0; }
    bool lock() const { return ::flock(m_descriptor, LOCK_EX | LOCK_NB) == 0; }

private:
    int m_descriptor;
};

#endif

bool isHex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

/** The lists are ours, but what they name gets deleted. So no line may lead out of its folder, whoever has written it. */
bool isBelow(const std::string& name)
{
    if (name.empty() || name.size() > 400) { return false; }
    // No colon, because of drives and streams, and one kind of slash, because Windows would know two.
    if (std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 0x20 || c > 0x7e || c == ':' || c == '\\'; })) { return false; }
    std::size_t at = 0;
    while (true)
    {
        const std::size_t end = name.find('/', at);
        const std::string part = name.substr(at, end == std::string::npos ? end : end - at);
        if (part.empty() || part == "." || part == "..") { return false; }
        if (end == std::string::npos) { return true; }
        at = end + 1;
    }
}

/** What an update writes beside the files of a version. */
bool isOwnNote(const Path& name)
{
    const std::string text = name.string();
    return text == ListFile || text == EarlyListFile || text == StateFile || text == "state.new" || text == "state.lock";
}

/** Whether the way to a file leads over a link. Then it is not in this folder, whatever the list says, and may be the user's. */
bool isBehindALink(const Path& folder, const Path& name)
{
    std::error_code error;
    for (Path up = name.parent_path(); !up.empty(); up = up.parent_path())
    {
        if (std::filesystem::is_symlink(folder / up, error)) { return true; }
    }
    return false;
}

} // namespace

std::optional<std::string> readText(const Path& path)
{
#ifdef _WIN32
    const File file(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING);
#else
    const File file(path, O_RDONLY);
#endif
    if (!file.isOpen()) { return std::nullopt; }
    std::string text;
    std::string part(64 * 1024, '\0');
    while (true)
    {
        const long got = file.read(part.data(), part.size());
        if (got == 0) { return text; }
        if (got < 0 || text.size() > MaxTextBytes) { return std::nullopt; }
        text.append(part, 0, static_cast<std::size_t>(got));
    }
}

bool replaceText(const Path& path, const std::string& text)
{
    Path fresh = path;
    fresh.replace_extension(".new");
    {
#ifdef _WIN32
        const File file(fresh, GENERIC_WRITE, 0, CREATE_ALWAYS);
#else
        const File file(fresh, O_WRONLY | O_CREAT | O_TRUNC);
#endif
        if (!file.isOpen() || !file.writeAll(text) || !file.flush()) { return false; }
    }
#ifdef _WIN32
    // A virus scanner looks at each new file, and may still hold the old one.
    for (int attempt = 0; attempt < LockAttempts; ++attempt)
    {
        if (::MoveFileExW(fresh.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { return true; }
        std::this_thread::sleep_for(LockPause);
    }
    return false;
#else
    std::error_code error;
    std::filesystem::rename(fresh, path, error);
    if (error) { return false; }
    const File folder(path.parent_path(), O_RDONLY | O_DIRECTORY);
    return folder.isOpen() && folder.flush();
#endif
}

State readState(const Path& root)
{
    const std::optional<std::string> text = readText(root / StateFile);
    return text ? parseState(*text) : State();
}

bool changeState(const Path& root, const std::function<bool(State&)>& edit)
{
    const Path name = root / "state.lock";
    for (int attempt = 0; attempt < LockAttempts; ++attempt)
    {
        {
#ifdef _WIN32
            const File lock(name, GENERIC_WRITE, 0, OPEN_ALWAYS);
            const bool isHeld = lock.isOpen();
            if (!isHeld && ::GetLastError() != ERROR_SHARING_VIOLATION) { return false; }
#else
            const File lock(name, O_WRONLY | O_CREAT);
            if (!lock.isOpen()) { return false; }
            const bool isHeld = lock.lock();
#endif
            if (isHeld)
            {
                const State before = readState(root);
                State next = before;
                if (!edit(next)) { return false; }
                return next == before || replaceText(root / StateFile, formatState(next));
            }
        }
        std::this_thread::sleep_for(LockPause);
    }
    return false;
}

std::optional<std::vector<Listed>> readList(const Path& listFile)
{
    constexpr std::size_t HashLength = 64;
    const std::optional<std::string> text = readText(listFile);
    if (!text || text->empty()) { return std::nullopt; }
    std::vector<Listed> files;
    std::size_t at = 0;
    while (at < text->size())
    {
        const std::size_t end = text->find('\n', at);
        if (end == std::string::npos || end - at < HashLength + 2 || (*text)[at + HashLength] != ' ') { return std::nullopt; }
        Listed one { text->substr(at, HashLength), {} };
        const std::string name = text->substr(at + HashLength + 1, end - at - HashLength - 1);
        if (!std::all_of(one.sha256.begin(), one.sha256.end(), isHex) || !isBelow(name)) { return std::nullopt; }
        one.name = name;
        files.push_back(std::move(one));
        at = end + 1;
    }
    return files;
}

bool isWhole(const Path& folder, const Digest& digest)
{
    const std::optional<std::vector<Listed>> files = readList(folder / ListFile);
    return files && std::all_of(files->begin(), files->end(), [&](const Listed& file) { return digest(folder / file.name) == file.sha256; });
}

bool hasForeignFiles(const Path& folder)
{
    const std::optional<std::vector<Listed>> files = readList(folder / ListFile);
    if (!files) { return true; }
    std::set<Path> known;
    for (const Listed& file : *files) { known.insert(file.name); }
    std::error_code error;
    const std::filesystem::recursive_directory_iterator end;
    for (auto entry = std::filesystem::recursive_directory_iterator(folder, error); !error && entry != end; entry.increment(error))
    {
        std::error_code unknown;
        const Path name = entry->path().lexically_relative(folder);
        // An empty folder may be the user's as well, but there is nothing in it to lose. A link is never one of ours.
        if (entry->is_directory(unknown) && !entry->is_symlink(unknown)) { continue; }
        if (entry->is_symlink(unknown) || (!known.contains(name) && !isOwnNote(name))) { return true; }
    }
    return static_cast<bool>(error);
}

bool removeVersion(const Path& folder, const Path& first)
{
    std::optional<std::vector<Listed>> files = readList(folder / ListFile);
    if (!files) { files = readList(folder / EarlyListFile); }
    if (!files || isBehindALink(folder, first)) { return false; }
    std::error_code error;
    std::filesystem::remove(folder / first, error);
    if (error) { return false; }

    std::set<Path, std::greater<>> folders;                 // The inner ones before those they lie in.
    bool isLeft = false;
    for (const Listed& file : *files)
    {
        if (isBehindALink(folder, file.name)) { isLeft = true; continue; }
        std::filesystem::remove(folder / file.name, error);
        isLeft = isLeft || error;
        for (Path up = file.name.parent_path(); !up.empty(); up = up.parent_path()) { folders.insert(up); }
    }
    if (isLeft) { return false; }                           // The list stays, and with it the next attempt.
    for (const Path& one : folders) { std::filesystem::remove(folder / one, error); }
    for (const char* note : { StateFile, "state.new", "state.lock", EarlyListFile, ListFile }) { std::filesystem::remove(folder / note, error); }
    std::filesystem::remove(folder, error);
    return !error;
}

} // namespace hub::update
