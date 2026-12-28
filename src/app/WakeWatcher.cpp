/**
 * @file WakeWatcher.cpp
 * @brief logind on Linux, WM_POWERBROADCAST on Windows, QNetworkInformation on both.
 */
#include "app/WakeWatcher.h"

#include <QCoreApplication>
#include <QNetworkInformation>

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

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
    QDBusConnection::systemBus().connect(u"org.freedesktop.login1"_s, u"/org/freedesktop/login1"_s,
                                         u"org.freedesktop.login1.Manager"_s, u"PrepareForSleep"_s, this,
                                         SLOT(onPrepareForSleep(bool)));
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
    if (!std::exchange(m_isGoing, sleeps) && sleeps) { emit goingToSleep(); }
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
