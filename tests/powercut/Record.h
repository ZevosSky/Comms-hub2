/**
 * @file Record.h
 * @brief What the practice disk has seen, in its order, and how it lies in a file: for practice_disk.cpp, which writes it, and cut.cpp.
 *
 * One Event after the other, each with `bytes` of data behind it if it is a Write or a Mark.
 */
#pragma once

#include <cerrno>
#include <cstdint>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace powercut
{

enum class Kind : std::uint32_t
{
    Write = 1,
    Zeros,                                                  ///< As a write, but without the data. Discarding counts as this, too.
    /** `covers`: how many events were answered before anybody could have asked for this flush. Those are on the disk for good. */
    Flush,
    /** Somebody wrote a line into the file "marks": what the program under test, or the server of its page, has just done. */
    Mark,
};

struct Event
{
    Kind kind = Kind::Write;
    std::uint32_t bytes = 0;                                ///< Of data in the record.
    std::uint64_t at = 0;                                   ///< On the disk.
    std::uint64_t length = 0;                               ///< On the disk.
    std::uint64_t covers = 0;
    std::uint64_t time = 0;                                 ///< Nanoseconds since the disk was there.
};

/** The contents of an image, in memory of our own. Its holes stay holes, there and here. Null: errno says why. */
inline std::uint8_t* readImage(const char* path, std::uint64_t& size)
{
    const int file = ::open(path, O_RDONLY | O_CLOEXEC);
    struct stat now {};
    if (file < 0 || ::fstat(file, &now) != 0) { return nullptr; }
    size = std::uint64_t(now.st_size);
    void* const at = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (at == MAP_FAILED) { return nullptr; }
    auto* const image = static_cast<std::uint8_t*>(at);
    off_t from = ::lseek(file, 0, SEEK_DATA);
    while (from >= 0)
    {
        const off_t end = ::lseek(file, from, SEEK_HOLE);
        while (from < end)
        {
            const ssize_t got = ::pread(file, image + from, std::size_t(end - from), from);
            if (got <= 0) { return nullptr; }
            from += got;
        }
        from = ::lseek(file, from, SEEK_DATA);
    }
    const bool isWhole = errno == ENXIO;                    // Nothing but a hole follows.
    ::close(file);
    return isWhole ? image : nullptr;
}

} // namespace powercut
