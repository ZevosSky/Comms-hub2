/**
 * @file OwnMemory.cpp
 * @brief One switch of the kernel, and who needs it open at the moment.
 */
#include "platform/OwnMemory.h"

#include <cstdlib>

#ifdef __linux__
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace hub
{

#ifdef __linux__

namespace
{

/** What freed memory is filled with. Any number but 0, which switches it off. */
constexpr int Filling = 85;

bool isWanted = false;                                      ///< closeMemory() has been called.
int openings = 0;
rlimit ownCoreLimit {};                                     ///< As this program was started.
bool isLimited = false;

/** Whoever works on the program may want to look into it. The variable means nothing to a program that people get. */
bool isLeftOpen()
{
#ifdef QT_NO_DEBUG
    return false;
#else
    static const bool isSet = std::getenv("COMMSHUB_OPEN_MEMORY") != nullptr;
    return isSet;
#endif
}

/** The kernel writes no core file of a closed process. The limit is for the time before, and for what is started in it: the pages. */
void limitCoreFiles(bool limit)
{
    if (limit == isLimited) { return; }
    if (limit)
    {
        if (getrlimit(RLIMIT_CORE, &ownCoreLimit) != 0) { return; }
        const rlimit none { 0, ownCoreLimit.rlim_max };
        if (setrlimit(RLIMIT_CORE, &none) != 0) { return; }
    }
    // Programs that are started from here, such as a web browser, get back what the user has set.
    else if (setrlimit(RLIMIT_CORE, &ownCoreLimit) != 0) { return; }
    isLimited = limit;
}

void apply()
{
    if (isLeftOpen() || !isWanted) { return; }
    const bool closed = openings == 0;
    if (!closed) { limitCoreFiles(true); }
    prctl(PR_SET_DUMPABLE, closed ? 0 : 1, 0, 0, 0);
    if (closed) { limitCoreFiles(false); }
}

} // namespace

void guardMemory()
{
    if (isLeftOpen()) { return; }
    limitCoreFiles(true);
#ifdef __GLIBC__
    mallopt(M_PERTURB, Filling);
#endif
}

void closeMemory()
{
    isWanted = true;
    apply();
}

bool isOpenToOthers(qint64 processId)
{
    char map[40];
    char memory[40];
    std::snprintf(map, sizeof(map), "/proc/%lld/maps", static_cast<long long>(processId));
    std::snprintf(memory, sizeof(memory), "/proc/%lld/mem", static_cast<long long>(processId));
    const pid_t other = fork();
    if (other == 0)
    {
        // Only async-signal-safe calls between fork and _exit. Some systems keep the memory itself from everybody, and then this
        // would find nothing out. What lies where takes the same right without that rule.
        const bool isOpen = open(map, O_RDONLY | O_CLOEXEC) >= 0 || open(memory, O_RDONLY | O_CLOEXEC) >= 0;
        _exit(isOpen ? 1 : 0);
    }
    int status = 0;
    while (other > 0 && waitpid(other, &status, 0) < 0)
    {
        if (errno != EINTR) { return true; }
    }
    return other < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0;
}

MemoryOpening::MemoryOpening()
{
    ++openings;
    apply();
}

MemoryOpening::~MemoryOpening()
{
    --openings;
    apply();
}

#else

void guardMemory() {}
void closeMemory() {}
bool isOpenToOthers(qint64) { return true; }
MemoryOpening::MemoryOpening() = default;
MemoryOpening::~MemoryOpening() {}

#endif

} // namespace hub
