/**
 * @file Tray.cpp
 * @brief Icon, menu and tooltip.
 */
#include "app/Tray.h"

#include <QGuiApplication>
#include <QIcon>
#include <QLoggingCategory>
#include <QMenu>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusServiceWatcher>
#endif

#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

#ifdef Q_OS_WIN
Q_LOGGING_CATEGORY(lcTray, "commshub.tray", QtWarningMsg)
#endif
#ifdef COMMSHUB_DBUS
const QString TrayService = u"org.kde.StatusNotifierWatcher"_s;
#endif

bool isTrayThere()
{
#ifdef COMMSHUB_DBUS
    // Older versions of Qt remember a "no" for the life of the process, so it is not asked while it could only say that.
    // On X11 it has to be: trays of the older kind do not announce themselves on the bus.
    const QDBusConnection bus = QDBusConnection::sessionBus();
    const bool announced = bus.isConnected() && bus.interface()->isServiceRegistered(TrayService);
    if (!announced && QGuiApplication::platformName() != "xcb"_L1) { return false; }
#endif
    return QSystemTrayIcon::isSystemTrayAvailable();
}

} // namespace

Tray::Tray(QObject* parent)
    : QObject(parent)
{
    m_wait.setSingleShot(true);
    connect(&m_wait, &QTimer::timeout, this, &Tray::look);
}

Tray::~Tray() = default;

void Tray::start(int waitMs)
{
#ifdef COMMSHUB_DBUS
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected())
    {
        auto* watcher = new QDBusServiceWatcher(TrayService, bus, QDBusServiceWatcher::WatchForRegistration, this);
        connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, [this]() { look(); emit appeared(); });
        if (waitMs > 0 && !bus.interface()->isServiceRegistered(TrayService))
        {
            m_wait.start(waitMs);
            return;
        }
    }
#else
    Q_UNUSED(waitMs)
#endif
    look();
}

void Tray::look()
{
    m_wait.stop();
    if (!m_icon && isTrayThere()) { create(); } // An icon finds its way into a tray that comes back by itself.
    if (!std::exchange(m_answered, true)) { emit ready(isActive()); }
}

void Tray::create()
{
    m_icon = std::make_unique<QSystemTrayIcon>(QIcon(u":/icon.png"_s));
    connect(m_icon.get(), &QSystemTrayIcon::messageClicked, this, &Tray::messageClicked);
    connect(m_icon.get(), &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason)
    {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) { emit openRequested(); }
#ifdef Q_OS_WIN
        else if (reason == QSystemTrayIcon::Context && m_menu->isVisible()) { giveKeysToMenu(); }
#endif
    });
    rebuildMenu();
    updateToolTip();
    m_icon->show();
}

#ifdef Q_OS_WIN
void Tray::giveKeysToMenu()
{
    // Qt does this only while none of its windows has the keyboard, and it does not notice when a page of Edge has lost it.
    // Without the keyboard the menu knows neither arrows nor Esc, and stays open when the user clicks elsewhere.
    const HWND menu = reinterpret_cast<HWND>(m_menu->winId());
    const HWND before = GetForegroundWindow();
    SetForegroundWindow(menu);
    qCDebug(lcTray) << "menu open. Qt believed the keyboard to be in" << QGuiApplication::focusWindow() << "In front was" << before
                    << "now" << GetForegroundWindow() << "the menu is" << menu;
}
#endif

bool Tray::isActive() const
{
    return m_icon && m_icon->isVisible() && QSystemTrayIcon::isSystemTrayAvailable();
}

void Tray::rebuildMenu()
{
    auto menu = std::make_unique<QMenu>();
    // Where the dock stands in for the window, this has the name it has there.
    const QString openLabel = m_isLocked ? u"Unlock Comms Hub…"_s : m_dockItem == DockItem::Show ? u"Open full window"_s : u"Open Comms Hub"_s;
    connect(menu->addAction(openLabel), &QAction::triggered, this, &Tray::openRequested);
    const QString dockLabel = m_dockItem == DockItem::Unavailable ? u"Dock mode is not available here"_s
        : m_dockItem == DockItem::Enter                           ? u"Enter dock mode"_s
                                                                  : u"Show dock"_s;
    if (!m_isLocked)
    {
        QAction* dock = menu->addAction(dockLabel);
        dock->setEnabled(m_dockItem != DockItem::Unavailable);
        connect(dock, &QAction::triggered, this, &Tray::dockRequested);
    }
    menu->addSeparator();
    if (!m_readyVersion.isEmpty())
    {
        connect(menu->addAction(u"Restart for %1"_s.arg(m_readyVersion)), &QAction::triggered, this, &Tray::restartRequested);
    }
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

void Tray::setReadyVersion(const QString& version)
{
    if (version == m_readyVersion) { return; }
    m_readyVersion = version;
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
    m_icon->setToolTip(m_isLocked ? u"Comms Hub is locked"_s : m_unread > 0 ? u"Comms Hub - %1 unread"_s.arg(shown) : u"Comms Hub"_s);
}

bool Tray::showMessage(const QString& title, const QString& body)
{
    if (!m_icon || !m_icon->isVisible()) { return false; }
    m_icon->showMessage(title, body, m_icon->icon());
    return true;
}

} // namespace hub
