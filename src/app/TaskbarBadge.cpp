/**
 * @file TaskbarBadge.cpp
 * @brief Overlay icon and launcher signal.
 */
#include "app/TaskbarBadge.h"

#include <QGuiApplication>

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

TaskbarBadge::~TaskbarBadge()
{
    // The launcher keeps the last count of a program that has gone, so it is cleared on the way out.
    setCount(0);
}

void TaskbarBadge::setCount(int count)
{
    if (count == m_count) { return; }
    m_count = count;
#if defined(Q_OS_WIN)
    qGuiApp->setBadgeNumber(m_count);
#elif defined(COMMSHUB_DBUS)
    QDBusMessage signal = QDBusMessage::createSignal(u"/com/garyyang/commshub/native"_s, u"com.canonical.Unity.LauncherEntry"_s,
                                                     u"Update"_s);
    const QVariantMap state { { u"count"_s, static_cast<qlonglong>(m_count) }, { u"count-visible"_s, m_count > 0 } };
    signal << u"application://com.garyyang.commshub.native.desktop"_s << state;
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) { bus.send(signal); }
#endif
}

} // namespace hub
