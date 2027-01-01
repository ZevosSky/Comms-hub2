/**
 * @file FreezeWatch.cpp
 * @brief See FreezeWatch.h.
 */
#include "platform/FreezeWatch.h"

#include <QDir>
#include <QFile>

#include <algorithm>
#include <span>
#include <utility>

#include <fcntl.h>
#include <link.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** As Chromium calls it where it has no process of its own for the graphics card. The system keeps 15 letters. */
constexpr QByteArrayView GraphicsThread = "Chrome_InProcGp";

QByteArray textOf(int thread, QLatin1StringView name)
{
    QFile file(u"/proc/self/task/%1/%2"_s.arg(thread).arg(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/** 0: there is none. */
int graphicsThread()
{
    for (const QString& thread : QDir(u"/proc/self/task"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        if (textOf(thread.toInt(), "comm"_L1).trimmed() == GraphicsThread) { return thread.toInt(); }
    }
    return 0;
}

/** How often it has run. Empty: it does not wait for a lock or a condition, or a debugger has it. */
QByteArray sleepOf(int thread)
{
    if (!textOf(thread, "wchan"_L1).contains("futex")) { return {}; }
    const QByteArray status = textOf(thread, "status"_L1);
    const qsizetype counters = status.indexOf("\nvoluntary_ctxt_switches:");
    return counters > 0 && status.contains("\nState:\tS") && status.contains("\nTracerPid:\t0\n") ? status.sliced(counters) : QByteArray();
}

/** futex(address, FUTEX_WAIT, 3, no limit). The 3 is what Qt writes into a QMutex that somebody waits for. */
bool isForQMutex(const QByteArray& call)
{
    const QList<QByteArray> words = call.split(' ');
    return words.size() > 4 && words[0] == QByteArray::number(SYS_futex) && (words[2].toInt(nullptr, 16) & FUTEX_CMD_MASK) == FUTEX_WAIT
        && words[3] == "0x3" && words[4] == "0x0";
}

/** Qt has some that exist once for the whole program. They lie in the memory of its libraries. */
bool isOfLibrary(const QByteArray& call)
{
    quintptr mutex = call.split(' ').value(1).toULongLong(nullptr, 16);
    return ::dl_iterate_phdr([](dl_phdr_info* one, std::size_t, void* data) -> int
    {
        return std::ranges::any_of(std::span(one->dlpi_phdr, one->dlpi_phnum), [one, address = *static_cast<quintptr*>(data)](const ElfW(Phdr)& part)
        {
            const quintptr begin = one->dlpi_addr + part.p_vaddr;
            return part.p_type == PT_LOAD && address >= begin && address < begin + part.p_memsz;
        });
    }, &mutex) != 0;
}

} // namespace

FreezeWatch::FreezeWatch(std::function<void()> act, const Pace& pace)
    : m_act(std::move(act)), m_pace(pace), m_mainThread(int(::syscall(SYS_gettid))), m_call(::open("/proc/thread-self/syscall", O_RDONLY | O_CLOEXEC))
{
    if (m_call >= 0) { m_thread = std::jthread([this](const std::stop_token& stop) { watch(stop); }); }
}

FreezeWatch::~FreezeWatch()
{
    m_thread = {};                                          // Ends it.
    if (m_call >= 0) { ::close(m_call); }
}

QByteArray FreezeWatch::look() const
{
    char text[256];
    const ssize_t size = ::pread(m_call, text, sizeof text, 0);
    const QByteArray call(text, qMax<ssize_t>(size, 0));
    if (!isForQMutex(call) || isOfLibrary(call)) { return {}; }
    const QByteArray main = sleepOf(m_mainThread);
    const QByteArray graphics = sleepOf(graphicsThread());
    return main.isEmpty() || graphics.isEmpty() ? QByteArray() : call + main + graphics;
}

void FreezeWatch::watch(const std::stop_token& stop)
{
    using Clock = std::chrono::steady_clock;
    QByteArray seen;
    Clock::time_point since;
    Clock::time_point last;
    std::unique_lock lock(m_mutex);
    while (!m_wait.wait_for(lock, stop, seen.isEmpty() ? m_pace.look : m_pace.lookAgain, [&stop] { return stop.stop_requested(); }))
    {
        const QByteArray now = look();
        const Clock::time_point at = Clock::now();
        const bool isLate = at - std::exchange(last, at) > 3 * m_pace.lookAgain;
        if (now != seen || isLate) { since = at; }
        else if (!now.isEmpty() && at - since >= m_pace.sure) { m_act(); return; }
        seen = now;
    }
}

} // namespace hub
