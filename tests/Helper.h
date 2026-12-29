/**
 * @file Helper.h
 * @brief Other programs that a test needs beside it.
 *
 * They end with the test, however that comes to its end. One that takes too long is killed, and nobody else would ever stop
 * what it has started. On Linux it counts from the thread that starts them, so that has to be the main one.
 */
#pragma once

#include <QCoreApplication>
#include <QProcess>
#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/prctl.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

#ifdef Q_OS_WIN
/** Windows ends all that is in it as soon as nobody has it open any more. Only this process has, and it never closes it. */
inline HANDLE jobOfHelpers()
{
    static const HANDLE job = []
    {
        const HANDLE made = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(made, JobObjectExtendedLimitInformation, &limits, sizeof limits);
        return made;
    }();
    return job;
}
#endif

/** One that needs a process group of its own gets it by setUnixProcessParameters(): the place for a modifier is taken here. */
inline void startHelper(QProcess& process, const QString& program, const QStringList& arguments)
{
#ifdef Q_OS_LINUX
    process.setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGKILL); });
#endif
    process.start(program, arguments);
#ifdef Q_OS_WIN
    if (const HANDLE helper = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(process.processId())))
    {
        AssignProcessToJobObject(jobOfHelpers(), helper);
        CloseHandle(helper);
    }
#endif
}

/** The test's own program once more, in one of the parts that its main() knows. */
inline void startSelf(QProcess& process, const QStringList& arguments)
{
    startHelper(process, QCoreApplication::applicationFilePath(), arguments);
}
