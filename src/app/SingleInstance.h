/**
 * @file SingleInstance.h
 * @brief One copy of the app per user and data folder. A second launch asks the first one to show itself.
 *
 * The lock file decides who runs; the socket only carries "show", on Wayland with the launcher's activation token. Two
 * copies on one browser profile would damage it, so a copy that cannot get the lock never starts, even when the first one
 * does not answer.
 */
#pragma once

#include <QLocalServer>
#include <QLockFile>
#include <QObject>

namespace hub
{

class SingleInstance : public QObject
{
    Q_OBJECT

public:
    enum class Role
    {
        Primary,   ///< This copy owns the folder and listens.
        Secondary, ///< Another copy owns it and was asked to show itself. One that is ending is waited for instead.
        Silent,    ///< Another copy owns it but did not answer in time.
        Failed     ///< The lock file could not be created.
    };

    explicit SingleInstance(const QString& dataFolder, QObject* parent = nullptr);
    ~SingleInstance() override;

    Role claim(int timeoutMs = 4000);
    QString serverName() const { return m_name; }

signals:
    void showRequested(const QByteArray& activationToken); ///< The token is in place already. Empty except on Wayland.

private:
    void accept();
    bool notifyOwner(int timeoutMs) const; ///< One attempt.

    QString m_name;
    QLockFile m_lock;
    QLocalServer m_server;
};

} // namespace hub
