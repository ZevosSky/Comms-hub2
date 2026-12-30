/**
 * @file InTheWay.h
 * @brief Somebody who has a file open: a virus scanner, a backup, a browser that is still ending. On Windows nobody can rename a folder around
 *        that file, nor delete it, and that is what these tests are about. On Linux nobody is in anybody's way, so there this program refuses
 *        itself both in his name.
 *
 * For a test program of one source file: it takes the place of two functions of the C library.
 */
#pragma once

#include <QDir>
#include <QFile>
#include <QString>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#endif

#ifndef Q_OS_WIN
namespace in_the_way
{

inline std::mutex mutex;
inline std::string held;                                    ///< One file at a time is enough.

inline bool isHeld(const std::string& file) { const std::lock_guard lock(mutex); return !held.empty() && held == file; }
inline bool isBelow(const std::string& folder) { const std::lock_guard lock(mutex); return held.starts_with(folder + '/'); }

} // namespace in_the_way

extern "C" int rename(const char* from, const char* to) noexcept
{
    if (in_the_way::isHeld(from) || in_the_way::isBelow(from)) { errno = EBUSY; return -1; }
    return ::renameat(AT_FDCWD, from, AT_FDCWD, to);
}

extern "C" int unlink(const char* path) noexcept
{
    if (in_the_way::isHeld(path)) { errno = EBUSY; return -1; }
    return ::unlinkat(AT_FDCWD, path, 0);
}
#endif

/** For as long as this lives, or until he lets go. Whoever only wants to read the file can. */
class InTheWay
{
public:
    explicit InTheWay(const QString& file)
#ifdef Q_OS_WIN
        : m_file(CreateFileW(QDir::toNativeSeparators(file).toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, 0, nullptr)), m_isThere(m_file != INVALID_HANDLE_VALUE)
#else
        : m_isThere(QFile::exists(file))
#endif
    {
#ifndef Q_OS_WIN
        const std::lock_guard lock(in_the_way::mutex);
        in_the_way::held = QFile::encodeName(file).toStdString();
#endif
    }
    ~InTheWay()
    {
        letGo();
        if (m_waits.joinable()) { m_waits.join(); }
    }
    InTheWay(const InTheWay&) = delete;
    InTheWay& operator=(const InTheWay&) = delete;

    /** There is such a file. */
    bool isThere() const { return m_isThere; }
    void letGo()
    {
        const std::lock_guard lock(m_mutex);
        if (std::exchange(m_isOver, true)) { return; }
#ifdef Q_OS_WIN
        CloseHandle(m_file);
#else
        const std::lock_guard other(in_the_way::mutex);
        in_the_way::held.clear();
#endif
        m_changed.notify_all();
    }
    /** Once. */
    void letGoAfter(std::chrono::milliseconds time)
    {
        m_waits = std::thread([this, time]
        {
            {
                std::unique_lock lock(m_mutex);
                m_changed.wait_for(lock, time, [this] { return m_isOver; });
            }
            letGo();
        });
    }

    /** False: nobody is in the way here either. */
    static bool isPossible()
    {
#ifdef Q_OS_WIN
        return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") == nullptr; // Wine renames folders of open files.
#else
        return true;
#endif
    }

private:
#ifdef Q_OS_WIN
    const HANDLE m_file;
#endif
    const bool m_isThere;
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::thread m_waits;
    bool m_isOver = false;
};
