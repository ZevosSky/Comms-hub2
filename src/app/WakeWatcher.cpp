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

using namespace Qt::StringLiterals;

namespace hub
{

WakeWatcher::WakeWatcher(QObject* parent)
    : QObject(parent)
{
    m_afterWake.setSingleShot(true);
    m_afterWake.setInterval(5000);
    connect(&m_afterWake, &QTimer::timeout, this, &WakeWatcher::retryWorthwhile);

    // Without a backend the pages' own retry timers still run, only later.
    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Reachability))
    {
        connect(QNetworkInformation::instance(), &QNetworkInformation::reachabilityChanged, this,
                [this](QNetworkInformation::Reachability now)
                {
                    if (now == QNetworkInformation::Reachability::Online) { emit retryWorthwhile(); }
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

void WakeWatcher::onPrepareForSleep(bool goingToSleep)
{
    if (!goingToSleep) { m_afterWake.start(); }
}

bool WakeWatcher::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result)
{
    Q_UNUSED(result)
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG")
    {
        // Every top-level window gets it; the timer turns them into one signal.
        const MSG* event = static_cast<MSG*>(message);
        if (event->message == WM_POWERBROADCAST && event->wParam == PBT_APMRESUMEAUTOMATIC) { m_afterWake.start(); }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
#endif
    return false;
}

} // namespace hub
