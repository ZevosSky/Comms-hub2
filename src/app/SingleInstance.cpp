/**
 * @file SingleInstance.cpp
 * @brief Lock file plus a user-only local socket that understands a single word.
 */
#include "app/SingleInstance.h"

#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxClients = 4;
constexpr int ClientTimeoutMs = 1000;

QByteArray showCommand()
{
    return QByteArrayLiteral("show");
}

/** Unique per data folder. The folder is inside the user's own profile, so this is per user as well. */
QString nameFor(const QString& dataFolder)
{
    const QByteArray key = QCryptographicHash::hash(QDir(dataFolder).absolutePath().toUtf8(), QCryptographicHash::Sha256);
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

} // namespace

SingleInstance::SingleInstance(const QString& dataFolder, QObject* parent)
    : QObject(parent), m_name(nameFor(dataFolder)), m_lock(dataFolder + u"/instance.lock"_s)
{
    // Never stale by age: the app runs for weeks. A lock whose process has died is still recognised by its id.
    m_lock.setStaleLockTime(0);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    m_server.setMaxPendingConnections(MaxClients);
    connect(&m_server, &QLocalServer::newConnection, this, &SingleInstance::accept);
}

SingleInstance::~SingleInstance() = default;

SingleInstance::Role SingleInstance::claim(int timeoutMs)
{
    if (!m_lock.tryLock(0))
    {
        if (m_lock.error() != QLockFile::LockFailedError) { return Role::Failed; }
        return notifyOwner(timeoutMs) ? Role::Secondary : Role::Silent;
    }

    // This copy holds the lock, so a socket that still exists was left behind by a crash.
    QLocalServer::removeServer(m_name);
    if (!m_server.listen(m_name))
    {
        // Still the only copy. The cost is that a second launch cannot bring this one to the front.
        qWarning("Comms Hub cannot listen for a second launch: %s", qUtf8Printable(m_server.errorString()));
    }
    return Role::Primary;
}

bool SingleInstance::notifyOwner(int timeoutMs) const
{
#ifdef Q_OS_WIN
    // Only the program the user just started may hand the foreground to another one.
    ::AllowSetForegroundWindow(ASFW_ANY);
#endif
    // The owner may still be starting, between taking the lock and listening.
    const QDeadlineTimer deadline(timeoutMs);
    do
    {
        QLocalSocket socket;
        socket.connectToServer(m_name);
        if (socket.waitForConnected(static_cast<int>(qMin<qint64>(500, deadline.remainingTime()))))
        {
            socket.write(showCommand() + '\n');
            socket.waitForBytesWritten(500);
            socket.disconnectFromServer();
            return true;
        }
        QThread::msleep(100);
    } while (!deadline.hasExpired());
    return false;
}

void SingleInstance::accept()
{
    while (QLocalSocket* client = m_server.nextPendingConnection())
    {
        connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
        QTimer::singleShot(ClientTimeoutMs, client, [client]() { client->abort(); client->deleteLater(); });

        const auto read = [this, client]()
        {
            const QByteArray wanted = showCommand() + '\n';
            if (client->bytesAvailable() < wanted.size() && wanted.startsWith(client->peek(wanted.size()))) { return; }
            // Exactly the command and nothing after it. Whatever else arrived is dropped unread.
            const bool valid = client->bytesAvailable() == wanted.size() && client->readAll() == wanted;
            client->disconnect(this);
            client->abort();
            client->deleteLater();
            if (valid) { emit showRequested(); }
        };
        connect(client, &QLocalSocket::readyRead, this, read);
        if (client->bytesAvailable() > 0) { read(); }
    }
}

} // namespace hub
