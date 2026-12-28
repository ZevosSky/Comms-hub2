/**
 * @file Notifier.cpp
 * @brief The D-Bus conversation with the notification server, and the fallback.
 */
#include "app/Notifier.h"

#include "app/MonotonicClock.h"
#include "app/Tray.h"

#include <QGuiApplication>

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr qsizetype MaxShown = 50;
constexpr qsizetype MaxWaiting = 20;
constexpr int MaxSending = 20;

#ifdef COMMSHUB_DBUS
constexpr int CallTimeoutMs = 10000;
constexpr uint ReasonExpired = 1;

QString serviceName() { return u"org.freedesktop.Notifications"_s; }
QString objectPath() { return u"/org/freedesktop/Notifications"_s; }

QDBusMessage methodCall(const QString& method)
{
    return QDBusMessage::createMethodCall(serviceName(), objectPath(), serviceName(), method);
}
#endif

} // namespace

Notifier::Notifier(Tray* tray, QObject* parent)
    : QObject(parent), m_tray(tray)
{
    if (m_tray)
    {
        connect(m_tray, &Tray::messageClicked, this, [this]()
        {
            const auto clicked = m_trayAlert.clicked(monotonicMs()) ? std::exchange(m_trayClick, nullptr) : nullptr;
            if (clicked) { clicked(); }
            else { emit openRequested(); }
        });
    }
#ifdef COMMSHUB_DBUS
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
    {
        m_server = Server::Missing;
        return;
    }
    // Matched by the sender's bus name, so no other program can fake a click.
    bus.connect(serviceName(), objectPath(), serviceName(), u"ActionInvoked"_s, this, SLOT(onActionInvoked(uint,QString)));
    bus.connect(serviceName(), objectPath(), serviceName(), u"NotificationClosed"_s, this, SLOT(onNotificationClosed(uint,uint)));
    bus.connect(serviceName(), objectPath(), serviceName(), u"ActivationToken"_s, this, SLOT(onActivationToken(uint,QString)));

    // Another server starts counting from one again, so ids of the old one must not match its notifications.
    auto* watcher = new QDBusServiceWatcher(serviceName(), bus, QDBusServiceWatcher::WatchForUnregistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this]()
    {
        m_shown.clear();
        if (m_server != Server::Asking) { m_server = Server::Unknown; }
    });
#else
    m_server = Server::Missing;
#endif
}

QString Notifier::bodyFor(const QString& plain, bool serverReadsMarkup)
{
    return serverReadsMarkup ? plain.toHtmlEscaped() : plain;
}

void Notifier::show(Toast toast)
{
    switch (m_server)
    {
    case Server::Missing:
        showInTray(toast);
        return;
    case Server::Ready:
        send(toast);
        return;
    case Server::Unknown:
    case Server::Asking:
        m_waiting.append(std::move(toast));
        if (m_waiting.size() > MaxWaiting) { m_waiting.removeFirst(); }
        if (m_server == Server::Unknown) { askServer(); }
        return;
    }
}

void Notifier::showInTray(const Toast& toast)
{
    if (!m_tray || !m_tray->showMessage(toast.title, toast.body)) { return; }
    m_trayClick = toast.clicked;
    m_trayAlert.shown(toast.group, monotonicMs());
}

std::optional<Notifier::Shown> Notifier::take(uint id)
{
    for (qsizetype i = 0; i < m_shown.size(); ++i)
    {
        if (m_shown.at(i).id == id) { return m_shown.takeAt(i); }
    }
    return std::nullopt;
}

void Notifier::remember(uint id, const Toast& toast)
{
    take(id);
    m_shown.append({ id, toast });
    if (m_shown.size() > MaxShown) { m_shown.removeFirst(); }
}

void Notifier::forget(const QString& group)
{
    m_waiting.removeIf([&](const Toast& toast) { return toast.group == group; });
    QList<uint> ids;
    for (const Shown& shown : std::as_const(m_shown)) { if (shown.toast.group == group) { ids.append(shown.id); } }
    for (const uint id : std::as_const(ids)) { take(id); withdraw(id); }
}

void Notifier::onActionInvoked(uint id, const QString& action)
{
    if (action != "default"_L1) { return; }
    const std::optional<Shown> shown = take(id);
    if (!shown) { return; }
    // Some servers leave it on screen after the click.
    withdraw(id);
    if (shown->toast.clicked) { shown->toast.clicked(); }
}

void Notifier::onActivationToken(uint id, const QString& token)
{
    // Wayland only lets a window come forward with a token from the program the user clicked in. Qt reads it from here.
    const auto mine = [id](const Shown& shown) { return shown.id == id; };
    if (std::none_of(m_shown.cbegin(), m_shown.cend(), mine) || token.size() > 512) { return; }
    if (QGuiApplication::platformName().startsWith("wayland"_L1)) { qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8()); }
}

#ifdef COMMSHUB_DBUS

void Notifier::onNotificationClosed(uint id, uint reason)
{
    // An expired one often moves to the desktop's notification list, where it can still be clicked.
    if (reason == ReasonExpired) { return; }
    const std::optional<Shown> shown = take(id);
    if (shown && shown->toast.closed) { shown->toast.closed(); }
}

void Notifier::askServer()
{
    m_server = Server::Asking;
    // This also starts a server that the desktop launches on demand.
    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(methodCall(u"GetCapabilities"_s), CallTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher]()
    {
        const QDBusPendingReply<QStringList> reply = *watcher;
        watcher->deleteLater();
        m_server = reply.isError() ? Server::Missing : Server::Ready;
        m_markup = !reply.isError() && reply.value().contains("body-markup"_L1);
        const QList<Toast> waiting = std::exchange(m_waiting, {});
        for (const Toast& toast : waiting)
        {
            if (m_server == Server::Ready) { send(toast); }
            else { showInTray(toast); }
        }
        // Without a server now, one may still appear later (a desktop that is starting up). Ask again next time.
        if (m_server == Server::Missing) { m_server = Server::Unknown; }
    });
}

void Notifier::send(const Toast& toast)
{
    if (m_sending >= MaxSending) { return; }
    uint replaces = 0;
    if (!toast.tag.isEmpty())
    {
        for (const Shown& shown : std::as_const(m_shown))
        {
            if (shown.toast.group == toast.group && shown.toast.tag == toast.tag) { replaces = shown.id; }
        }
    }
    QVariantMap hints { { u"desktop-entry"_s, u"com.garyyang.commshub.native"_s } };
    if (toast.silent) { hints.insert(u"suppress-sound"_s, true); }

    QDBusMessage call = methodCall(u"Notify"_s);
    call << u"Comms Hub"_s << replaces << u"com.garyyang.commshub.native"_s << toast.title << bodyFor(toast.body, m_markup)
         << QStringList { u"default"_s, u"Open"_s } << hints << -1;
    ++m_sending;
    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, CallTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, toast]()
    {
        --m_sending;
        const QDBusPendingReply<uint> reply = *watcher;
        watcher->deleteLater();
        if (!reply.isError()) { remember(reply.value(), toast); }
    });
}

void Notifier::withdraw(uint id)
{
    QDBusMessage call = methodCall(u"CloseNotification"_s);
    call << id;
    call.setAutoStartService(false);
    QDBusConnection::sessionBus().send(call);
}

#else

void Notifier::onNotificationClosed(uint, uint) {}
void Notifier::askServer() { m_server = Server::Missing; }
void Notifier::send(const Toast&) {}
void Notifier::withdraw(uint) {}

#endif

} // namespace hub
