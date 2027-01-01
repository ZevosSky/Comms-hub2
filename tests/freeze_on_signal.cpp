/**
 * @file freeze_on_signal.cpp
 * @brief Loaded into Comms Hub with LD_PRELOAD by tst_engine_vault. On SIGUSR1 the main thread waits from then on like one in QMutex::lock().
 *
 * That is how the freeze of the engine looks from outside, without a graphics card. tests/lab brings about the real one.
 */
#include <cerrno>
#include <csignal>
#include <cstring>

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace
{

void onSignal(int)
{
    int mutex = 3;                                          // As in Qt: taken, and somebody waits for it.
    while (true) { ::syscall(SYS_futex, &mutex, FUTEX_WAIT_PRIVATE, 3, nullptr); }
}

/** The system gives the signal to the main thread. The engine's helpers and the other programs inherit the variable as well. */
[[gnu::constructor]] void begin()
{
    if (std::strcmp(program_invocation_short_name, "comms-hub") == 0) { std::signal(SIGUSR1, onSignal); }
}

} // namespace
