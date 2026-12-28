/**
 * @file PortalGreeting.cpp
 * @brief Asks the portal whether there is a network. Any answer will do, an error too.
 */
#include "app/PortalGreeting.h"

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QLibrary>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

#ifdef COMMSHUB_DBUS

namespace
{

constexpr char Portal[] = "org.freedesktop.portal.Desktop";
constexpr char Path[] = "/org/freedesktop/portal/desktop";
// Every portal has this one. The others come and go with what the desktop brings along, and one that is missing looks at nobody.
constexpr char Interface[] = "org.freedesktop.portal.NetworkMonitor";
constexpr char Method[] = "GetAvailable";

#ifndef COMMSHUB_NO_PIPEWIRE
/**
 * To share a screen on Wayland the engine calls the portal itself, on the connection that everybody in a process who uses GLib
 * shares. It lasts only as long as somebody holds it, so that is done here. GLib is there when the engine needs it.
 */
void greetForTheEngine()
{
    constexpr int SessionBus = 2;
    constexpr int LongestMs = 1000;                         // The portal has just answered, so it won't take that.
    if (!qEnvironmentVariableIsSet("WAYLAND_DISPLAY")) { return; }
    QLibrary glib(u"gio-2.0"_s, 0);
    const auto connect = reinterpret_cast<void* (*)(int, void*, void**)>(glib.resolve("g_bus_get_sync"));
    const auto stay = reinterpret_cast<void (*)(void*, int)>(glib.resolve("g_dbus_connection_set_exit_on_close"));
    const auto call = reinterpret_cast<void* (*)(void*, const char*, const char*, const char*, const char*, void*, const void*, int, int, void*, void**)>(
        glib.resolve("g_dbus_connection_call_sync"));
    const auto drop = reinterpret_cast<void (*)(void*)>(glib.resolve("g_variant_unref"));
    if (!connect || !stay || !call || !drop) { return; }
    static void* const bus = connect(SessionBus, nullptr, nullptr);
    if (!bus) { return; }
    stay(bus, 0);                                           // Or GLib ends the program along with the bus.
    void* const answer = call(bus, Portal, Path, Interface, Method, nullptr, nullptr, 0, LongestMs, nullptr, nullptr);
    if (answer) { drop(answer); }
}
#else
void greetForTheEngine() {}
#endif

} // namespace

PortalGreeting::PortalGreeting(QObject* parent) : QObject(parent)
{
    const QDBusConnection bus = QDBusConnection::sessionBus(); // The one that Qt's own calls take.
    if (!bus.isConnected()) { return; }
    // A portal that starts again knows nobody.
    auto* watcher = new QDBusServiceWatcher(QLatin1StringView(Portal), bus, QDBusServiceWatcher::WatchForRegistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &PortalGreeting::greet);
    // Later versions of Qt tell the portal our name as soon as events run, and it takes that only from somebody it doesn't know yet.
    m_opening.emplace();
    QMetaObject::invokeMethod(this, &PortalGreeting::ask, Qt::QueuedConnection);
}

void PortalGreeting::greet()
{
    if (m_opening) { return; }                              // A question is under way, and may have started the portal itself.
    m_opening.emplace();
    ask();
}

void PortalGreeting::ask()
{
    const auto question = QDBusMessage::createMethodCall(QLatin1StringView(Portal), QLatin1StringView(Path), QLatin1StringView(Interface),
        QLatin1StringView(Method));
    auto* answer = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(question), this);
    connect(answer, &QDBusPendingCallWatcher::finished, this, [this, answer]()
    {
        if (answer->error().type() != QDBusError::NoReply) { greetForTheEngine(); }
        m_opening.reset();
        answer->deleteLater();
    });
}

#else

PortalGreeting::PortalGreeting(QObject* parent) : QObject(parent) {}
void PortalGreeting::greet() {}
void PortalGreeting::ask() {}

#endif

} // namespace hub
