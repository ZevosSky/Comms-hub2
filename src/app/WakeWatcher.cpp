/**
 * @file WakeWatcher.cpp
 * @brief logind on Linux, WM_POWERBROADCAST on Windows, QNetworkInformation on both.
 */
#include "app/WakeWatcher.h"

#include <QCoreApplication>
#include <QNetworkInformation>

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

#ifdef COMMSHUB_DBUS
namespace
{
constexpr auto Service = "org.freedesktop.login1"_L1;
constexpr auto Path = "/org/freedesktop/login1"_L1;
constexpr auto Manager = "org.freedesktop.login1.Manager"_L1;
} // namespace
#endif

WakeWatcher::WakeWatcher(QObject* parent)
    : QObject(parent)
{
    m_settling.setSingleShot(true);
    m_settling.setInterval(5000);
    connect(&m_settling, &QTimer::timeout, this, &WakeWatcher::retryWorthwhile);

    // Without a backend the pages' own retry timers still run, only later.
    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Reachability))
    {
        connect(QNetworkInformation::instance(), &QNetworkInformation::reachabilityChanged, this,
                [this](QNetworkInformation::Reachability now)
                {
                    if (now == QNetworkInformation::Reachability::Online) { m_settling.start(); }
                });
    }
#ifdef COMMSHUB_DBUS
    QDBusConnection::systemBus().connect(Service, Path, Manager, u"PrepareForSleep"_s, this, SLOT(onPrepareForSleep(bool)));
    askForTime();
#endif
#ifdef Q_OS_WIN
    QCoreApplication::instance()->installNativeEventFilter(this);
#endif
}

// ~QAbstractNativeEventFilter removes the filter itself.
WakeWatcher::~WakeWatcher() = default;

void WakeWatcher::onPrepareForSleep(bool sleeps)
{
    if (!sleeps) { m_settling.start(); }
    if (std::exchange(m_isGoing, sleeps) == sleeps) { return; }
    if (sleeps) { emit goingToSleep(); }
    else { askForTime(); }
}

void WakeWatcher::letSleep()
{
    m_time.reset();
}

void WakeWatcher::askForTime()
{
#ifdef COMMSHUB_DBUS
    const QDBusConnection bus = QDBusConnection::systemBus();
    if (!bus.isConnected()) { return; }
    QDBusMessage call = QDBusMessage::createMethodCall(Service, Path, Manager, u"Inhibit"_s);
    call << u"sleep"_s << u"Comms Hub"_s << u"Sign-ins are being saved"_s << u"delay"_s;
    auto* const watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* done)
    {
        const QDBusPendingReply<QDBusUnixFileDescriptor> reply = *done;
        if (reply.isValid() && !m_isGoing) { m_time = std::make_shared<QDBusUnixFileDescriptor>(reply.value()); }
        done->deleteLater();
    });
#endif
}

bool WakeWatcher::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result)
{
    Q_UNUSED(result)
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG")
    {
        // Every top-level window gets it, and it becomes one signal.
        const MSG* event = static_cast<MSG*>(message);
        if (event->message == WM_POWERBROADCAST && event->wParam == PBT_APMRESUMEAUTOMATIC) { onPrepareForSleep(false); }
        if (event->message == WM_POWERBROADCAST && event->wParam == PBT_APMSUSPEND) { onPrepareForSleep(true); }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
#endif
    return false;
}

} // namespace hub
