/**
 * @file HubUi.h
 * @brief The line between widgets and application logic. Widgets draw a HubSnapshot and call HubActions; nothing else.
 */
#pragma once

#include "core/Looks.h"
#include "core/ServiceManager.h"
#include "core/Types.h"

#include <QString>
#include <QVector>

#include <functional>

namespace hub
{

struct ServiceRow
{
    Service service;
    ServiceState state;
    int badge = 0;
    bool badgeIsAlerts = false;   ///< Counted from notifications, not from the page title. Said in other words.
    qint64 memoryBytes = -1;      ///< -1: unknown or not loaded.
    bool hasRememberedPermissions = false;
    QUrl pageOrigin;              ///< Where the page really is. Empty when not loaded.
    bool pageIsForeign = false;   ///< On neither the app's own site nor a sign-in page: what it shows is not the app.
    bool isChecked = false;       ///< Every few minutes while it sleeps, as far as its switches go. Only then the next two mean something.
    LookPause checkPause = LookPause::None;
    bool cantBeChecked = false;   ///< The last checks have read nothing.
};

struct UpdateInfo
{
    enum class Status
    {
        NotChecked,
        Checking,
        UpToDate,
        Available,
        Failed,                    ///< The check.
        Fetching,
        Ready,                     ///< Installs when the program starts again.
        Installing,
        InstallFailed,
        Altered                    ///< The files of this release are not what was built for it.
    };
    Status status = Status::NotChecked;
    QString latestVersion;
    QString message;               ///< What went wrong, in one sentence.
    bool canInstall = false;       ///< This copy could install it. Otherwise there is only the release page.
    bool isByItself = false;       ///< This copy can install new versions without a click, see Settings::installUpdates.
    bool isInstalled = false;      ///< With a password, as a package. The one that is ready only needs the restart.
};

/** What becomes on the disk of the sign-ins and of everything else that the pages store. */
struct DiskProtection
{
    enum class State
    {
        Unknown,                   ///< Nobody has looked. The settings say nothing about it.
        Encrypted,
        WhileAsleep,               ///< Windows: those of the apps that are awake are not.
        // Not encrypted:
        Off,                       ///< Nobody has asked for it.
        NotHere,                   ///< There is no way on this system.
        NoMount,                   ///< Linux: see `obstacle`.
        NoKeyPlace,                ///< The key could not be kept anywhere.
        NextTime,                  ///< The first start of a new version leaves them alone.
    };
    /** Who can open it. */
    enum class Key
    {
        Account,                   ///< Windows knows it by the user's account.
        Keyring,
        OpenKeyring,               ///< One without a password.
        FileForNow,                ///< In a keyring as well, and outside the home folder until the keyring has shown that it keeps it.
        File,                      ///< In the home folder.
        Passphrase,
    };
    enum class Obstacle { None, NoPackage, NoDevice, Refused, NoHelper, StillUsed, OldKernel, Other };
    enum class Doing { Nothing, LooksForRoom, SavesKey, ChangesPassphrase };

    State state = State::Unknown;
    Key key = Key::File;
    bool isChanging = false;       ///< The key, or whether there is any encryption, right now.
    Doing doing = Doing::Nothing;  ///< What that is at this moment.
    bool isLeaving = false;        ///< The user wants none any more, and the next start brings everything back.
    QString hindrance {};          ///< What came in the way when it was last turned on or off, in whole sentences.
    bool isOnTrial = false;        ///< A new version may still have to give way to the one before, which would not find what this one has changed.
    Obstacle obstacle = Obstacle::None;
    QString detail {};             ///< Of the obstacle, in the words of the system. Mostly empty.
    QStringList waiting {};        ///< Names of apps whose data from before is still being encrypted.
    QStringList left {};           ///< And of those where that did not work.
    qint64 neededBytes = 0;        ///< Not 0: that was for want of so much room.
    QStringList atQuit {};         ///< Windows: those that take long to open. They are encrypted only when the program ends.
    QStringList elsewhere {};      ///< Windows: those that Edge keeps where Comms Hub does not encrypt them.
    QStringList unreadable {};     ///< Windows: those whose data can't be opened. Their pages say why.
    bool hasTraces = false;        ///< Until lately something was there that was not encrypted.
    bool operator==(const DiskProtection&) const = default;

    bool isOn() const { return state == State::Encrypted || state == State::WhileAsleep; }
    bool isWanted() const { return state != State::Unknown && state != State::Off && state != State::NotHere; }
};

enum class PassphraseStep { Set, Change, Remove, Unlock };

struct HubSnapshot
{
    QVector<ServiceRow> services;  ///< Every service in rail order, hidden built-ins included.
    QList<ProgramEntry> programs;  ///< Between them. Where an app has its id they have programs::idOf().
    QList<Folder> folders;         ///< Of what is shown.
    QString activeId;
    Settings settings;
    qint64 totalMemoryBytes = -1;
    qint64 shellMemoryBytes = -1;  ///< Everything that is not a page: the app itself plus shared engine processes.
    UpdateInfo update;
    bool dockSupported = false;
    QString dockUnavailableReason;
    QString dockNote;              ///< What the user should know about the dock on this desktop. Mostly empty.
    bool autostartSupported = true;
    bool canSlowPages = false;     ///< See Engine::canSlowPages().
    DiskProtection protection;
    QString version;
    QString engine;
    bool engineLacksFixes = false; ///< See Engine::lacksFixes().

    const ServiceRow* find(const QString& id) const
    {
        for (const ServiceRow& row : services) { if (row.service.id == id) { return &row; } }
        return nullptr;
    }
};

struct ServiceDraft
{
    QString id;           ///< Empty for a new app.
    QString name;
    QString address;      ///< As typed; the app layer validates it.
    QString icon;         ///< "builtin:<key>", an existing icon name, or empty to keep it.
    QString iconFile;     ///< A picture the user just picked, still outside the icons folder.
    bool enabled = true;
};

class HubActions
{
public:
    virtual ~HubActions() = default;

    virtual void selectService(const QString& id) = 0;
    virtual void reorderServices(const QStringList& ids) = 0;   ///< All of the rail, programs too.
    virtual void setFolders(const QList<Folder>& folders, const QStringList& ids) = 0; ///< With such an order at the same time. Empty: as it is.
    /** Returns an error to show in the dialog, or an empty string when saved. */
    virtual QString saveService(const ServiceDraft& draft) = 0;
    virtual void removeService(const QString& id, bool deleteData) = 0; ///< Built-ins are hidden instead.
    virtual void setServiceEnabled(const QString& id, bool enabled) = 0;
    virtual void setWhenUnused(const QString& id, WhenUnused way) = 0;
    virtual void setServiceNotifications(const QString& id, const NotificationSettings& settings) = 0;
    virtual void setZoom(const QString& id, double factor) = 0;
    virtual void sleepService(const QString& id) = 0;
    virtual void clearData(const QString& id) = 0;            ///< Of a built-in app. Asks first; the app stays and is signed out.
    virtual void resetPermissions(const QString& id) = 0;
    virtual void openInBrowser(const QString& id) = 0;
    virtual void sendTestAlert(const QString& id) = 0;

    // Of core/Programs.h, by their ids. Another program does the rest.
    virtual void addProgram(const QString& id) = 0;             ///< Into the rail, at the end. One that is there already is opened.
    virtual void openProgram(const QString& id) = 0;
    virtual void removeProgram(const QString& id) = 0;          ///< Its button. The program itself stays as it is.

    virtual void reload(bool bypassCache) = 0;                 ///< The selected app.
    virtual void reloadService(const QString& id) = 0;         ///< Any app that is loaded.
    virtual void startAfresh(const QString& id) = 0;           ///< One whose data is damaged: opens it signed out. The data is kept.
    virtual void goBack() = 0;
    virtual void goForward() = 0;
    virtual void goHome() = 0;
    virtual void find(const QString& text, bool forward) = 0;
    virtual void openDevTools() = 0;

    virtual void changeSettings(const Settings& settings) = 0;
    virtual void encryptSignIns(bool on) = 0;                  ///< Asks first.
    virtual void askForPassphrase(PassphraseStep step) = 0;   ///< In a box, which can be cancelled.
    virtual void enterDockMode() = 0;
    virtual void enterFullMode() = 0;
    virtual void checkForUpdates() = 0;
    virtual void openUpdatePage() = 0;
    virtual void installUpdate() = 0;
    virtual void restartForUpdate() = 0;                       ///< Asks first if something would be lost.
    virtual void quit() = 0;
};

enum class Tone { Info, Error };

/** A button in a status message. An empty label: none. */
struct StatusAction
{
    QString label;
    std::function<void()> run;
};

} // namespace hub
