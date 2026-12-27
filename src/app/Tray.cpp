/**
 * @file Tray.cpp
 * @brief Icon, menu and tooltip.
 */
#include "app/Tray.h"

#include <QIcon>
#include <QMenu>

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusServiceWatcher>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

Tray::Tray(QObject* parent)
    : QObject(parent)
{
    m_wait.setSingleShot(true);
    connect(&m_wait, &QTimer::timeout, this, &Tray::create);
}

Tray::~Tray() = default;

void Tray::start(int waitMs)
{
#ifdef COMMSHUB_DBUS
    const QString host = u"org.kde.StatusNotifierWatcher"_s;
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (waitMs > 0 && bus.isConnected() && !bus.interface()->isServiceRegistered(host))
    {
        auto* watcher = new QDBusServiceWatcher(host, bus, QDBusServiceWatcher::WatchForRegistration, &m_wait);
        connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &Tray::create);
        m_wait.start(waitMs);
        return;
    }
#else
    Q_UNUSED(waitMs)
#endif
    create();
}

void Tray::create()
{
    if (m_done) { return; }
    m_done = true;
    m_wait.stop();
    if (QSystemTrayIcon::isSystemTrayAvailable())
    {
        m_icon = std::make_unique<QSystemTrayIcon>(QIcon(u":/icon.png"_s));
        connect(m_icon.get(), &QSystemTrayIcon::messageClicked, this, &Tray::messageClicked);
        connect(m_icon.get(), &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason)
        {
            if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) { emit openRequested(); }
        });
        rebuildMenu();
        updateToolTip();
        m_icon->show();
    }
    emit ready(isActive());
}

bool Tray::isActive() const
{
    return m_icon && m_icon->isVisible() && QSystemTrayIcon::isSystemTrayAvailable();
}

void Tray::rebuildMenu()
{
    auto menu = std::make_unique<QMenu>();
    connect(menu->addAction(u"Open full app"_s), &QAction::triggered, this, &Tray::openRequested);
    const QString dockLabel = m_dockItem == DockItem::Unavailable ? u"Dock mode unavailable on Wayland"_s
        : m_dockItem == DockItem::Enter                           ? u"Enter dock mode"_s
                                                                  : u"Show dock"_s;
    QAction* dock = menu->addAction(dockLabel);
    dock->setEnabled(m_dockItem != DockItem::Unavailable);
    connect(dock, &QAction::triggered, this, &Tray::dockRequested);
    menu->addSeparator();
    connect(menu->addAction(u"Quit Comms Hub"_s), &QAction::triggered, this, &Tray::quitRequested);
    // The icon only borrows its menu, so it gets the new one before the old one goes.
    m_icon->setContextMenu(menu.get());
    if (m_menu) { m_menu.release()->deleteLater(); }
    m_menu = std::move(menu);
}

void Tray::setDockItem(DockItem item)
{
    if (item == m_dockItem) { return; }
    m_dockItem = item;
    if (m_icon) { rebuildMenu(); }
}

void Tray::setUnread(int count)
{
    if (count == m_unread) { return; }
    m_unread = count;
    updateToolTip();
}

void Tray::updateToolTip()
{
    if (!m_icon) { return; }
    const QString shown = m_unread > 999 ? u"999+"_s : QString::number(m_unread);
    m_icon->setToolTip(m_unread > 0 ? u"Comms Hub - %1 unread"_s.arg(shown) : u"Comms Hub"_s);
}

bool Tray::showMessage(const QString& title, const QString& body)
{
    if (!m_icon || !m_icon->isVisible()) { return false; }
    m_icon->showMessage(title, body, m_icon->icon());
    return true;
}

} // namespace hub
