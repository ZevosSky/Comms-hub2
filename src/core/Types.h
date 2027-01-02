/**
 * @file Types.h
 * @brief Plain data shared by every layer. No behaviour, no engine or widget types.
 */
#pragma once

#include <QHash>
#include <QList>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>

namespace hub
{

struct NotificationSettings
{
    bool desktopEnabled = true;
    bool badgeEnabled = true;
    bool operator==(const NotificationSettings&) const = default;
};

/** One web app in the rail. */
struct Service
{
    QString id;                 ///< Stable. Also names the app's isolated browser profile.
    QString name;
    QUrl url;                   ///< Always http(s) after normalisation.
    QString icon;               ///< "builtin:<key>" or a file name inside the icons folder. Never a path from outside.
    bool builtIn = false;
    bool enabled = true;
    bool keepAlive = false;     ///< Wins over shortChecks.
    bool badgeFromTitle = true; ///< False for apps whose title never carries a count (Slack).
    double zoom = 1.0;          ///< 0.5 .. 2.0
    QString userAgent;          ///< Empty: the engine's own, see userAgentFor().
    NotificationSettings notifications;
    bool toldOfSleep = false;   ///< The user has heard that it sends no alerts while it sleeps.
    bool shortChecks = false;   ///< Its unread number is to be read every few minutes while it sleeps. Ask catalog::checks().
    bool operator==(const Service&) const = default;
};

/** What an app does when nobody uses it. In the settings these are two fields: an older program knows only keepAlive, and lets the app sleep. */
enum class WhenUnused { Sleep, Check, StayAwake };

enum class WindowMode { Full, Dock };
enum class DockCorner { TopLeft, TopRight, BottomLeft, BottomRight };

/** A screen as the system names it. All empty: the primary one. */
struct ScreenId
{
    QString name;               ///< The connector on Linux, the monitor's own name on Windows.
    QString monitor;            ///< "maker/model/serial". Empty when the monitor says nothing.
    bool isEmpty() const { return name.isEmpty() && monitor.isEmpty(); }
    bool operator==(const ScreenId&) const = default;
};

/** Which of a theme's two palettes is shown. System follows the desktop. */
enum class Appearance { System, Light, Dark };

struct Settings
{
    QString activeServiceId = QStringLiteral("gmail");
    bool notificationsEnabled = true;
    bool memorySaver = true;
    int sleepAfterMinutes = 10; ///< One of 5, 10, 15, 30, 60.
    bool sidebarCollapsed = false;
    WindowMode windowMode = WindowMode::Full;
    DockCorner dockCorner = DockCorner::BottomLeft;
    int dockHeight = 420;
    QSize bubbleSize { 980, 820 };
    bool closeToTray = false;
    bool launchAtLogin = false;
    bool startMinimized = false;
    bool askWhereToSave = false;
    QString theme = QStringLiteral("type"); ///< An id of the interface's table of themes. One it does not know means the default.
    Appearance appearance = Appearance::Dark;
    bool systemTitleBar = false; ///< The main window keeps the frame of the desktop instead of drawing its own.
    ScreenId dockScreen {};     ///< Where the user has put the dock. Kept while that screen is away.
    bool slowUnusedPages = true; ///< See Pace::Slow.
    bool toldOfOpenFolder = false; ///< That others may get at the data folder, see AppPaths::prepare().
    bool installUpdates = true;   ///< By themselves, where this copy can do that.
    QString lastVersion {};       ///< Of the program, when it ran last. Another one means that there is something to tell.
    QString readyUpdate {};       ///< The last version of which the user has heard that it is ready.
    QString triedUpdate {};       ///< See UpdateTroubles in Updater.h, for these two.
    QString alteredUpdate {};
    bool operator==(const Settings&) const = default;
};

struct WindowPlacement
{
    QRect bounds;
    bool maximized = false;
    bool operator==(const WindowPlacement&) const = default;
};

/**
 * Web permissions the user can be asked about. Anything else is denied without a prompt. ThisComputer and LocalNetwork: a page
 * from the internet wants to talk to a program that runs here, or to another device at home or at work. Only Edge asks about them.
 */
enum class Permission { Camera, Microphone, CameraAndMicrophone, ScreenCapture, Notifications, ClipboardRead, ThisComputer, LocalNetwork };

/** Remembered answers: service id -> origin -> permission name, see permissionKeys() -> allowed. */
using PermissionMemory = QHash<QString, QHash<QString, QHash<QString, bool>>>;

/** A program of its own that has a button in the rail, see core/Programs.h. */
struct ProgramEntry
{
    QString key;
    int place = 0;                      ///< How many of the apps come before it, hidden ones too.
    bool operator==(const ProgramEntry&) const = default;
};

/** Apps that stand together in the rail, see core/Folders.h. */
struct Folder
{
    QString id;                         ///< "folder:1".
    QString name;                       ///< May be empty.
    bool isOpen = false;                ///< Its apps are to be seen below it.
    QStringList apps;                   ///< In the order of the rail. Other programs too.
    bool operator==(const Folder&) const = default;
};

struct HubConfig
{
    QList<Service> services;
    QList<ProgramEntry> programs;       ///< By place. Two with the same one are next to each other, in this order.
    QList<Folder> folders;
    Settings settings;
    std::optional<WindowPlacement> mainWindow;
    PermissionMemory permissions;
    bool operator==(const HubConfig&) const = default;
};

} // namespace hub
