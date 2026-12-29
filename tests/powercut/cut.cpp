/**
 * @file cut.cpp
 * @brief Makes the copy of a practice disk as a power cut would have left it, out of its record. Touches nothing but the new file.
 *
 *     cut list <record>                                        one line for each mark, and the number of events
 *     cut make <image> <record> <copy> <event> <way> <seed>    the disk as it is when the power goes just before <event>
 *
 * What a flush has covered is there. Of what was written after it, <way> says how much:
 *     all      everything, in its order. As if only the programs had been ended.
 *     none     nothing.
 *     some     each write or not, with a chance that is drawn once for the cut.
 *     torn     the same for every 4096 bytes, or for every 512 in half of the cuts.
 *     late     the later a write, the more likely it is there: what a disk does that takes the newest first.
 *     liar     as none, and the last flush has not happened either, whatever the disk has answered. For the control: this has to be noticed.
 */
#include "Record.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace powercut;

namespace
{

struct Mapped
{
    std::uint8_t* data = nullptr;
    std::uint64_t size = 0;
};

[[noreturn]] void fail(const char* what)
{
    std::fprintf(stderr, "cut: %s: %s\n", what, std::strerror(errno));
    std::exit(1);
}

Mapped readRecord(const char* path)
{
    const int file = ::open(path, O_RDONLY | O_CLOEXEC);
    struct stat now {};
    if (file < 0 || ::fstat(file, &now) != 0) { fail(path); }
    Mapped found { nullptr, std::uint64_t(now.st_size) };
    void* const at = ::mmap(nullptr, found.size, PROT_READ, MAP_PRIVATE | MAP_NORESERVE, file, 0);
    if (at == MAP_FAILED) { fail(path); }
    ::close(file);
    found.data = static_cast<std::uint8_t*>(at);
    return found;
}

struct Step
{
    Event event;
    const std::uint8_t* data;
};

std::vector<Step> stepsOf(const Mapped& record)
{
    std::vector<Step> steps;
    for (std::uint64_t at = 0; at + sizeof(Event) <= record.size;)
    {
        Step step;
        std::memcpy(&step.event, record.data + at, sizeof step.event);
        at += sizeof(Event);
        if (at + step.event.bytes > record.size) { break; }
        step.data = record.data + at;
        at += step.event.bytes;
        steps.push_back(step);
    }
    return steps;
}

void put(const Mapped& disk, const Step& step, std::uint64_t from, std::uint64_t bytes)
{
    if (step.event.at + from + bytes > disk.size) { std::fputs("cut: a write behind the end\n", stderr); std::exit(1); }
    std::uint8_t* const to = disk.data + step.event.at + from;
    if (step.event.kind == Kind::Write) { std::memcpy(to, step.data + from, bytes); }
    else { std::memset(to, 0, bytes); }
}

bool changes(const Step& step) { return step.event.kind == Kind::Write || step.event.kind == Kind::Zeros; }

} // namespace

int main(int count, char* given[])
{
    const std::string what = count > 1 ? given[1] : "";
    if (what == "list" && count == 3)
    {
        const std::vector<Step> steps = stepsOf(readRecord(given[2]));
        std::uint64_t flushes = 0;
        std::uint64_t bytes = 0;
        for (std::size_t i = 0; i < steps.size(); ++i)
        {
            const Event& event = steps[i].event;
            if (event.kind == Kind::Flush) { ++flushes; }
            if (event.kind == Kind::Write) { bytes += event.length; }
            if (event.kind == Kind::Mark)
            {
                const int length = int(event.bytes) - (event.bytes && steps[i].data[event.bytes - 1] == '\n');
                std::printf("%zu %.3f %.*s\n", i, double(event.time) / 1e9, length, steps[i].data);
            }
        }
        std::printf("%zu %.3f END flushes %llu bytes %llu\n", steps.size(), steps.empty() ? 0. : double(steps.back().event.time) / 1e9,
                    static_cast<unsigned long long>(flushes), static_cast<unsigned long long>(bytes));
        return 0;
    }
    if (what != "make" || count != 8)
    {
        std::fputs("cut list <record> | cut make <image> <record> <copy> <event> <way> <seed>\n", stderr);
        return 2;
    }

    Mapped disk;
    disk.data = readImage(given[2], disk.size);
    if (!disk.data) { fail(given[2]); }
    const std::vector<Step> steps = stepsOf(readRecord(given[3]));
    const std::size_t end = std::min<std::size_t>(std::strtoull(given[5], nullptr, 10), steps.size());
    const std::string way = given[6];
    std::mt19937_64 random(std::strtoull(given[7], nullptr, 10) * 1000003 + end);
    std::uniform_real_distribution<double> draw(0., 1.);

    std::size_t sure = 0;
    std::size_t before = 0;
    for (std::size_t i = 0; i < end; ++i)
    {
        if (steps[i].event.kind != Kind::Flush || steps[i].event.covers <= sure) { continue; }
        before = sure;
        sure = steps[i].event.covers;
    }
    if (way == "liar") { sure = before; }
    for (std::size_t i = 0; i < sure; ++i) { if (changes(steps[i])) { put(disk, steps[i], 0, steps[i].event.length); } }

    const double chance = 0.1 + 0.8 * draw(random);
    const std::uint64_t grain = way == "torn" && draw(random) < 0.5 ? 512 : 4096;
    std::uint64_t open = 0;
    std::uint64_t kept = 0;
    for (std::size_t i = sure; i < end; ++i)
    {
        if (!changes(steps[i])) { continue; }
        const std::uint64_t length = steps[i].event.length;
        open += length;
        if (way == "torn")
        {
            for (std::uint64_t from = 0; from < length; from += grain)
            {
                if (draw(random) >= chance) { continue; }
                put(disk, steps[i], from, std::min(grain, length - from));
                kept += std::min(grain, length - from);
            }
            continue;
        }
        const double age = double(i - sure + 1) / double(end - sure);
        const bool isKept = way == "all" || (way == "some" && draw(random) < chance) || (way == "late" && draw(random) < age * age);
        if (isKept) { put(disk, steps[i], 0, length); kept += length; }
    }

    const int copy = ::open(given[4], O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (copy < 0 || ::ftruncate(copy, off_t(disk.size)) != 0) { fail(given[4]); }
    constexpr std::uint64_t Piece = 65536;
    static const std::uint8_t nothing[Piece] {};
    for (std::uint64_t at = 0; at < disk.size; at += Piece)
    {
        const std::uint64_t bytes = std::min(Piece, disk.size - at);
        if (std::memcmp(disk.data + at, nothing, bytes) == 0) { continue; }
        if (::pwrite(copy, disk.data + at, bytes, off_t(at)) != ssize_t(bytes)) { fail(given[4]); }
    }
    ::close(copy);
    std::printf("sure %zu open %llu kept %llu\n", sure, static_cast<unsigned long long>(open), static_cast<unsigned long long>(kept));
    return 0;
}
