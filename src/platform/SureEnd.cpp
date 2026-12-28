/**
 * @file SureEnd.cpp
 * @brief See SureEnd.h.
 */
#include "platform/SureEnd.h"

#include <QtGlobal>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace hub
{

void endNow(int code)
{
    std::fflush(nullptr);
#ifdef Q_OS_WIN
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#endif
    std::_Exit(code);
}

void endSurelyWithin(std::chrono::milliseconds patience)
{
    using Clock = std::chrono::steady_clock;
    static std::atomic<Clock::time_point> end;
    static std::atomic<bool> isWatched;
    end = Clock::now() + patience;
    if (isWatched.exchange(true)) { return; }
    // A thread, since the one with the timers is the one that hangs. It ends with the program.
    std::thread([]()
    {
        for (auto until = end.load(); Clock::now() < until; until = end) { std::this_thread::sleep_until(until); }
        std::fputs("Comms Hub: its end took too long and was forced.\n", stderr);
        endNow(0);
    }).detach();
}

} // namespace hub
