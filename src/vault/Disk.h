/**
 * @file Disk.h
 * @brief The few file calls that putting a profile away needs, the same on both systems, so that its tests run on both. Without Qt.
 *
 * What fails says so with the system's own number: 0 is fine. On Windows paths may be longer than 260 letters.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace hub::disk
{

using Path = std::filesystem::path;
using Time = std::int64_t;                                  ///< As the system counts it. Only to be compared and put back.

struct Entry
{
    Path name;                                              ///< Below the folder that was asked for.
    bool isFolder = false;
    std::uint64_t size = 0;
    Time changed = 0;
};

/** Everything below, a folder before what is in it. An error: something could not be read, or is a link or neither file nor folder.
 *  Then `found` holds the rest. `where` becomes what it was. */
[[nodiscard]] int list(const Path& folder, std::vector<Entry>& found, Path* where = nullptr);

bool exists(const Path& path);
/** In one step, and over a file that is there. A folder is refused on Windows as long as anybody has one of its files open. */
[[nodiscard]] int move(const Path& from, const Path& to);
/** Virus scanners and backups hold files for a moment, so this tries for up to a second. Afterwards it is on the disk, and with it all the
 *  renaming and deleting before it. */
[[nodiscard]] int moveSurely(const Path& from, const Path& to);
[[nodiscard]] int makeFolder(const Path& path);
[[nodiscard]] int setTime(const Path& path, Time changed);
int remove(const Path& path, bool isFolder);                ///< Not there: fine.
std::uint64_t freeBytes(const Path& path);                  ///< The largest number if nobody knows.

// Two of our own that say it best with a number of the system.
#ifdef _WIN32
inline constexpr int NotTheSame = 23;                       ///< ERROR_CRC
inline constexpr int NoSuchName = 123;                      ///< ERROR_INVALID_NAME
#else
inline constexpr int NotTheSame = 5;                        ///< EIO
inline constexpr int NoSuchName = 84;                       ///< EILSEQ
#endif
bool isFull(int error);                                     ///< No room, or not as much for this user.
bool isInUse(int error);                                    ///< Somebody else has it.
std::string words(int error);

/** Whether anybody else has the file open. It is not opened for that, which could be in a browser's way. Linux does not say: false. */
bool isTaken(const Path& path);

/** Not for two threads at once. */
class File
{
public:
    enum class For
    {
        Reading,
        Making,                                             ///< It may not be there yet, and nobody else gets it meanwhile.
        Flushing,                                           ///< One that is there. Nothing is written.
    };

    File() = default;
    File(const Path& path, For what);
    ~File() { static_cast<void>(close()); }
    File(File&& other) noexcept : m_handle(std::exchange(other.m_handle, None)), m_error(other.m_error) {}
    File& operator=(File&&) = delete;

    explicit operator bool() const { return m_handle != None; }
    int error() const { return m_error; }                   ///< Of the last thing that went wrong.

    /** So that it lies in one piece. Never an error. */
    void expect(std::uint64_t bytes);
    [[nodiscard]] bool write(const void* from, std::size_t bytes);
    /** `got` is less only at the end of the file. */
    [[nodiscard]] bool read(void* into, std::size_t bytes, std::size_t& got);
    [[nodiscard]] bool setTime(Time changed);
    /** From the system's memory to the disk. The disk itself may keep it in its own memory until sync(). */
    [[nodiscard]] bool handOver();
    /** The same, and then the disk writes what is in its own memory: also what other files have handed over. Milliseconds. */
    [[nodiscard]] bool sync();
    [[nodiscard]] bool close();

private:
#ifdef _WIN32
    using Handle = void*;
    static inline const Handle None = reinterpret_cast<void*>(std::intptr_t(-1));
#else
    using Handle = int;
    static constexpr Handle None = -1;
#endif
    bool fail();

    Handle m_handle = None;
    int m_error = 0;
};

} // namespace hub::disk
