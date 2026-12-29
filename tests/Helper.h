/**
 * @file Helper.h
 * @brief Other programs that a test needs beside it.
 *
 * On Linux they end with the test, however that comes to its end. One that takes too long is killed, and nobody else would
 * ever stop what it has started. It counts from the thread that starts them, so that has to be the main one.
 */
#pragma once

#include <QCoreApplication>
#include <QProcess>
#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/prctl.h>
#endif

/** One that needs a process group of its own gets it by setUnixProcessParameters(): the place for a modifier is taken here. */
inline void startHelper(QProcess& process, const QString& program, const QStringList& arguments)
{
#ifdef Q_OS_LINUX
    process.setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGKILL); });
#endif
    process.start(program, arguments);
}

/** The test's own program once more, in one of the parts that its main() knows. */
inline void startSelf(QProcess& process, const QStringList& arguments)
{
    startHelper(process, QCoreApplication::applicationFilePath(), arguments);
}
