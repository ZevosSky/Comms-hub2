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
    // This process has closed itself to everybody who asks by a number, see OwnMemory.h.
    const bool isOwn = static_cast<DWORD>(processId) == ::GetCurrentProcessId();
    const HANDLE process = isOwn ? ::GetCurrentProcess()
                                 : ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, static_cast<DWORD>(processId));
    if (!process) { return -1; }
    Counters counters = {};
    counters.base.cb = sizeof(counters);
    auto* const basic = reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters);
    qint64 bytes = -1;
    if (::GetProcessMemoryInfo(process, basic, sizeof(counters)) || ::GetProcessMemoryInfo(process, basic, sizeof(counters.base)))
    {
        bytes = static_cast<qint64>(counters.privateWorkingSet > 0 ? counters.privateWorkingSet : counters.base.PagefileUsage);
    }
    if (!isOwn) { ::CloseHandle(process); }
    return bytes;
}

#else

namespace
{

/** All in bytes. */
struct Rollup
{
    qint64 resident = 0;
    qint64 proportional = -1;                               ///< Shared memory counts by the number of processes that have it.
    qint64 alone = 0;                                       ///< In no other process.
};

Rollup rollupOf(const QString& process)
{
    Rollup result;
    QFile file(u"/proc/%1/smaps_rollup"_s.arg(process));
    if (!file.open(QIODevice::ReadOnly)) { return result; }
    // About twenty short lines. Files in /proc report no size, so the limit is what keeps this bounded.
    for (const QByteArray& line : file.read(8192).split('\n'))
    {
        const auto bytes = [&line] { return line.sliced(line.indexOf(':') + 1).simplified().split(' ').constFirst().toLongLong() * 1024; };
        if (line.startsWith("Rss:")) { result.resident = bytes(); }
        else if (line.startsWith("Pss:")) { result.proportional = bytes(); }
        else if (line.startsWith("Private_Clean:") || line.startsWith("Private_Dirty:")) { result.alone += bytes(); }
    }
    return result;
}

} // namespace

qint64 processMemory(qint64 processId)
{
    if (const qint64 bytes = rollupOf(QString::number(processId)).proportional; bytes >= 0) { return bytes; }
    // Page processes may be closed to others. statm stays readable: size, resident, shared, ... in pages.
    QFile file(u"/proc/%1/statm"_s.arg(processId));
    if (!file.open(QIODevice::ReadOnly)) { return -1; }
    const QList<QByteArray> fields = file.read(256).split(' ');
    if (fields.size() < 3) { return -1; }
    const qint64 page = ::sysconf(_SC_PAGESIZE);
    const qint64 shared = fields.at(2).toLongLong() * page;
    const qint64 alone = qMax<qint64>(0, fields.at(1).toLongLong() * page - shared);
    // Most of what is shared is the engine, and this process has it, too. So it knows how many share it.
    const Rollup own = rollupOf(u"self"_s);
    const double part = own.resident > own.alone ? double(own.proportional - own.alone) / double(own.resident - own.alone) : 1;
    return alone + qint64(double(shared) * qBound(0.0, part, 1.0));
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
