/**
 * @file MemoryWatch.cpp
 * @brief Reads /proc/meminfo or asks Windows. Either takes well under a millisecond.
 */
#include "app/MemoryWatch.h"

#include <QFile>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int ShortCheckMs = 5000; ///< Time for one app to go and for its memory to be free.

} // namespace

SystemMemory systemMemory()
{
    SystemMemory memory;
#ifdef Q_OS_WIN
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof(status);
    if (::GlobalMemoryStatusEx(&status)) { memory = { static_cast<qint64>(status.ullTotalPhys), static_cast<qint64>(status.ullAvailPhys) }; }
#else
    QFile file(u"/proc/meminfo"_s);
    if (!file.open(QIODevice::ReadOnly)) { return memory; }
    // Files in /proc report no size, so the limit is what keeps this bounded. Both lines are among the first.
    for (const QByteArray& line : file.read(4096).split('\n'))
    {
        const auto kilobytes = [&line] { return line.simplified().split(' ').value(1).toLongLong(); };
        if (line.startsWith("MemTotal:")) { memory.total = kilobytes() * 1024; }
        else if (line.startsWith("MemAvailable:")) { memory.available = kilobytes() * 1024; }
    }
#endif
    return memory;
}

bool isShort(const SystemMemory& memory)
{
    constexpr qint64 Enough = 1024 * 1024 * 1024;
    return memory.total > 0 && memory.available > 0 && memory.available < std::min(memory.total / 10, Enough);
}

MemoryWatch::MemoryWatch(Reader read, int checkMs, QObject* parent) : QObject(parent), m_read(std::move(read)), m_checkMs(checkMs)
{
    m_timer.setInterval(m_checkMs);
    connect(&m_timer, &QTimer::timeout, this, &MemoryWatch::look);
}

void MemoryWatch::setActive(bool active)
{
    if (active == m_timer.isActive()) { return; }
    if (active) { m_timer.start(m_checkMs); }
    else { m_timer.stop(); }
}

void MemoryWatch::look()
{
    const bool low = isShort(m_read());
    m_timer.setInterval(low ? std::min(m_checkMs, ShortCheckMs) : m_checkMs);
    if (low) { emit ranShort(); }                           // Last: whoever hears it may have the watch stop.
}

} // namespace hub
