/**
 * @file LoopWatch.h
 * @brief How long the program did not listen. A second thread asks "are you there?" all the time; what counts is how late
 *        the answer comes, which is what a user feels.
 *
 * On a busy computer an answer is late because others had the processor. Where the system tells how long that was, it is
 * taken off, and so is the driver's own work.
 */
#pragma once

#include <QObject>

#include <atomic>
#include <functional>
#include <thread>

namespace stress
{

class LoopWatch : public QObject
{
    Q_OBJECT

public:
    /** `hangs` runs in the other thread once nobody has answered for `hangMs`. It should not return. */
    LoopWatch(int hangMs, std::function<void(int)> hangs);
    ~LoopWatch() override;

    struct Wait
    {
        int ms = 0;
        int atWork = 0;                                     ///< Of these the program was computing. The rest it waited, for a file or for another process. Linux only.
    };
    Wait takeLongest();                                     ///< Since the last call.

    /** The driver looks around: this is not the program's time. */
    class OwnWork
    {
    public:
        explicit OwnWork(LoopWatch& watch) : m_watch(watch), m_since(now()) {}
        ~OwnWork() { m_watch.m_ownWork += now() - m_since; }
        OwnWork(const OwnWork&) = delete;
        OwnWork& operator=(const OwnWork&) = delete;

    private:
        LoopWatch& m_watch;
        qint64 m_since;
    };

private:
    static qint64 now();                                    ///< Microseconds.
    void ask();
    void answer();

    const int m_hangMs;
    const std::function<void(int)> m_hangs;
    std::atomic<qint64> m_askedAt = 0;                      ///< 0: answered.
    std::atomic<bool> m_ends = false;
    qint64 m_ownWork = 0;                                   ///< Microseconds in all.
    qint64 m_ownWorkBefore = 0;                             ///< The same at the last answer.
    qint64 m_othersBefore = 0;
    qint64 m_ranBefore = 0;
    Wait m_longest;
    std::thread m_thread;
};

} // namespace stress
