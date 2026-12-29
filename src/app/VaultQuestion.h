/**
 * @file VaultQuestion.h
 * @brief From the start of the program until its apps' data is open: whatever the user has to be told or asked on the way there.
 *
 * That it can't be opened happens to honest people: the desktop was changed, the keyring was reset, a folder was copied, a file is damaged.
 * There always is a way on, and none of them deletes anything. Until then no engine may start.
 */
#pragma once

#include "app/ProfileVault.h"

#include <QEventLoop>
#include <QTimer>

#include <memory>

namespace hub
{

class Box;
class PassphraseBox;
class Tray;

class VaultQuestion final : public QObject
{
    Q_OBJECT

public:
    /** `hidden`: nobody has asked for a window. A passphrase then waits in the tray, and what only takes time is not mentioned. */
    VaultQuestion(ProfileVault& vault, bool hidden, int trayWaitMs = 15'000);
    ~VaultQuestion() override;

    /** Why there is a question although the user has not just started the program. It does not wait in the tray then: the apps were open. */
    void setReason(const QString& reason) { m_reason = reason; }
    /** Opens the vault, with an event loop. False: the program ends. */
    bool open();
    /** The user has started the program once more, or clicked on its icon. */
    void call();
    /** By now the user has seen something of the program, and expects its window. */
    bool isCalled() const { return !m_isHidden; }

private:
    void onOpened();
    void onChanged();
    void showWaiting();
    void askForPassphrase();
    void waitInTray();
    bool askWhatToDo();                                     ///< True: open it once more.
    bool startAfresh(QWidget* parent);                      ///< Asks once more. True: the encrypted folder has another name now.
    void end(bool isOpen);

    ProfileVault& m_vault;
    bool m_isHidden;
    const int m_trayWaitMs;
    QString m_reason;
    bool m_isOpen = false;
    QTimer m_patience;                                      ///< Then somebody should be told what it is waiting for.
    QEventLoop m_loop;
    std::unique_ptr<Tray> m_tray;                           ///< Only while it is locked and nobody has asked for a window.
    std::unique_ptr<Box> m_waiting;
    std::unique_ptr<PassphraseBox> m_passphrase;
};

} // namespace hub
