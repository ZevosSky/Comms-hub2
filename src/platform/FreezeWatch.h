/**
 * @file FreezeWatch.h
 * @brief Notices one certain freeze of Qt WebEngine, out of which only a new start leads. Linux only.
 *
 * While Qt draws a page, the main thread holds a lock of the engine and waits for a task on the engine's graphics thread. When that thread is just
 * entering another page, it waits for the same lock, and the task behind it never runs. tests/lab/freeze_lab.cpp brings it about.
 *
 * Nobody has to answer, so an idle computer is not woken for this: the system counts how often a thread has run, and it knows what a thread waits
 * for. It counts as this freeze when for the whole time
 *
 *  - the main thread has waited for one QMutex, without a limit. Whoever computes or reads from a disk does not wait for one. An event loop waits
 *    in poll(), also below a question or a file dialog, and a call to another program waits for a condition, which the system can tell from a mutex
 *  - it is not one that a library has once for the whole program. QtDBus locks such a one until the desktop's message bus has answered. The
 *    engine's are parts of its pages
 *  - the engine's graphics thread, which would unlock it, has waited for a lock or a condition as well
 *  - neither of them has run, not even for a moment, and no debugger is there
 *  - this watch itself was never late. Otherwise the program was stopped, or the computer had no memory to spare, and that time says nothing
 *
 * The clock stands still while the computer sleeps. Where the system does not tell all of this, nothing is ever noticed.
 */
#pragma once

#include <QByteArray>

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace hub
{

class FreezeWatch
{
public:
    struct Pace
    {
        std::chrono::milliseconds look = std::chrono::seconds(8); ///< As long as nothing is wrong. Then it is one short look.
        std::chrono::milliseconds lookAgain = std::chrono::seconds(1);
        std::chrono::milliseconds sure = std::chrono::seconds(20); ///< Since the first look at which it was so.
    };

    /** On the main thread, and before closeMemory(): after that the system does not tell any more what a thread waits for. `act` runs once, on a
     *  thread of its own, and may stay there. */
    explicit FreezeWatch(std::function<void()> act) : FreezeWatch(std::move(act), Pace()) {}
    FreezeWatch(std::function<void()> act, const Pace& pace);
    ~FreezeWatch();
    FreezeWatch(const FreezeWatch&) = delete;
    FreezeWatch& operator=(const FreezeWatch&) = delete;

private:
    void watch(const std::stop_token& stop);
    QByteArray look() const;                                ///< The same text as long as nothing has moved. Empty: it is not this freeze.

    const std::function<void()> m_act;
    const Pace m_pace;
    const int m_mainThread;
    const int m_call;                                       ///< The file in which the system says what the main thread waits for.
    std::mutex m_mutex;
    std::condition_variable_any m_wait;
    std::jthread m_thread;                                  ///< Last: it uses the members above.
};

} // namespace hub
