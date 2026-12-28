/**
 * @file DesktopMotion.cpp
 * @brief Through the desktop portal, which works in a sandbox too. No answer means that things may move.
 */
#include "app/DesktopMotion.h"

#include "ui/Motion.h"

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

#ifdef COMMSHUB_DBUS

namespace
{
constexpr auto Service = "org.freedesktop.portal.Desktop"_L1;
constexpr auto Path = "/org/freedesktop/portal/desktop"_L1;
constexpr auto Settings = "org.freedesktop.portal.Settings"_L1;
constexpr auto ReducedMotion = "reduced-motion"_L1;
constexpr auto Animations = "enable-animations"_L1;
} // namespace

DesktopMotion::DesktopMotion(QObject* parent) : QObject(parent)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) { return; }
    bus.connect(Service, Path, Settings, u"SettingChanged"_s, this, SLOT(onChanged(QString,QString,QDBusVariant)));
    const auto ask = [&](const QString& group, const QString& key)
    {
        QDBusMessage call = QDBusMessage::createMethodCall(Service, Path, Settings, u"Read"_s);
        call << group << key;
        auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, key](QDBusPendingCallWatcher* done)
        {
            const QDBusPendingReply<QDBusVariant> reply = *done;
            if (reply.isValid()) { take(key, reply.value().variant()); }
            done->deleteLater();
        });
    };
    ask(u"org.freedesktop.appearance"_s, ReducedMotion);
    ask(u"org.gnome.desktop.interface"_s, Animations);
}

void DesktopMotion::onChanged(const QString& group, const QString& key, const QDBusVariant& value)
{
    if (group == "org.freedesktop.appearance"_L1 || group == "org.gnome.desktop.interface"_L1) { take(key, value.variant()); }
}

void DesktopMotion::take(const QString& key, const QVariant& value)
{
    // Read() packs its answer twice.
    const QVariant plain = value.metaType() == QMetaType::fromType<QDBusVariant>() ? value.value<QDBusVariant>().variant() : value;
    if (key == ReducedMotion) { m_reduced = plain.toUInt() == 1; }
    else if (key == Animations) { m_still = plain.metaType() == QMetaType::fromType<bool>() && !plain.toBool(); }
    else { return; }
    motion::setReduced(m_reduced || m_still);
}

#else

DesktopMotion::DesktopMotion(QObject* parent) : QObject(parent) {}
void DesktopMotion::onChanged(const QString&, const QString&, const QDBusVariant&) {}
void DesktopMotion::take(const QString&, const QVariant&) {}

#endif

} // namespace hub
