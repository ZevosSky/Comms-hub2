/**
 * @file Files.h
 * @brief The few file calls that the labs share.
 */
#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lab
{

/** Without the usual limit of 260 letters, which profiles of Edge go past. */
inline std::wstring longPath(const std::wstring& path) { return path.size() > 2 && path[1] == L':' ? L"\\\\?\\" + path : path; }

inline bool exists(const std::wstring& path) { return GetFileAttributesW(longPath(path).c_str()) != INVALID_FILE_ATTRIBUTES; }

class File
{
public:
    File(const std::wstring& path, DWORD access, DWORD share, DWORD how, DWORD flags = FILE_ATTRIBUTE_NORMAL)
        : m_handle(CreateFileW(longPath(path).c_str(), access, share, nullptr, how, flags, nullptr))
        , m_error(m_handle == INVALID_HANDLE_VALUE ? GetLastError() : 0)
    {
    }
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    explicit operator bool() const { return m_handle != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return m_handle; }
    DWORD error() const { return m_error; } ///< Why it could not be opened.
    void close()
    {
        if (m_handle != INVALID_HANDLE_VALUE) { CloseHandle(m_handle); }
        m_handle = INVALID_HANDLE_VALUE;
    }
    bool write(const void* data, std::size_t size) const
    {
        DWORD done = 0;
        return WriteFile(m_handle, data, static_cast<DWORD>(size), &done, nullptr) && done == size;
    }
    /** How much there was. Not set: an error. */
    std::optional<std::size_t> read(void* data, std::size_t size) const
    {
        std::size_t all = 0;
        while (all < size)
        {
            DWORD done = 0;
            if (!ReadFile(m_handle, static_cast<std::uint8_t*>(data) + all, static_cast<DWORD>(size - all), &done, nullptr)) { return std::nullopt; }
            if (done == 0) { break; }
            all += done;
        }
        return all;
    }

private:
    HANDLE m_handle;
    DWORD m_error;
};

inline File reading(const std::wstring& path)
{
    return File(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING);
}

inline std::optional<std::string> readAll(const std::wstring& path)
{
    const File file = reading(path);
    LARGE_INTEGER size {};
    if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart > 256LL * 1024 * 1024) { return std::nullopt; }
    std::string text(static_cast<std::size_t>(size.QuadPart), '\0');
    const auto read = file.read(text.data(), text.size());
    if (!read) { return std::nullopt; }
    text.resize(*read);
    return text;
}

inline bool writeAll(const std::wstring& path, std::string_view text)
{
    return File(path, GENERIC_WRITE, 0, CREATE_ALWAYS).write(text.data(), text.size());
}

struct Entry
{
    std::wstring name; ///< Below the folder.
    bool isFolder = false;
    FILETIME changed {};
};

/** Folders come before what is in them. Nothing behind a link is followed. */
inline void list(const std::wstring& folder, const std::wstring& below, std::vector<Entry>& found)
{
    WIN32_FIND_DATAW entry;
    const HANDLE search = FindFirstFileW((longPath(folder) + L"\\" + below + L"*").c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) { return; }
    do
    {
        const std::wstring name = entry.cFileName;
        if (name == L"." || name == L".." || (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) { continue; }
        const bool isFolder = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        found.push_back({ below + name, isFolder, entry.ftLastWriteTime });
        if (isFolder) { list(folder, below + name + L"\\", found); }
    } while (FindNextFileW(search, &entry));
    FindClose(search);
}

inline std::vector<Entry> list(const std::wstring& folder)
{
    std::vector<Entry> found;
    list(folder, L"", found);
    return found;
}

inline std::vector<std::wstring> filesIn(const std::wstring& folder)
{
    std::vector<std::wstring> names;
    for (const Entry& entry : list(folder)) { if (!entry.isFolder) { names.push_back(entry.name); } }
    return names;
}

constexpr auto OwnFolder = L"\\webview2-lab-security"; ///< Its name below %LOCALAPPDATA%.

/** A folder of the lab's own with everything in it, and nothing else ever. How much of it somebody would not let go of. */
inline int removeAll(const std::wstring& folder, const std::function<void()>& each = [] {})
{
    if (folder.find(OwnFolder) == folder.npos) { return 0; }
    std::vector<Entry> entries = list(folder);
    std::ranges::reverse(entries);
    int stayed = 0;
    for (const Entry& entry : entries)
    {
        const std::wstring path = longPath(folder + L"\\" + entry.name);
        if (!(entry.isFolder ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str()))) { ++stayed; }
        each();
    }
    RemoveDirectoryW(longPath(folder).c_str());
    return stayed;
}

} // namespace lab
