/**
 * @file tst_app_freeze.cpp
 * @brief When the watch on the engine's freeze strikes, and above all when it does not. tst_engine_vault has what the program does then.
 *
 * The freeze is made with two locks of Qt and a thread that has the name of the engine's, so no graphics card is needed. In real time the watch takes
 * 20 seconds to be sure, here 0.6.
 */
#include "Helper.h"
#include "platform/FreezeWatch.h"
#include "platform/OwnMemory.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QMessageBox>
#include <QMutex>
#include <QProcess>
#include <QReadWriteLock>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSet>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>
#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#endif

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <functional>
#include <mutex>
#include <thread>

#include <linux/futex.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace hub;
using namespace std::chrono_literals;
using namespace Qt::StringLiterals;

namespace
{

constexpr FreezeWatch::Pace Fast { 100ms, 100ms, 600ms };
constexpr int LongMs = 2500;                                ///< Several times as long as the watch needs.
constexpr int PatienceMs = 60000;
const QString FrozenSwitch = u"--frozen"_s;
const QString ClosedSwitch = u"--frozen-and-closed"_s;
const QString SlowSwitch = u"--slow"_s;
constexpr int Struck = 7;

enum class Graphics { WaitsForLock, IsIdle, Works, Wakes, Polls, HasAnotherName };

/** The two threads of the engine as they stand in the freeze, or with the graphics thread in another state. The test's own thread is the other one. */
class Deadlock
{
public:
    explicit Deadlock(Graphics graphics) : m_graphics(graphics)
    {
        m_picture.lock();                                   // Not yet painted. Only the graphics thread says when it is.
        m_pages.lockForRead();
        m_thread = std::thread([this] { run(); });
        while (!m_isThere) { QThread::msleep(1); }
    }
    ~Deadlock()
    {
        m_pages.unlock();
        end();
        m_thread.join();
        m_picture.tryLock();                                // It is, if somebody has waited.
        m_picture.unlock();
    }

    /** Until end(). */
    void wait() { m_picture.lock(); }

    void end()
    {
        if (m_isOver.exchange(true)) { return; }
        m_idle.release();
        m_picture.unlock();
    }

private:
    void run()
    {
        ::prctl(PR_SET_NAME, m_graphics == Graphics::HasAnotherName ? "Chrome_IOThread" : "Chrome_InProcGp");
        m_isThere = true;
        switch (m_graphics)
        {
        case Graphics::WaitsForLock:
        case Graphics::HasAnotherName: m_pages.lockForWrite(); m_pages.unlock(); return;
        case Graphics::IsIdle: m_idle.acquire(); return;
        case Graphics::Works: while (!m_isOver) {} return;
        case Graphics::Wakes: while (!m_idle.tryAcquire(1, 200)) {} return;
        case Graphics::Polls: while (!m_isOver) { ::poll(nullptr, 0, LongMs); } return;
        }
    }

    const Graphics m_graphics;
    QMutex m_picture;
    QReadWriteLock m_pages;
    QSemaphore m_idle;
    std::atomic<bool> m_isThere = false;
    std::atomic<bool> m_isOver = false;
    std::thread m_thread;
};

QSet<int> threads()
{
    QSet<int> all;
    for (const QString& one : QDir(u"/proc/self/task"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) { all.insert(one.toInt()); }
    return all;
}

/** In a process of its own, where somebody else can look at it or stop it. Ends with Struck, or not at all. */
int freezeHere(bool isClosed)
{
    const FreezeWatch watch([] { ::_exit(Struck); }, Fast);
    if (isClosed) { closeMemory(); }
    Deadlock deadlock(Graphics::WaitsForLock);
    std::puts("frozen");
    std::fflush(stdout);
    deadlock.wait();
    return 0;
}

/** Waits for a mutex as well, but one that somebody will unlock who has worked for 0.4 seconds. */
int waitHere()
{
    const FreezeWatch watch([] { ::_exit(Struck); }, Fast);
    Deadlock deadlock(Graphics::IsIdle);
    std::thread other([&]
    {
        std::puts("waiting");
        std::fflush(stdout);
        for (int i = 0; i < 20; ++i) { QThread::msleep(20); }
        deadlock.end();
    });
    deadlock.wait();
    other.join();
    return 0;
}

} // namespace

class TestAppFreeze final : public QObject
{
    Q_OBJECT

private:
    /** Whether the watch strikes while `wait` runs. */
    static bool strikes(const std::function<void()>& wait, const std::function<void()>& act = [] {})
    {
        std::atomic<bool> hasStruck = false;
        const FreezeWatch watch([&] { hasStruck = true; act(); }, Fast);
        wait();
        return hasStruck;
    }

private slots:
    void endsTheFreeze()
    {
        Deadlock deadlock(Graphics::WaitsForLock);
        QSemaphore over;
        std::thread rescue([&] { over.tryAcquire(1, PatienceMs); deadlock.end(); }); // Or a watch that does nothing would stop this test as well.
        const QElapsedTimer time = begun();
        const bool hasStruck = strikes([&] { deadlock.wait(); }, [&] { deadlock.end(); });
        over.release();
        rescue.join();
        QVERIFY(hasStruck);
        QVERIFY2(time.elapsed() >= 600, qPrintable(QString::number(time.elapsed())));
    }

    /** The system tells others nothing then, and ourselves only what has been opened before. */
    void endsItWhenTheMemoryIsClosed()
    {
        QProcess program;
        startSelf(program, { ClosedSwitch });
        QVERIFY(program.waitForFinished(PatienceMs));
        QCOMPARE(program.exitStatus(), QProcess::NormalExit);
        QCOMPARE(program.exitCode(), Struck);
    }

    void leavesAlone_data()
    {
        QTest::addColumn<std::function<void()>>("wait");
        const auto row = [](const char* name, std::function<void()> wait) { QTest::newRow(name) << std::move(wait); };
        row("who computes", [] { for (QElapsedTimer time = begun(); time.elapsed() < LongMs;) {} });
        row("who sleeps", [] { QThread::msleep(LongMs); });
        row("an event loop without events", [] { QTest::qWait(1); QEventLoop loop; QTimer::singleShot(LongMs, &loop, &QEventLoop::quit); loop.exec(); });
        row("a question", []
        {
            QMessageBox box(QMessageBox::Question, u"Question"_s, u"Really?"_s);
            QTimer::singleShot(LongMs, &box, &QDialog::reject);
            box.exec();
        });
        row("a file dialog", []
        {
            QFileDialog dialog;
            dialog.setOption(QFileDialog::DontUseNativeDialog);
            QTimer::singleShot(LongMs, &dialog, &QDialog::reject);
            dialog.exec();
        });
        row("who waits for a program", []
        {
            QProcess program;
            program.start(u"sleep"_s, { u"60"_s });
            program.waitForFinished(LongMs);
            program.kill();
            program.waitForFinished();
        });
        row("who reads what does not come", []
        {
            int ends[2];
            QVERIFY(::pipe(ends) == 0);
            std::thread other([&] { QThread::msleep(LongMs); QCOMPARE(::write(ends[1], "x", 1), 1); });
            char text = 0;
            QCOMPARE(::read(ends[0], &text, 1), 1);
            other.join();
            ::close(ends[0]);
            ::close(ends[1]);
        });
        // All of these wait in the same call as the freeze, and some without a limit.
        row("who waits for a condition", []
        {
            QMutex mutex;
            QWaitCondition condition;
            bool isThere = false;
            std::thread other([&] { QThread::msleep(LongMs); const QMutexLocker lock(&mutex); isThere = true; condition.wakeAll(); });
            {
                const QMutexLocker lock(&mutex);
                while (!isThere) { condition.wait(&mutex); }
            }
            other.join();
        });
        row("who waits for a thread", [] { std::thread([] { QThread::msleep(LongMs); }).join(); });
        row("who waits for a mutex of C++", []
        {
            std::mutex mutex;
            mutex.lock();
            std::thread other([&] { QThread::msleep(LongMs); mutex.unlock(); });
            mutex.lock();
            other.join();
            mutex.unlock();
        });
        row("who waits for a QMutex only so long", [] { QMutex mutex; mutex.lock(); QVERIFY(!mutex.tryLock(LongMs)); mutex.unlock(); });
        row("who waits for anything in the same call, but not for ever", []
        {
            int taken = 3;
            const timespec limit { LongMs / 1000, LongMs % 1000 * 1000000L };
            ::syscall(SYS_futex, &taken, FUTEX_WAIT_PRIVATE, 3, &limit);
        });
        row("who gets a QMutex again and again", []
        {
            constexpr int Times = LongMs / 300;
            QMutex mutex;
            mutex.lock();
            std::thread other([&] { for (int i = 0; i < Times; ++i) { QThread::msleep(300); mutex.unlock(); } });
            for (int i = 0; i < Times; ++i) { mutex.lock(); }
            other.join();
            mutex.unlock();
        });
    }
    /** The graphics thread has nothing to do meanwhile, and so it waits without a limit as well. */
    void leavesAlone()
    {
        QFETCH(const std::function<void()>, wait);
        const Deadlock graphics(Graphics::IsIdle);
        QVERIFY(!strikes(wait));
    }

#ifdef COMMSHUB_DBUS
    /** A portal, the keyring or the tray hangs. */
    void leavesAloneWhoWaitsForTheDesktop()
    {
        QProcess bus;
        startHelper(bus, u"dbus-daemon"_s, { u"--session"_s, u"--nofork"_s, u"--print-address"_s });
        if (!bus.waitForReadyRead(5000)) { QSKIP("This system has no dbus-daemon."); }
        const QString address = QString::fromLatin1(bus.readLine()).trimmed();
        {
            const QDBusConnection us = QDBusConnection::connectToBus(address, u"us"_s);
            const QDBusConnection silent = QDBusConnection::connectToBus(address, u"silent"_s); // Nobody reads what it gets, for we wait.
            QVERIFY(us.isConnected() && silent.isConnected());
            QObject object;
            QVERIFY(QDBusConnection(silent).registerObject(u"/there"_s, &object, QDBusConnection::ExportAllSlots));
            const Deadlock graphics(Graphics::IsIdle);
            QDBusMessage answer;
            QVERIFY(!strikes([&]
            {
                answer = us.call(QDBusMessage::createMethodCall(silent.baseService(), u"/there"_s, u"org.qtproject.Qt.QObject"_s, u"deleteLater"_s), QDBus::Block, LongMs);
            }));
            QCOMPARE(answer.type(), QDBusMessage::ErrorMessage);
        }
        QDBusConnection::disconnectFromBus(u"us"_s);
        QDBusConnection::disconnectFromBus(u"silent"_s);
        bus.kill();
        bus.waitForFinished(5000);
    }

    /**
     * The message bus hangs while somebody connects to it, as the keyring is asked. Qt holds a mutex for all connections meanwhile, and whoever
     * gives one up waits for that without a limit.
     */
    void leavesAloneWhoWaitsForTheMutexOfAnother()
    {
        QProcess bus;
        startHelper(bus, u"dbus-daemon"_s, { u"--session"_s, u"--nofork"_s, u"--print-address"_s });
        if (!bus.waitForReadyRead(5000)) { QSKIP("This system has no dbus-daemon."); }
        const QString address = QString::fromLatin1(bus.readLine()).trimmed();
        QVERIFY(QDBusConnection::connectToBus(address, u"old"_s).isConnected());
        const auto id = pid_t(bus.processId());
        QCOMPARE(::kill(id, SIGSTOP), 0);
        std::thread other([&] { static_cast<void>(QDBusConnection::connectToBus(address, u"new"_s)); });
        QThread::msleep(300);
        std::thread rescue([&] { QThread::msleep(LongMs); ::kill(id, SIGCONT); });
        qint64 waited = 0;
        bool hasStruck = false;
        {
            const Deadlock graphics(Graphics::IsIdle);
            hasStruck = strikes([&]
            {
                const QElapsedTimer time = begun();
                QDBusConnection::disconnectFromBus(u"old"_s);
                waited = time.elapsed();
            });
        }
        rescue.join();
        other.join();
        QDBusConnection::disconnectFromBus(u"new"_s);
        bus.kill();
        bus.waitForFinished(5000);
        QCOMPARE_GE(waited, LongMs - 500);                  // Or this shows nothing.
        QVERIFY(!hasStruck);
    }
#endif

    void leavesAloneWhileTheGraphicsThreadLives_data()
    {
        QTest::addColumn<Graphics>("graphics");
        QTest::newRow("it computes") << Graphics::Works;
        QTest::newRow("it wakes up now and then") << Graphics::Wakes;
        QTest::newRow("it waits for the graphics card") << Graphics::Polls;
        QTest::newRow("there is none") << Graphics::HasAnotherName;
    }
    void leavesAloneWhileTheGraphicsThreadLives()
    {
        QFETCH(const Graphics, graphics);
        Deadlock deadlock(graphics);
        std::thread other([&] { QThread::msleep(LongMs); deadlock.end(); });
        const bool hasStruck = strikes([&] { deadlock.wait(); });
        other.join();
        QVERIFY(!hasStruck);
    }

    /** As when the computer is out of memory: then the watch itself gets its turn too late, and what it sees says little. */
    void leavesAloneWhenItIsLateItself()
    {
        const QSet<int> before = threads();
        std::atomic<bool> hasStruck = false;
        Deadlock deadlock(Graphics::WaitsForLock);
        const QSet<int> withGraphics = threads();
        {
            const FreezeWatch watch([&] { hasStruck = true; }, Fast);
            const QSet<int> own = threads() - withGraphics;
            QCOMPARE(own.size(), 1);
            struct sigaction action {};
            struct sigaction old {};
            action.sa_handler = [](int) { const int error = errno; ::usleep(400000); errno = error; };
            QCOMPARE(::sigaction(SIGUSR1, &action, &old), 0);
            std::thread other([&]
            {
                for (const QElapsedTimer time = begun(); time.elapsed() < LongMs;)
                {
                    ::syscall(SYS_tgkill, ::getpid(), *own.cbegin(), SIGUSR1);
                    QThread::msleep(410);
                }
                deadlock.end();
            });
            deadlock.wait();
            other.join();
            QTest::qWait(450);
            ::sigaction(SIGUSR1, &old, nullptr);
        }
        QVERIFY(!hasStruck);
    }

    void leavesAloneWhoWasStopped()
    {
        QProcess program;
        startSelf(program, { SlowSwitch });
        QVERIFY(program.waitForReadyRead(PatienceMs));
        QTest::qWait(200);
        QCOMPARE(::kill(pid_t(program.processId()), SIGSTOP), 0);
        QTest::qWait(LongMs);
        QCOMPARE(::kill(pid_t(program.processId()), SIGCONT), 0);
        QVERIFY(program.waitForFinished(PatienceMs));
        QCOMPARE(program.exitStatus(), QProcess::NormalExit);
        QCOMPARE(program.exitCode(), 0);
    }

    /** Whoever debugs a freeze does not want it to end. Once he has gone it does. */
    void leavesAloneWhoIsDebugged()
    {
        QProcess program;
        startSelf(program, { FrozenSwitch });
        QVERIFY(program.waitForReadyRead(PatienceMs));
        const auto id = pid_t(program.processId());
        if (::ptrace(PTRACE_SEIZE, id, nullptr, nullptr) != 0) { program.kill(); program.waitForFinished(); QSKIP("This system lets nobody debug."); }
        QVERIFY(!program.waitForFinished(LongMs));
        QCOMPARE(program.state(), QProcess::Running);
        QCOMPARE(::ptrace(PTRACE_INTERRUPT, id, nullptr, nullptr), 0);
        QCOMPARE(::waitpid(id, nullptr, __WALL), id);
        QCOMPARE(::ptrace(PTRACE_DETACH, id, nullptr, nullptr), 0);
        QVERIFY(program.waitForFinished(PatienceMs));
        QCOMPARE(program.exitCode(), Struck);
    }

    void endsWithTheProgram()
    {
        QElapsedTimer time;
        time.start();
        { const FreezeWatch watch([] {}); }                 // As in the program, where it looks every eight seconds.
        QVERIFY(time.elapsed() < 2000);
    }

private:
    static QElapsedTimer begun()
    {
        QElapsedTimer time;
        time.start();
        return time;
    }
};

int main(int argc, char** argv)
{
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && !qEnvironmentVariableIsSet("DISPLAY")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
    QApplication application(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.contains(FrozenSwitch)) { return freezeHere(false); }
    if (arguments.contains(ClosedSwitch)) { return freezeHere(true); }
    if (arguments.contains(SlowSwitch)) { return waitHere(); }
    TestAppFreeze tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_app_freeze.moc"
