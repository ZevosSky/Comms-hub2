/**
 * @file MemoryStats.cpp
 * @brief Reads /proc or the Windows process counters on a worker thread.
 */
#include "app/MemoryStats.h"

#include <QCoreApplication>
#include <QFile>
#include <QSet>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int IntervalMs = 5000;
constexpr int AsideMs = 30000;

} // namespace

#ifdef Q_OS_WIN

qint64 processMemory(qint64 processId)
{
    // PROCESS_MEMORY_COUNTERS_EX2, spelled out because older SDKs do not have it. Older systems refuse the longer size, or
    // accept it and leave the new fields alone; the private commit charge is the next best figure there.
    struct Counters
    {
        PROCESS_MEMORY_COUNTERS_EX base;
        SIZE_T privateWorkingSet;
        ULONG64 sharedCommit;
    };
    const HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, static_cast<DWORD>(processId));
    if (!process) { return -1; }
    Counters counters = {};
    counters.base.cb = sizeof(counters);
    auto* const basic = reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters);
    qint64 bytes = -1;
    if (::GetProcessMemoryInfo(process, basic, sizeof(counters)) || ::GetProcessMemoryInfo(process, basic, sizeof(counters.base)))
    {
        bytes = static_cast<qint64>(counters.privateWorkingSet > 0 ? counters.privateWorkingSet : counters.base.PagefileUsage);
    }
    ::CloseHandle(process);
    return bytes;
}

#else

qint64 processMemory(qint64 processId)
{
    const QString folder = u"/proc/%1/"_s.arg(processId);
    if (QFile rollup(folder + u"smaps_rollup"_s); rollup.open(QIODevice::ReadOnly))
    {
        // About twenty short lines. Files in /proc report no size, so the limit is what keeps this bounded.
        for (const QByteArray& line : rollup.read(8192).split('\n'))
        {
            if (line.startsWith("Pss:")) { return line.sliced(4).simplified().split(' ').constFirst().toLongLong() * 1024; }
        }
    }
    // Sandboxed renderers may close smaps to other processes. statm stays readable: size, resident, shared, ... in pages.
    if (QFile pages(folder + u"statm"_s); pages.open(QIODevice::ReadOnly))
    {
        const QList<QByteArray> fields = pages.read(256).split(' ');
        if (fields.size() >= 3)
        {
            return qMax<qint64>(0, fields.at(1).toLongLong() - fields.at(2).toLongLong()) * ::sysconf(_SC_PAGESIZE);
        }
    }
    return -1;
}

#endif

MemorySample measureMemory(const MemoryRequest& request, qint64 ownProcessId, const std::function<qint64(qint64)>& read)
{
    QHash<qint64, qint64> known;
    const auto bytesOf = [&](qint64 process)
    {
        const auto it = known.constFind(process);
        return it != known.constEnd() ? it.value() : known.insert(process, qMax<qint64>(0, read(process))).value();
    };

    MemorySample sample;
    QSet<qint64> pages;
    for (auto it = request.services.cbegin(); it != request.services.cend(); ++it)
    {
        const QSet<qint64> own(it->cbegin(), it->cend());
        qint64 bytes = 0;
        for (const qint64 process : own) { bytes += bytesOf(process); }
        pages += own;
        if (!own.isEmpty()) { sample.services.insert(it.key(), bytes); }
    }
    QSet<qint64> shell(request.shared.cbegin(), request.shared.cend());
    shell.insert(ownProcessId);
    shell -= pages;

    sample.shell = 0;
    for (const qint64 process : std::as_const(shell)) { sample.shell += bytesOf(process); }
    sample.total = sample.shell;
    for (const qint64 process : std::as_const(pages)) { sample.total += bytesOf(process); }
    return sample;
}

MemoryStats::MemoryStats(Source source, QObject* parent)
    : QObject(parent), m_source(std::move(source))
{
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(IntervalMs * 2);
    connect(&m_timer, &QTimer::timeout, this, &MemoryStats::sample);
}

MemoryStats::~MemoryStats()
{
    // The worker posts its result to this object, so it has to be done before the object goes.
    m_pool.waitForDone();
}

void MemoryStats::watch(Watched watched)
{
    if (watched == Watched::No) { m_timer.stop(); return; }
    const int interval = watched == Watched::Closely ? IntervalMs : AsideMs;
    const bool sooner = !m_timer.isActive() || interval < m_interval;
    m_interval = interval;                                  // If that is seldom now, the look that is due still comes.
    if (sooner) { sample(); }
}

void MemoryStats::changed()
{
    if (m_timer.remainingTime() > IntervalMs) { m_timer.start(IntervalMs); }
}

void MemoryStats::sample()
{
    m_timer.start(m_interval);
    if (m_running) { return; }
    m_running = true;
    m_pool.start([this, request = m_source(), own = QCoreApplication::applicationPid()]()
    {
        const MemorySample result = measureMemory(request, own, processMemory);
        QMetaObject::invokeMethod(this, [this, result]()
        {
            m_running = false;
            if (m_timer.isActive()) { emit sampled(result); }
        }, Qt::QueuedConnection);
    });
}

} // namespace hub
