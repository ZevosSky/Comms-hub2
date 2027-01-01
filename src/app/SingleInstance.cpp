/**
 * @file SingleInstance.cpp
 * @brief Lock file plus a user-only local socket that understands a single command.
 */
#include "app/SingleInstance.h"

#include "boxes/Box.h"
#include "boxes/InputHold.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPushButton>
#include <QStandardPaths>
#include <QSysInfo>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <csignal>
#endif
#ifdef Q_OS_LINUX
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxClients = 4;
constexpr int ClientTimeoutMs = 1000;
constexpr int PoliteEndMs = 1500;
constexpr int EndMs = 5000;
/** For a copy that is ending and has said so. It may have to undo something first, or Edge keeps it. */
constexpr int NextMs = 20'000;
constexpr int ConnectMs = 500;

// The whole language: "show", or "show token=..." from a Wayland desktop, each on a line of its own.
constexpr QByteArrayView ShowCommand = "show";
constexpr QByteArrayView TokenPrefix = "show token=";
constexpr qsizetype MaxTokenLength = 512;
constexpr qsizetype MaxMessageLength = TokenPrefix.size() + MaxTokenLength + 1;
constexpr QByteArrayView OkAnswer = "ok\n";
constexpr QByteArrayView WaitAnswer = "wait\n";

bool isActivationToken(QByteArrayView text)
{
    return !text.isEmpty() && text.size() <= MaxTokenLength && std::ranges::all_of(text, [](char c) { return c > 0x20 && c < 0x7f; });
}

/** Unique per data folder. The folder is inside the user's own profile, so this is per user as well. */
QString nameFor(const QString& dataFolder)
{
    // One name however the folder is written, because the lock file in it is found under every spelling as well.
    QString folder = QFileInfo(dataFolder).canonicalFilePath();
    if (folder.isEmpty()) { folder = QDir(dataFolder).absolutePath(); }
#ifdef Q_OS_WIN
    folder = folder.toLower();
#endif
    const QByteArray key = QCryptographicHash::hash(folder.toUtf8(), QCryptographicHash::Sha256);
    const QString name = u"comms-hub-"_s + QString::fromLatin1(key.toHex().first(16));
#ifdef Q_OS_WIN
    return name;
#else
    // The runtime folder is on local storage, private to the user and cleared at logout. The data folder is the
    // fallback because it is private as well; a shared folder such as /tmp never is.
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    const QFileInfo info(runtime);
    const bool usable = !runtime.isEmpty() && info.isAbsolute() && info.isDir() && info.isWritable();
    return (usable ? runtime : dataFolder) + u'/' + name;
#endif
}

/** As QLockFile writes it. */
QString computerName()
{
#ifdef Q_OS_WIN
    return qEnvironmentVariable("COMPUTERNAME");
#else
    return QSysInfo::machineHostName();
#endif
}

/** The file name of the program that has this number here and now. Empty: nobody, or somebody else's. */
QString programOf(qint64 id)
{
#ifdef Q_OS_WIN
    const HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(id));
    if (!process) { return {}; }
    std::array<wchar_t, 1024> path {};
    DWORD length = static_cast<DWORD>(path.size());
    const bool known = ::QueryFullProcessImageNameW(process, 0, path.data(), &length) != 0;
    ::CloseHandle(process);
    return known ? QFileInfo(QString::fromWCharArray(path.data(), static_cast<qsizetype>(length))).fileName().toLower() : QString();
#else
    QString name = QFileInfo(QFile::symLinkTarget(u"/proc/%1/exe"_s.arg(id))).fileName();
    if (name.endsWith(" (deleted)"_L1)) { name.chop(10); } // Updated while it ran.
    return name;
#endif
}

/**
 * Whether this process listens there. A running copy has closed its memory, and then nobody is told which program it is. But who
 * listens under the name of this folder is a Comms Hub, and the system knows its number. It answers for one that hangs as well.
 */
bool isListener([[maybe_unused]] qint64 id, [[maybe_unused]] const QString& name)
{
#ifdef Q_OS_LINUX
    QLocalSocket socket;
    socket.connectToServer(name);
    ucred listener {};
    socklen_t size = sizeof(listener);
    return socket.waitForConnected(ConnectMs) && ::getsockopt(static_cast<int>(socket.socketDescriptor()), SOL_SOCKET, SO_PEERCRED, &listener, &size) == 0
        && listener.pid == id && listener.uid == ::geteuid();
#else
    return false;
#endif
}

} // namespace

SingleInstance::SingleInstance(const QString& dataFolder, QObject* parent)
    : QObject(parent), m_name(nameFor(dataFolder)), m_lock(dataFolder + u"/instance.lock"_s)
{
    // Never stale by age: the app runs for weeks. A lock whose process has died is still recognised by its id.
    m_lock.setStaleLockTime(0);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    m_server.setMaxPendingConnections(MaxClients);
    connect(&m_server, &QLocalServer::newConnection, this, &SingleInstance::accept);
    // A copy that is ending cannot show itself any more.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { m_isEnding = true; });
}

SingleInstance::~SingleInstance() = default;

SingleInstance::Role SingleInstance::claim(int timeoutMs)
{
    // The owner may still be starting, between taking the lock and listening, or it may be on its way out.
    QDeadlineTimer deadline(timeoutMs);
    Answer answer = Answer::None;
    QString owner = lockText();
    // Under our own number it is from the program that was in this process before and could not end, see startAgain() in main.cpp.
    const bool isTaken = owner == u"%1 %2"_s.arg(QCoreApplication::applicationPid()).arg(computerName()) && takeLeftLock() == QLockFile::NoError;
    while (!isTaken && !m_lock.tryLock(0))
    {
        if (m_lock.error() != QLockFile::LockFailedError) { return Role::Failed; }
        if (const QString now = lockText(); answer == Answer::Wait && now != owner)
        {
            owner = now;                                    // It has gone, and another copy that waited was faster.
            answer = Answer::None;
        }
        // One that hung up has read the message, or is ending. It is not asked twice, only waited for.
        if (answer == Answer::None)
        {
            answer = notifyOwner(deadline);
            if (answer == Answer::Wait) { deadline.setRemainingTime(std::max(timeoutMs, NextMs)); }
        }
        if (answer == Answer::Ok) { return Role::Secondary; }
        if (deadline.hasExpired())
        {
            const QLockFile::LockError error = takeLeftLock();
            if (error == QLockFile::NoError) { break; }
            if (error != QLockFile::LockFailedError) { return Role::Failed; }
            if (const QString now = lockText(); now != owner)
            {
                // Another copy that was started at the same time was faster. It has not been asked yet.
                owner = now;
                answer = Answer::None;
                deadline.setRemainingTime(timeoutMs);
                continue;
            }
            return answer == Answer::HungUp ? Role::Secondary : Role::Silent;
        }
        QThread::msleep(100);
    }

    m_asked.reset();
    // This copy holds the lock, so a socket that still exists was left behind by a crash.
    QLocalServer::removeServer(m_name);
    if (!m_server.listen(m_name))
    {
        // Still the only copy. The cost is that a second launch cannot bring this one to the front.
        qWarning("Comms Hub cannot listen for a second launch: %s", qUtf8Printable(m_server.errorString()));
    }
    return Role::Primary;
}

QLockFile::LockError SingleInstance::takeLeftLock()
{
    // A lock from another computer (a copied or restored folder) or one that a full disk has emptied can't be judged by what
    // it says. The system knows: it does not let go of a file that a living copy holds. One copy at a time, or the second
    // would take away what the first has just made.
    QLockFile turn(m_lock.fileName() + u".rmlock"_s);
    if (!turn.tryLock(EndMs)) { return turn.error(); }
    return m_lock.tryLock(0) || (m_lock.removeStaleLockFile() && m_lock.tryLock(0)) ? QLockFile::NoError : m_lock.error();
}

QString SingleInstance::lockText() const
{
    qint64 id = 0;
    QString computer;
    QString program;
    return m_lock.getLockInfo(&id, &computer, &program) ? u"%1 %2"_s.arg(id).arg(computer) : QString();
}

qint64 SingleInstance::ownerId() const
{
    qint64 id = 0;
    QString computer;
    QString program; // As the file has it, which is no proof.
    if (!m_lock.getLockInfo(&id, &computer, &program) || computer != computerName()) { return 0; }
    // Computers can share a name, and a number gets a new owner. So what counts is the program that has it here and now.
    const qint64 self = QCoreApplication::applicationPid();
    const QString own = programOf(self);
    if (id <= 0 || id > std::numeric_limits<int>::max() || id == self || own.isEmpty()) { return 0; }
    return programOf(id) == own || isListener(id, m_name) ? id : 0;
}

bool SingleInstance::canEndOwner() const
{
    return ownerId() != 0;
}

bool SingleInstance::endOwner()
{
    const auto hasEnded = [this](int waitMs)
    {
        if (!m_lock.tryLock(waitMs)) { return false; }
        m_lock.unlock();
        return true;
    };
    if (hasEnded(0)) { return true; }
    const qint64 id = ownerId();
    if (id == 0) { return false; }
#ifdef Q_OS_WIN
    const HANDLE process = ::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, static_cast<DWORD>(id));
    if (!process) { return false; }
    ::TerminateProcess(process, 1);
    ::WaitForSingleObject(process, EndMs);
    ::CloseHandle(process);
#else
    ::kill(static_cast<pid_t>(id), SIGTERM);
    if (hasEnded(PoliteEndMs)) { return true; }
    if (ownerId() == id) { ::kill(static_cast<pid_t>(id), SIGKILL); }
#endif
    return hasEnded(EndMs);
}

SingleInstance::Answer SingleInstance::notifyOwner(const QDeadlineTimer& deadline)
{
#ifdef Q_OS_WIN
    // Only the program the user just started may hand the foreground to another one.
    ::AllowSetForegroundWindow(ASFW_ANY);
#endif
    // Wayland lets a program come to the front only with the token that the launcher gave to the one the user started.
    const QByteArray token = qgetenv("XDG_ACTIVATION_TOKEN");
    const QByteArray message = (isActivationToken(token) ? TokenPrefix.toByteArray() + token : ShowCommand.toByteArray()) + '\n';
    const auto left = [&deadline](qint64 limit) { return static_cast<int>(std::min(limit, deadline.remainingTime())); };
    m_asked = std::make_unique<QLocalSocket>();
    m_asked->connectToServer(m_name);
    if (!m_asked->waitForConnected(left(ConnectMs))) { m_asked.reset(); return Answer::None; }
    m_asked->write(message);
    // The system takes the message for a copy that hangs as well, so only the answer counts.
    while (!m_asked->peek(WaitAnswer.size()).contains('\n') && m_asked->waitForReadyRead(left(EndMs))) {}
    const QByteArray said = m_asked->peek(WaitAnswer.size());
    if (said.contains('\n') || m_asked->state() != QLocalSocket::ConnectedState)
    {
        m_asked.reset();
        return said == OkAnswer ? Answer::Ok : said == WaitAnswer ? Answer::Wait : Answer::HungUp;
    }
    connect(m_asked.get(), &QLocalSocket::readyRead, this, &SingleInstance::ownerMoved);
    connect(m_asked.get(), &QLocalSocket::disconnected, this, &SingleInstance::ownerMoved);
    return Answer::None;
}

void SingleInstance::accept()
{
    while (QLocalSocket* client = m_server.nextPendingConnection())
    {
        client->setReadBufferSize(MaxMessageLength + 1);
        connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
        QTimer::singleShot(ClientTimeoutMs, client, [client]() { client->abort(); client->deleteLater(); });

        const auto read = [this, client]()
        {
            const QByteArray said = client->peek(MaxMessageLength + 1);
            if (!said.contains('\n') && said.size() <= MaxMessageLength) { return; }
            // Exactly the command and nothing after it. Whatever else arrived is dropped.
            const QByteArrayView line = QByteArrayView(said).chopped(1);
            const bool whole = said.endsWith('\n') && client->bytesAvailable() == said.size();
            const QByteArray token = line.startsWith(TokenPrefix) ? line.sliced(TokenPrefix.size()).toByteArray() : QByteArray();
            const bool valid = whole && (line == ShowCommand || isActivationToken(token));
            client->disconnect(this);
            if (!valid)
            {
                client->abort();
                client->deleteLater();
                return;
            }
            // The other side hangs up once it has read this. On Windows, doing it here could take the answer back.
            client->write((m_isEnding ? WaitAnswer : OkAnswer).toByteArray());
            client->flush();
            if (m_isEnding)
            {
                emit nextWaits();
                return;
            }
            // Qt reads it from here when a window asks to be activated.
            if (!token.isEmpty() && QGuiApplication::platformName().startsWith("wayland"_L1)) { qputenv("XDG_ACTIVATION_TOKEN", token); }
            emit showRequested(token);
        };
        connect(client, &QLocalSocket::readyRead, this, read);
        if (client->bytesAvailable() > 0) { read(); }
    }
}

SingleInstance::Role claimOrAsk(SingleInstance& instance)
{
    for (;;)
    {
        const SingleInstance::Role role = instance.claim();
        if (role != SingleInstance::Role::Silent || !instance.canEndOwner()) { return role; }

        enum : int { Leave, End, Moved };
        Box box(u"Comms Hub"_s, u"Comms Hub does not answer"_s,
                u"It is already running. End it and start again? A call or an unsent message in it would be lost."_s,
                { u"Cancel"_s, u"End it and start again"_s }, nullptr);
        box.setWarning();
        for (QPushButton* button : box.buttons()) { button->setAutoDefault(false); }
        new InputHold(box); // Its child.
        // It may only have been slow. Then nobody has to answer.
        QObject::connect(&instance, &SingleInstance::ownerMoved, &box, [&box]() { box.done(Moved); });
        const int answer = box.exec();
        if (answer == Leave) { return SingleInstance::Role::Secondary; }
        if (answer == End && !instance.endOwner()) { return role; }
    }
}

} // namespace hub
