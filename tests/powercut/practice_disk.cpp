/**
 * @file practice_disk.cpp
 * @brief A disk to practise on: one file over FUSE that lies in memory only, and a record of every write and every flush. Linux, for root.
 *
 *     practice_disk <folder> <image> <record> [milliseconds that a flush takes]
 *
 * Shows in <folder> the file "disk" with the contents of <image>, which stays as it is, and the file "marks". The file "disk" is for a loop
 * device with a file system on it. Whoever writes a line into "marks" leaves it in the record, at that place.
 *
 * Nothing is ever stopped or broken here. A power cut is made afterwards, from the record, see cut.cpp. Ends when the folder is unmounted.
 */
#include "Record.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include <fcntl.h>
#include <linux/falloc.h>
#include <linux/fuse.h>
#include <poll.h>
#include <sys/mount.h>
#include <sys/uio.h>
#include <unistd.h>

using namespace powercut;

namespace
{

constexpr std::uint64_t DiskNumber = 2;
constexpr std::uint64_t MarksNumber = 3;
constexpr std::uint32_t MostWrite = 1024 * 1024;
constexpr std::size_t MostWaiting = 16;                     ///< Messages that are read before the first of them is answered.

using Clock = std::chrono::steady_clock;

struct Flush
{
    std::uint64_t request;
    std::uint64_t covers;
    Clock::time_point due;
};

int device = -1;
std::FILE* record = nullptr;
std::uint8_t* contents = nullptr;
std::uint64_t size = 0;
std::uint64_t events = 0;                                   ///< In the record.
const Clock::time_point begin = Clock::now();

[[noreturn]] void fail(const char* what)
{
    std::fprintf(stderr, "practice_disk: %s: %s\n", what, std::strerror(errno));
    std::exit(1);
}

void answer(std::uint64_t request, int error, const void* body = nullptr, std::size_t bytes = 0)
{
    fuse_out_header head {};
    head.unique = request;
    head.error = error;
    head.len = std::uint32_t(sizeof head + (error ? 0 : bytes));
    iovec parts[] { { &head, sizeof head }, { const_cast<void*>(body), error ? 0 : bytes } };
    // ENOENT: whoever asked has gone.
    if (::writev(device, parts, bytes && !error ? 2 : 1) < 0 && errno != ENOENT) { std::perror("practice_disk: answer"); }
}

void note(Kind kind, std::uint64_t at, std::uint64_t length, std::uint64_t covers, const void* data, std::uint32_t bytes)
{
    Event event;
    event.kind = kind;
    event.bytes = bytes;
    event.at = at;
    event.length = length;
    event.covers = covers;
    event.time = std::uint64_t(std::chrono::nanoseconds(Clock::now() - begin).count());
    if (std::fwrite(&event, sizeof event, 1, record) != 1 || (bytes && std::fwrite(data, bytes, 1, record) != 1)) { fail("the record"); }
    ++events;
}

fuse_attr attributesOf(std::uint64_t number)
{
    fuse_attr is {};
    is.ino = number;
    is.blksize = 4096;
    is.nlink = 1;
    if (number == FUSE_ROOT_ID) { is.mode = S_IFDIR | 0755; is.nlink = 2; }
    else if (number == DiskNumber) { is.mode = S_IFREG | 0600; is.size = size; is.blocks = size / 512; }
    else { is.mode = S_IFREG | 0222; }
    return is;
}

/** False: the folder has been unmounted. */
bool readMessage(std::vector<std::uint8_t>& message, bool wait)
{
    for (;;)
    {
        message.resize(MostWrite + 8192);
        const ssize_t got = ::read(device, message.data(), message.size());
        if (got > 0) { message.resize(std::size_t(got)); return true; }
        if (got < 0 && errno == ENODEV) { return false; }
        if (got < 0 && errno == EAGAIN && !wait) { message.clear(); return true; }
        if (got < 0 && errno != EINTR && errno != EAGAIN && errno != ENOENT) { fail("reading"); }
        if (got < 0 && errno == EAGAIN) { pollfd one { device, POLLIN, 0 }; ::poll(&one, 1, -1); }
    }
}

} // namespace

int main(int count, char* given[])
{
    if (count < 4) { std::fputs("practice_disk <folder> <image> <record> [milliseconds that a flush takes]\n", stderr); return 2; }
    const auto flushTakes = std::chrono::milliseconds(count > 4 ? std::atoi(given[4]) : 0);

    contents = readImage(given[2], size);
    if (!contents) { fail(given[2]); }
    record = std::fopen(given[3], "wbe");
    if (!record) { fail(given[3]); }

    device = ::open("/dev/fuse", O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (device < 0) { fail("/dev/fuse"); }
    const std::string options = "fd=" + std::to_string(device) + ",rootmode=40755,user_id=0,group_id=0,allow_other,max_read="
        + std::to_string(MostWrite);
    if (::mount("practice-disk", given[1], "fuse.practice-disk", MS_NOSUID | MS_NODEV | MS_NOATIME, options.c_str()) != 0) { fail(given[1]); }

    std::vector<std::vector<std::uint8_t>> messages(MostWaiting);
    std::deque<Flush> flushes;
    std::uint64_t answered = 0;                             // Events in the record whose answer has been sent.
    for (bool isThere = true; isThere;)
    {
        if (!flushes.empty())
        {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(flushes.front().due - Clock::now()).count();
            pollfd one { device, POLLIN, 0 };
            if (left > 0) { ::poll(&one, 1, int(left)); }
            if (Clock::now() >= flushes.front().due)
            {
                note(Kind::Flush, 0, 0, flushes.front().covers, nullptr, 0);
                answered = events;
                answer(flushes.front().request, 0);
                flushes.pop_front();
                continue;
            }
        }
        // All that has been asked by now. A flush among it does not cover a write that was asked for at the same time.
        std::size_t have = 0;
        for (; have < messages.size() && isThere; ++have)
        {
            isThere = readMessage(messages[have], have == 0 && flushes.empty());
            if (messages[have].empty()) { break; }
        }
        if (!isThere) { break; }
        const std::uint64_t before = answered;

        for (std::size_t i = 0; i < have; ++i)
        {
            const auto& head = *reinterpret_cast<const fuse_in_header*>(messages[i].data());
            const std::uint8_t* const body = messages[i].data() + sizeof head;
            const auto as = [&]<typename T>(const T*) -> const T& { return *reinterpret_cast<const T*>(body); };
            switch (head.opcode)
            {
            case FUSE_INIT:
            {
                const auto& asked = as(static_cast<const fuse_init_in*>(nullptr));
                fuse_init_out out {};
                out.major = FUSE_KERNEL_VERSION;
                out.minor = std::min<std::uint32_t>(asked.minor, 31);
                out.max_readahead = asked.max_readahead;
                out.flags = asked.flags & (FUSE_BIG_WRITES | FUSE_MAX_PAGES | FUSE_ASYNC_READ);
                out.max_background = 64;
                out.congestion_threshold = 48;
                out.max_write = MostWrite;
                out.max_pages = MostWrite / 4096;
                out.time_gran = 1;
                answer(head.unique, 0, &out, sizeof out);
                break;
            }
            case FUSE_LOOKUP:
            {
                const std::string name(reinterpret_cast<const char*>(body));
                fuse_entry_out out {};
                out.nodeid = name == "disk" ? DiskNumber : name == "marks" ? MarksNumber : 0;
                if (out.nodeid == 0) { answer(head.unique, -ENOENT); break; }
                out.entry_valid = out.attr_valid = 3600;
                out.attr = attributesOf(out.nodeid);
                answer(head.unique, 0, &out, sizeof out);
                break;
            }
            case FUSE_GETATTR:
            case FUSE_SETATTR:
            {
                fuse_attr_out out {};
                out.attr_valid = 3600;
                out.attr = attributesOf(head.nodeid);
                answer(head.unique, 0, &out, sizeof out);
                break;
            }
            case FUSE_OPEN:
            {
                fuse_open_out out {};
                out.open_flags = FOPEN_DIRECT_IO;           // Nothing waits in the kernel: what is asked of the disk gets here at once.
                answer(head.unique, 0, &out, sizeof out);
                break;
            }
            case FUSE_READ:
            {
                const auto& asked = as(static_cast<const fuse_read_in*>(nullptr));
                const std::uint64_t end = head.nodeid == DiskNumber ? std::min(size, asked.offset + asked.size) : 0;
                answer(head.unique, 0, contents + asked.offset, asked.offset < end ? end - asked.offset : 0);
                break;
            }
            case FUSE_WRITE:
            {
                const auto& asked = as(static_cast<const fuse_write_in*>(nullptr));
                const std::uint8_t* const data = body + sizeof asked;
                fuse_write_out out {};
                out.size = asked.size;
                if (head.nodeid == MarksNumber) { note(Kind::Mark, 0, 0, 0, data, asked.size); }
                else if (asked.offset + asked.size > size) { answer(head.unique, -ENOSPC); break; }
                else
                {
                    std::memcpy(contents + asked.offset, data, asked.size);
                    note(Kind::Write, asked.offset, asked.size, 0, data, asked.size);
                }
                answer(head.unique, 0, &out, sizeof out);
                answered = events;
                break;
            }
            case FUSE_FALLOCATE:
            {
                const auto& asked = as(static_cast<const fuse_fallocate_in*>(nullptr));
                const bool isKnown = asked.mode & (FALLOC_FL_PUNCH_HOLE | FALLOC_FL_ZERO_RANGE);
                if (head.nodeid != DiskNumber || !isKnown || asked.offset + asked.length > size)
                {
                    answer(head.unique, -EOPNOTSUPP);
                    break;
                }
                std::memset(contents + asked.offset, 0, asked.length);
                note(Kind::Zeros, asked.offset, asked.length, 0, nullptr, 0);
                answer(head.unique, 0);
                answered = events;
                break;
            }
            case FUSE_FSYNC:
                if (head.nodeid != DiskNumber) { answer(head.unique, 0); break; }
                flushes.push_back({ head.unique, before, Clock::now() + flushTakes });
                break;
            case FUSE_STATFS:
            {
                fuse_statfs_out out {};
                out.st.bsize = out.st.frsize = 4096;
                out.st.namelen = 255;
                answer(head.unique, 0, &out, sizeof out);
                break;
            }
            case FUSE_RELEASE:
            case FUSE_FLUSH:
            case FUSE_DESTROY: answer(head.unique, 0); break;
            case FUSE_FORGET:
            case FUSE_BATCH_FORGET:
            case FUSE_INTERRUPT: break;
            default: answer(head.unique, -ENOSYS);
            }
        }
    }
    if (std::fclose(record) != 0) { fail("the record"); }
    std::printf("practice_disk: %llu events\n", static_cast<unsigned long long>(events));
    return 0;
}
