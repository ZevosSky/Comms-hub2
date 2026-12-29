/**
 * @file SingleInstance.h
 * @brief One copy of the app per user and data folder. A second launch asks the first one to show itself.
 *
 * The lock file decides who runs; the socket only carries "show", on Wayland with the launcher's activation token, and the
 * answer "ok". Two copies on one browser profile would damage it, so a copy that cannot get the lock never starts, even when
 * the first one does not answer. One that is ending answers "wait": then the next one waits for longer, and the first one makes haste.
 */
#pragma once

#include <QDeadlineTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QObject>

#include <memory>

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
        Silent,    ///< Another copy owns it but did not answer in time. See ownerMoved().
        Failed     ///< The lock file could not be created.
    };

    explicit SingleInstance(const QString& dataFolder, QObject* parent = nullptr);
    ~SingleInstance() override;

    Role claim(int timeoutMs = 3000);
    /**
     * After Silent: ends that copy, first politely. False when it is not on this computer, is no Comms Hub, or does not go.
     * Its pages go with it. Then claim() again.
     */
    bool endOwner();
    bool canEndOwner() const;
    QString serverName() const { return m_name; }

signals:
    void ownerMoved(); ///< After Silent: the copy that did not answer has done so by now, or has gone. claim() tells which.
    void showRequested(const QByteArray& activationToken); ///< The token is in place already. Empty except on Wayland.
    void nextWaits();  ///< This copy is ending, and the user has already started the next one. Only while there is an event loop.

private:
    enum class Answer { None, Ok, Wait, HungUp };

    void accept();
    Answer notifyOwner(const QDeadlineTimer& deadline); ///< One attempt.
    QLockFile::LockError takeLeftLock();
    QString lockText() const;                           ///< Who the lock file says it belongs to, to notice a change.
    qint64 ownerId() const;                             ///< Its process, or 0 when it can't be ended from here.

    QString m_name;
    bool m_isEnding = false;                            ///< This copy.
    QLockFile m_lock;
    QLocalServer m_server;
    std::unique_ptr<QLocalSocket> m_asked;              ///< To a copy that has not answered yet.
};

/** claim(). When the copy that runs does not answer, the user is asked whether to end it. Silent: that is not possible. */
SingleInstance::Role claimOrAsk(SingleInstance& instance);

} // namespace hub
