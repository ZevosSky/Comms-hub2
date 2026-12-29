/**
 * @file Tray.h
 * @brief The notification-area icon and its menu. Port of electron/trayController.js.
 *
 * isActive() is the promise "the user can get back from here": the app hides its last window only while it holds.
 */
#pragma once

#include <QObject>
#include <QSystemTrayIcon>
#include <QTimer>

#include <memory>

class QMenu;

namespace hub
{

class Tray : public QObject
{
    Q_OBJECT

public:
    enum class DockItem { Unavailable, Enter, Show };

    explicit Tray(QObject* parent = nullptr);
    ~Tray() override;

    /**
     * Creates the icon and emits ready() once. A Linux desktop that is still starting may take a while to offer a tray, so
     * "no" is the answer only after `waitMs`. A tray that appears later still, with a restarted panel for example, gets
     * its icon then.
     */
    void start(int waitMs);

    bool isActive() const;
    void setDockItem(DockItem item);
    /** Before start(): the apps wait for the passphrase. "Open" then is "Unlock", and there is nothing else to do but quit. */
    void setLocked() { m_isLocked = true; }
    void setUnread(int count);
    void setReadyVersion(const QString& version); ///< Installs with a restart. Empty: there is none.
    bool showMessage(const QString& title, const QString& body); ///< False when there is no icon to show it from.

signals:
    void ready(bool available);
    void appeared();                         ///< The desktop offers a tray now, perhaps again. See isActive().
    void openRequested();
    void dockRequested();
    void restartRequested();                 ///< For the version that is ready.
    void quitRequested();
    void messageClicked();

private:
    void look();
    void create();
    void rebuildMenu();
#ifdef Q_OS_WIN
    void giveKeysToMenu();
#endif
    void updateToolTip();

    std::unique_ptr<QMenu> m_menu;           ///< Declared before the icon: the icon must go first.
    std::unique_ptr<QSystemTrayIcon> m_icon;
    QTimer m_wait;
    DockItem m_dockItem = DockItem::Unavailable;
    QString m_readyVersion;
    int m_unread = 0;
    bool m_isLocked = false;
    bool m_answered = false;
};

} // namespace hub
