/**
 * @file Notifier.h
 * @brief Desktop notifications: org.freedesktop.Notifications over D-Bus, or the tray icon's message where there is none.
 *
 * Texts arrive cleaned (NotificationPolicy). Everything here is asynchronous and bounded: at most 50 shown
 * notifications are remembered for their click, and at most 20 wait for a notification server to start.
 */
#pragma once

#include "core/NotificationPolicy.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>

namespace hub
{

class Tray;

struct Toast
{
    QString group;                  ///< Service id; empty for the app's own messages.
    QString tag;                    ///< A new toast replaces the one of its group with the same non-empty tag.
    QString title;
    QString body;                   ///< Plain text.
    bool silent = false;
    std::function<void()> clicked;
    std::function<void()> closed;   ///< The user dismissed it. Not called for a timeout.
};

class Notifier : public QObject
{
    Q_OBJECT

public:
    explicit Notifier(Tray* tray, QObject* parent = nullptr);

    void show(Toast toast);
    void forget(const QString& group); ///< Withdraws the group's notifications and drops their callbacks.
    qsizetype trackedCount() const { return m_shown.size() + m_waiting.size(); }

    /** The body as the server wants it: markup characters escaped when the server reads markup. */
    static QString bodyFor(const QString& plain, bool serverReadsMarkup);

signals:
    void openRequested(); ///< A click on a tray message, and nobody can tell on which.

private slots:
    void onActionInvoked(uint id, const QString& action);
    void onNotificationClosed(uint id, uint reason);
    void onActivationToken(uint id, const QString& token);

private:
    enum class Server { Unknown, Asking, Ready, Missing };
    struct Shown
    {
        uint id = 0;
        Toast toast;
    };

    void askServer();
    void send(const Toast& toast);
    void remember(uint id, const Toast& toast);
    void showInTray(const Toast& toast);
    void withdraw(uint id);
    std::optional<Shown> take(uint id);

    QPointer<Tray> m_tray;
    Server m_server = Server::Unknown;
    bool m_markup = false;
    int m_sending = 0;
    QList<Toast> m_waiting;             ///< Until the server has said what it can do.
    QList<Shown> m_shown;               ///< Oldest first.
    std::function<void()> m_trayClick;  ///< Of the last message. See LastAlert.
    LastAlert m_trayAlert;
};

} // namespace hub
