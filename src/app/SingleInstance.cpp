/**
 * @file SingleInstance.cpp
 * @brief Lock file plus a user-only local socket that understands a single command.
 */
#include "app/SingleInstance.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include <algorithm>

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

// The whole language: "show", or "show token=..." from a Wayland desktop, each on a line of its own.
constexpr QByteArrayView ShowCommand = "show";
constexpr QByteArrayView TokenPrefix = "show token=";
constexpr qsizetype MaxTokenLength = 512;
constexpr qsizetype MaxMessageLength = TokenPrefix.size() + MaxTokenLength + 1;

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

} // namespace

SingleInstance::SingleInstance(const QString& dataFolder, QObject* parent)
    : QObject(parent), m_name(nameFor(dataFolder)), m_lock(dataFolder + u"/instance.lock"_s)
{
    // Never stale by age: the app runs for weeks. A lock whose process has died is still recognised by its id.
    m_lock.setStaleLockTime(0);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    m_server.setMaxPendingConnections(MaxClients);
    connect(&m_server, &QLocalServer::newConnection, this, &SingleInstance::accept);
    // A copy that is ending cannot show itself any more. The next one then waits for the lock.
    connect(qApp, &QCoreApplication::aboutToQuit, &m_server, &QLocalServer::close);
}

SingleInstance::~SingleInstance() = default;

SingleInstance::Role SingleInstance::claim(int timeoutMs)
{
    // The owner may still be starting, between taking the lock and listening, or it may be on its way out.
    const QDeadlineTimer deadline(timeoutMs);
    while (!m_lock.tryLock(0))
    {
        if (m_lock.error() != QLockFile::LockFailedError) { return Role::Failed; }
        if (notifyOwner(static_cast<int>(qMin<qint64>(500, deadline.remainingTime())))) { return Role::Secondary; }
        if (deadline.hasExpired()) { return Role::Silent; }
        QThread::msleep(100);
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
    // Wayland lets a program come to the front only with the token that the launcher gave to the one the user started.
    const QByteArray token = qgetenv("XDG_ACTIVATION_TOKEN");
    const QByteArray message = (isActivationToken(token) ? TokenPrefix.toByteArray() + token : ShowCommand.toByteArray()) + '\n';
    QLocalSocket socket;
    socket.connectToServer(m_name);
    if (!socket.waitForConnected(timeoutMs)) { return false; }
    socket.write(message);
    socket.waitForBytesWritten(500);
    socket.disconnectFromServer();
    return true;
}

void SingleInstance::accept()
{
    while (QLocalSocket* client = m_server.nextPendingConnection())
    {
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
            client->abort();
            client->deleteLater();
            if (!valid) { return; }
            // Qt reads it from here when a window asks to be activated.
            if (!token.isEmpty() && QGuiApplication::platformName().startsWith("wayland"_L1)) { qputenv("XDG_ACTIVATION_TOKEN", token); }
            emit showRequested(token);
        };
        connect(client, &QLocalSocket::readyRead, this, read);
        if (client->bytesAvailable() > 0) { read(); }
    }
}

} // namespace hub
