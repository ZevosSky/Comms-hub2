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
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace hub
{

namespace
{

std::function<void()> lastAct;
std::atomic_flag isEnding;

} // namespace

void setLastAct(std::function<void()> act)
{
    lastAct = std::move(act);
}

void endNow(int code)
{
    std::fflush(nullptr);
    // Two threads may get here. The second one leaves the end to the first.
    if (isEnding.test_and_set()) { std::this_thread::sleep_for(std::chrono::seconds(5)); }
    else if (lastAct) { lastAct(); }
#ifdef Q_OS_WIN
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#endif
    std::_Exit(code);
}

void endSurelyWithin(std::chrono::milliseconds patience)
{
    // A thread, since the one with the timers is the one that hangs. It ends with the program.
    std::thread([patience]()
    {
        std::this_thread::sleep_for(patience);
        std::fputs("Comms Hub: its end took too long and was forced.\n", stderr);
        endNow(0);
    }).detach();
}

} // namespace hub
