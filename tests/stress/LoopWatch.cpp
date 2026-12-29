/**
 * @file LoopWatch.cpp
 * @brief See LoopWatch.h.
 */
#include "LoopWatch.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <utility>

namespace stress
{

namespace
{

constexpr auto Interval = std::chrono::milliseconds(8);

/** Microseconds for which this thread ran, and was ready to run while others had the processor. 0 where nobody counts them. */
std::pair<qint64, qint64> ranAndWaited()
{
#ifdef Q_OS_LINUX
    std::FILE* file = std::fopen("/proc/thread-self/schedstat", "r");
    if (!file) { return {}; }
    unsigned long long ran = 0, waited = 0;
    const int read = std::fscanf(file, "%llu %llu", &ran, &waited);
    std::fclose(file);
    return read == 2 ? std::pair(qint64(ran / 1000), qint64(waited / 1000)) : std::pair<qint64, qint64>();
#else
    return {};
#endif
}

} // namespace

LoopWatch::LoopWatch(int hangMs, std::function<void(int)> hangs) : m_hangMs(hangMs), m_hangs(std::move(hangs)), m_othersBefore(ranAndWaited().second)
{
    m_ranBefore = ranAndWaited().first;
    m_thread = std::thread([this] { ask(); });
}

LoopWatch::~LoopWatch()
{
    m_ends = true;
    m_thread.join();
}

qint64 LoopWatch::now()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void LoopWatch::ask()
{
    while (!m_ends)
    {
        if (m_askedAt == 0)
        {
            m_askedAt = now();
            QMetaObject::invokeMethod(this, [this] { answer(); }, Qt::QueuedConnection);
        }
        else if (const qint64 silent = (now() - m_askedAt) / 1000; m_askedAt != 0 && silent > m_hangMs) { m_hangs(int(silent)); return; }
        std::this_thread::sleep_for(Interval);
    }
}

void LoopWatch::answer()
{
    const qint64 late = now() - m_askedAt;
    const auto [ran, others] = ranAndWaited();
    const qint64 excused = (others - m_othersBefore) + (m_ownWork - m_ownWorkBefore);
    if (const int wait = int(std::max<qint64>(0, late - excused) / 1000); wait > m_longest.ms) { m_longest = { wait, int(std::clamp<qint64>((ran - m_ranBefore) / 1000, 0, wait)) }; }
    m_ranBefore = ran;
    m_othersBefore = others;
    m_ownWorkBefore = m_ownWork;
    m_askedAt = 0;
}

LoopWatch::Wait LoopWatch::takeLongest()
{
    return std::exchange(m_longest, {});
}

} // namespace stress
