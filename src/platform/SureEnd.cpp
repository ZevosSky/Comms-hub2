/**
 * @file SureEnd.cpp
 * @brief See SureEnd.h.
 */
#include "platform/SureEnd.h"

#include <QtGlobal>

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
    // A thread, since the one with the timers is the one that hangs. It ends with the program.
    std::thread([patience]()
    {
        std::this_thread::sleep_for(patience);
        std::fputs("Comms Hub: its end took too long and was forced.\n", stderr);
        endNow(0);
    }).detach();
}

} // namespace hub
