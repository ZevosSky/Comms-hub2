/**
 * @file Words.cpp
 * @brief State words and messages. Names are joined in, never passed through arg(): one that contains "%1" stays a name.
 */
#include "ui/Words.h"

#include "core/Badges.h"
#include "core/Catalog.h"
#include "core/Programs.h"
#include "ui/Format.h"

#include <QLocale>
#include <QStringList>

namespace hub::words
{

namespace
{

QString about(const QString& before, const QString& name, const QString& after)
{
    return before + format::singleLine(name, 80) + after;
}

/** "Gmail, Calendar and Tasks" */
QString listed(const QStringList& names)
{
    QStringList all;
    for (const QString& name : names) { all.append(format::singleLine(name, 80)); }
    const QString last = all.isEmpty() ? QString() : all.takeLast();
    return all.isEmpty() ? last : all.join(QStringLiteral(", ")) + QStringLiteral(" and ") + last;
}

/** What the system has said, for the middle of a sentence. */
QString inBrackets(const QString& detail)
{
    QString text = format::singleLine(detail);
    if (text.endsWith(u'.')) { text.chop(1); }
    return text.isEmpty() ? text : QStringLiteral(" (") + text + u')';
}

/** Of the sign-ins. */
QString whoOpens(DiskProtection::Key key)
{
    using Key = DiskProtection::Key;
    switch (key)
    {
    case Key::Account: return QStringLiteral("Windows keeps the key for your account.");
    case Key::Keyring: return QStringLiteral("The key is in the keyring of your desktop.");
    case Key::OpenKeyring:
        return QStringLiteral("The key is in your keyring, which has no password: a copy of your whole home folder can be opened. "
                              "A passphrase prevents that.");
    case Key::FileForNow:
        return QStringLiteral("The key moves to your keyring after you next log in to this computer. Until then it is in a file outside your home folder.");
    case Key::File:
        return QStringLiteral("The key is in a file in your home folder, so a copy of the whole home folder can be opened. A passphrase prevents that.");
    case Key::Passphrase: return QStringLiteral("Only your passphrase opens them.");
    }
    return {};
}

} // namespace

Condition condition(const ServiceRow& row)
{
    if (!row.service.enabled) { return Condition::Hidden; }
    switch (row.state.status)
    {
    case ServiceStatus::Disabled: return Condition::Hidden;
    case ServiceStatus::Unloaded:
    case ServiceStatus::Sleeping:
        // Waking a signed-out app leads to its sign-in page, so that is what one needs to know about it.
        if (row.state.signedOut) { return Condition::SignedOut; }
        if (row.isChecked) { return Condition::Checked; }   // From the start on, whether it has been opened or not.
        return row.state.status == ServiceStatus::Unloaded && !row.state.manuallySlept ? Condition::NotOpened : Condition::Asleep;
    case ServiceStatus::Loading: return Condition::Loading;
    case ServiceStatus::Error: return row.state.offline ? Condition::Offline : Condition::Failed;
    case ServiceStatus::Active:
    case ServiceStatus::Protected:
    case ServiceStatus::Idle: break;
    }
    return row.state.signedOut ? Condition::SignedOut : Condition::Connected;
}

bool isTrouble(Condition condition)
{
    return condition == Condition::Offline || condition == Condition::Failed || condition == Condition::SignedOut;
}

bool isResting(Condition condition)
{
    return condition == Condition::Hidden || condition == Condition::NotOpened || condition == Condition::Asleep || condition == Condition::Checked;
}

bool hasReminders(const Service& service)
{
    return service.id == QStringLiteral("calendar") || service.url.host() == QStringLiteral("calendar.google.com");
}

bool hasAlerts(const Service& service)
{
    return service.id != QStringLiteral("tasks") && service.url.host() != QStringLiteral("tasks.google.com");
}

QString trouble(const ServiceRow& row)
{
    switch (condition(row))
    {
    case Condition::Offline: return QStringLiteral("offline, trying again");
    case Condition::Failed: return QStringLiteral("didn't load");
    case Condition::SignedOut: return QStringLiteral("signed out");
    default: return {};
    }
}

QString reason(const ServiceRow& row, bool isOpen)
{
    const QString wrong = trouble(row);
    if (!wrong.isEmpty()) { return wrong; }
    const Condition now = condition(row);
    if (now == Condition::Loading) { return QStringLiteral("loading…"); }
    if (now != Condition::Connected) { return {}; }
    if (isOpen) { return QStringLiteral("open now"); }
    // What forbids "Sleep" comes before the switch: one looks here for the reason.
    const QString lost = wouldLose(row);
    if (!lost.isEmpty()) { return lost; }
    if (row.service.keepAlive) { return QStringLiteral("stays awake"); }
    if (row.state.protection == Protection::Media) { return QStringLiteral("playing sound"); }
    return row.state.protection == Protection::Popup ? QStringLiteral("has a window open") : QString();
}

QString didNotLoad(const ServiceState& state, const QString& name)
{
    if (state.offline) { return QStringLiteral("You seem to be offline. Comms Hub keeps trying."); }
    if (state.reason == LoadFailure::Certificate)
    {
        return QStringLiteral("The connection is not private. Check the computer's clock, or sign in to this network first.");
    }
    if (state.reason == LoadFailure::Redirects)
    {
        return QStringLiteral("The site keeps sending the page in circles. Signing in again often helps.");
    }
    if (state.reason == LoadFailure::Refused)
    {
        return QStringLiteral("The site has refused this page. It may still open in your own browser.");
    }
    if (state.reason == LoadFailure::NoRoom)
    {
        return about(QStringLiteral("There is no room on the disk to open "), name, QStringLiteral(". It needs %1.").arg(state.error));
    }
    if (state.reason == LoadFailure::Damaged)
    {
        return about(QStringLiteral("What "), name, QStringLiteral(" has stored is damaged and cannot be opened. Sign in again to go on. "
                                                                   "The damaged file is kept beside it."));
    }
    if (state.reason == LoadFailure::NoKey)
    {
        return about(QStringLiteral("What "), name, QStringLiteral(" has stored is encrypted with a key that is not on this computer. "
                                                                   "Install the newest Comms Hub, then try again. Nothing was changed."));
    }
    // An engine that has no words for it gives its own name of the error, such as "net::ERR_INVALID_RESPONSE".
    return state.error.contains(QStringLiteral("ERR_")) ? QStringLiteral("Comms Hub keeps trying.") : state.error;
}

QString wouldLose(const ServiceRow& row)
{
    switch (row.state.protection)
    {
    case Protection::Capture: return QStringLiteral("in a call or sharing");
    case Protection::Draft: return QStringLiteral("unsent message");
    case Protection::UnloadVeto: return QStringLiteral("unsaved changes");
    default: return {};
    }
}

QString refusal(Protection why)
{
    switch (why)
    {
    case Protection::Capture: return QStringLiteral("it is in a call or sharing");
    case Protection::Draft: return QStringLiteral("it holds an unsent message");
    case Protection::UnloadVeto: return QStringLiteral("it says it has something unsaved");
    case Protection::Popup: return QStringLiteral("it has a window open");
    case Protection::Active: return QStringLiteral("it is the open app");
    case Protection::None:
    case Protection::KeepAlive:
    case Protection::Media: break;
    }
    return {};
}

QString holds(const QString& name, Protection why)
{
    constexpr qsizetype It = 2;                             // Every refusal() begins with that word.
    return about({}, name, refusal(why).mid(It) + u'.');
}

QString waits(const QString& name)
{
    return about({}, name, QStringLiteral(" is waiting for an answer."));
}

QString downloading(qsizetype count)
{
    return count == 1 ? QStringLiteral("A download is running.") : QString::number(count) + QStringLiteral(" downloads are running.");
}

QString describeBadge(const ServiceRow& row)
{
    if (row.badge <= 0) { return {}; }
    const QString count = badges::format(row.badge);
    if (!row.badgeIsAlerts) { return count + QStringLiteral(" unread"); }
    return count + (row.badge == 1 ? QStringLiteral(" new alert") : QStringLiteral(" new alerts"));
}

QString describe(const ServiceRow& row)
{
    QStringList parts;
    const QString badge = describeBadge(row);
    if (!badge.isEmpty()) { parts.append(badge); }
    const QString silent = hasReminders(row.service) ? QStringLiteral(", no alerts or reminders") : QStringLiteral(", no alerts");
    switch (condition(row))
    {
    case Condition::NotOpened: parts.append(QStringLiteral("not opened yet") + silent); break;
    case Condition::Asleep: parts.append(QStringLiteral("asleep") + silent); break;
    case Condition::Checked: parts.append(checks(row)); break;
    case Condition::Loading: parts.append(QStringLiteral("loading…")); break;
    case Condition::Offline:
    case Condition::Failed:
    case Condition::SignedOut: parts.append(trouble(row)); break;
    case Condition::Hidden:
    case Condition::Connected: break;
    }
    const QString name = format::singleLine(row.service.name);
    return parts.isEmpty() ? name : name + QStringLiteral(": ") + parts.join(QStringLiteral(", "));
}

QString downloadProblem(DownloadProblem problem)
{
    switch (problem)
    {
    case DownloadProblem::ConnectionLost: return QStringLiteral("The connection was lost.");
    case DownloadProblem::DiskFull: return QStringLiteral("The disk is full.");
    case DownloadProblem::NotWritable: return QStringLiteral("The folder cannot be written to.");
    case DownloadProblem::Unknown: break;
    }
    return {};
}

QString silent(const Service& service, bool signedOut)
{
    return about({}, service.name, (signedOut ? QStringLiteral(" is signed out. ") : QStringLiteral(" didn't load. "))
        + (hasReminders(service) ? QStringLiteral("Reminders") : QStringLiteral("Messages")) + QStringLiteral(" do not arrive."));
}

QString unread(int count) { return QString::number(count) + QStringLiteral(" unread"); }

QString notChecked(const QString& name)
{
    return about({}, name, QStringLiteral(" can't be checked right now. Comms Hub keeps trying."));
}

QString checks(const ServiceRow& row)
{
    if (row.state.signedOut) { return QStringLiteral("no alerts until you sign in"); }
    if (!pause(row.checkPause).isEmpty()) { return QStringLiteral("checks paused"); }
    return row.cantBeChecked ? QStringLiteral("can't be checked right now") : QStringLiteral("checked every 5 min");
}

QString pause(LookPause why)
{
    switch (why)
    {
    case LookPause::NoNetwork: return QStringLiteral("no network");
    case LookPause::Metered: return QStringLiteral("metered network");
    case LookPause::BatterySaver: return QStringLiteral("battery saver");
    case LookPause::LittleMemory: return QStringLiteral("little memory");
    case LookPause::None:
    case LookPause::Unsaid: break;
    }
    return {};
}

QString whyNotChecked(const ServiceRow& row)
{
    if (row.state.signedOut) { return QStringLiteral("Signed out: no alerts until you sign in."); }
    if (const QString why = pause(row.checkPause); !why.isEmpty()) { return QStringLiteral("Checks paused: ") + why + u'.'; }
    return row.cantBeChecked ? QStringLiteral("Can't be checked right now. Still trying.") : QString();
}

QString whenUnused(const ServiceRow& row, const Settings& settings)
{
    if (row.state.signedOut) { return whyNotChecked(row); }
    const NotificationSettings& wanted = row.service.notifications;
    const bool hasAlerts = wanted.desktopEnabled && settings.notificationsEnabled;
    switch (catalog::whenUnused(row.service))
    {
    case WhenUnused::StayAwake:
        return hasAlerts ? QStringLiteral("Alerts at once. More memory.")
            : wanted.badgeEnabled ? QStringLiteral("Unread count at once, no alerts. More memory.") : QStringLiteral("Alerts and unread count are off. More memory.");
    case WhenUnused::Sleep:
        if (!settings.memorySaver) { return QStringLiteral("Stays awake: \"Put idle apps to sleep\" is off."); }
        return hasAlerts ? QStringLiteral("No alerts until you open it.") : QStringLiteral("Asleep until you open it.");
    case WhenUnused::Check: break;
    }
    if (!row.isChecked) { return QStringLiteral("Not checked: alerts and unread count are off."); }
    if (const QString why = whyNotChecked(row); !why.isEmpty()) { return why; }
    return hasAlerts ? QStringLiteral("On trial: alerts about 5 min late, little memory.") : QStringLiteral("On trial: count about 5 min late, little memory.");
}

QString closing(const Settings& settings)
{
    if (settings.closeToTray)
    {
        return settings.launchAtLogin ? QStringLiteral("Closed or started at login, it waits in the tray.")
                                      : QStringLiteral("Closed, it waits in the tray.");
    }
    return settings.launchAtLogin ? QStringLiteral("Closed, it quits. Started at login, it waits in the tray.")
                                  : QStringLiteral("Closing the window quits Comms Hub.");
}

QString update(const UpdateInfo& info)
{
    switch (info.status)
    {
    case UpdateInfo::Status::Checking: return QStringLiteral("checking…");
    case UpdateInfo::Status::UpToDate: return QStringLiteral("up to date");
    case UpdateInfo::Status::Available: return format::singleLine(info.latestVersion, 40) + QStringLiteral(" is available");
    case UpdateInfo::Status::Failed: return QStringLiteral("the check failed");
    case UpdateInfo::Status::Fetching: return QStringLiteral("getting ") + format::singleLine(info.latestVersion, 40) + QStringLiteral("…");
    case UpdateInfo::Status::Ready: return format::singleLine(info.latestVersion, 40) + QStringLiteral(" is ready");
    case UpdateInfo::Status::Installing: return QStringLiteral("installing ") + format::singleLine(info.latestVersion, 40) + QStringLiteral("…");
    case UpdateInfo::Status::InstallFailed: return format::singleLine(info.latestVersion, 40) + QStringLiteral(" was not installed");
    case UpdateInfo::Status::Altered: return format::singleLine(info.latestVersion, 40) + QStringLiteral(" has been altered. Do not install it.");
    case UpdateInfo::Status::NotChecked: break;
    }
    return QStringLiteral("not checked yet");
}

QString protection(const DiskProtection& now)
{
    using State = DiskProtection::State;
    if (now.doing == DiskProtection::Doing::SavesKey) { return QStringLiteral("Saving the key…"); }
    if (now.doing == DiskProtection::Doing::ChangesPassphrase) { return QStringLiteral("Changing the passphrase…"); }
    QStringList all;
    switch (now.state)
    {
    case State::Unknown: return {};
    case State::Off: all = { QStringLiteral("Other programs that you run can read them.") }; break;
    case State::Encrypted: all = { QStringLiteral("Stored encrypted."), whoOpens(now.key) }; break;
    case State::WhileAsleep:
        all = { QStringLiteral("Encrypted ten minutes after an app falls asleep, and after you quit. Until then programs you run can read its data."),
                whoOpens(now.key) };
        break;
    case State::NotHere:
#ifdef Q_OS_WIN
        all = { QStringLiteral("Edge encrypts the cookies, but not what else the pages store.") };
#else
        all = { QStringLiteral("Comms Hub can't encrypt them on this system.") };
#endif
        break;
    case State::NoMount: all = { obstacle(now.obstacle, now.detail), whatHelps(now.obstacle) }; break;
    case State::NextTime: all = { QStringLiteral("Comms Hub encrypts them from its next start on.") }; break;
    case State::NoKeyPlace: all = { QStringLiteral("Their key could not be saved. Perhaps the disk is full. The next start tries again.") }; break;
    }
    if (!now.left.isEmpty())
    {
        const QString needed = QLocale().formattedDataSize(now.neededBytes, 1, QLocale::DataSizeTraditionalFormat);
        all.append(now.neededBytes > 0 ? QStringLiteral("To encrypt the rest, %1 have to be free on the disk.").arg(needed)
                                       : QStringLiteral("The rest could not be encrypted."));
        // In ten seconds if only somebody has its files open, else in ten minutes, see ProfileKeeper.
        all.append(now.state == State::WhileAsleep ? QStringLiteral("Comms Hub tries again later, and when you quit.") : QStringLiteral("The next start tries again."));
    }
    if (!now.elsewhere.isEmpty()) { all.append(QStringLiteral("Edge keeps the data of some apps in another folder than expected. There it is never encrypted.")); }
    if (!now.unreadable.isEmpty()) { all.append(QStringLiteral("Some can't be opened: the pages of those apps say why.")); }
    if (now.hasTraces)
    {
        all.append(QStringLiteral("Old copies may still be found in free parts of the disk. "
                                  "If you want them to be useless, sign out of your apps and in again."));
    }
    all.append(now.hindrance);
    if (now.isLeaving) { all.append(QStringLiteral("The next start decrypts them.")); }
    if (now.isOnTrial && now.state != State::NotHere)
    {
        all.append(QStringLiteral("You can change this once the new version has run for half a minute."));
    }
    all.removeAll(QString());
    return all.join(u' ');
}

QStringList beforeEncrypting()
{
#ifdef Q_OS_WIN
    return { QStringLiteral("Programs that search the disk for sign-ins then find only those of the apps that are awake."),
             QStringLiteral("You stay signed in, and you can turn it off again."),
             QStringLiteral("If somebody else resets your Windows password, you sign in to every app again."),
             QStringLiteral("New: have your passwords and second factors at hand.") };
#else
    return { QStringLiteral("Programs that search the disk for sign-ins then find none that they can use."),
             QStringLiteral("You stay signed in, and you can turn it off again."),
             QStringLiteral("If you reset your keyring, you sign in to every app again."),
             QStringLiteral("New: have your passwords and second factors at hand."),
             QStringLiteral("Comms Hub starts again for this.") };
#endif
}

QStringList beforeDecrypting(bool byPassphrase, const QStringList& damaged)
{
#ifdef Q_OS_WIN
    // What Edge keeps only in its memory ends with the restart.
    QStringList all { QStringLiteral("You stay signed in, but sites that forget you when the browser closes ask again."),
                      QStringLiteral("Other programs that you run can read your sign-ins again.") };
#else
    QStringList all { QStringLiteral("You stay signed in. Other programs that you run can read your sign-ins again.") };
#endif
    if (damaged.size() == 1) { all.append(QStringLiteral("The damaged file of ") + listed(damaged) + QStringLiteral(" is deleted.")); }
    if (damaged.size() > 1) { all.append(QStringLiteral("The damaged files of ") + listed(damaged) + QStringLiteral(" are deleted.")); }
    all.append(byPassphrase ? QStringLiteral("Comms Hub starts again for this, and asks for your passphrase a last time.")
                            : QStringLiteral("Comms Hub starts again for this."));
    return all;
}

QString roomToDecrypt(qint64 bytes)
{
    return QStringLiteral("To decrypt your sign-ins, %1 have to be free on the disk.").arg(QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat));
}

QString notEncrypted() { return QStringLiteral("Nothing was encrypted: the key could not be saved. Perhaps the disk is full."); }
QString decrypted() { return QStringLiteral("Your sign-ins are no longer encrypted."); }
QString noRoomBriefly() { return QStringLiteral("Not enough room on the disk."); }
QString notEncryptedBriefly() { return QStringLiteral("Nothing was encrypted."); }
QString leftAtQuitBriefly() { return QStringLiteral("Not everything was encrypted: see the settings."); }
QString notDecryptedBriefly() { return QStringLiteral("Still encrypted: see the settings."); }

QString leftAtQuit(const QStringList& names)
{
    return QStringLiteral("When you quit the last time, ") + listed(names)
        + QStringLiteral(" stayed unencrypted. Perhaps another program had the files open, there was not enough room on the disk, or the PC went off "
                         "too soon. Comms Hub tries again while the app sleeps, and when you quit.");
}

QString removedApp() { return QStringLiteral("a removed app"); }

QString notDecrypted(const QString& why)
{
    return QStringLiteral("Not turned off: ") + format::singleLine(why) + QStringLiteral(". Everything stays encrypted and works on. Try again.");
}

QString inUse(const QStringList& names)
{
    return QStringLiteral("Not turned off: another program still has a file of ") + listed(names)
        + QStringLiteral(" open. Everything stays encrypted and works on. Try again in a moment.");
}

QString notReadable(const QStringList& names, bool isOwn)
{
    const bool isOne = names.size() == 1;
    return QStringLiteral("Not turned off: the data of ") + listed(names) + QStringLiteral(" can't be decrypted. Everything stays encrypted and works on. "
                                                                                           "Try again. If that fails too, ")
        + (isOwn && isOne ? QStringLiteral("remove that app with its data")
           : isOne        ? QStringLiteral("sign out of it and clear its data")
                          : QStringLiteral("sign out of them and clear their data"))
        + QStringLiteral(", then turn it off.");
}

QString obstacleBriefly(DiskProtection::Obstacle what)
{
    return what == DiskProtection::Obstacle::NoPackage ? QStringLiteral("Install fuse3 first.") : notEncryptedBriefly();
}

QString notOpened(DiskProtection::Obstacle what, const QString& detail)
{
    using Obstacle = DiskProtection::Obstacle;
    const auto refused = [](const QString& why)
    {
        return QStringLiteral("This system does not let Comms Hub open it") + inBrackets(why) + QStringLiteral(". Nothing is lost: it opens again once the system does.");
    };
    switch (what)
    {
    case Obstacle::NoPackage: return QStringLiteral("The package fuse3 is missing. Install it, then try again. Nothing is lost.");
    case Obstacle::NoHelper: return QStringLiteral("A part of Comms Hub is missing. Install Comms Hub again. Nothing is lost.");
    case Obstacle::NoDevice: return refused(QStringLiteral("it can't use /dev/fuse"));
    case Obstacle::OldKernel: return refused(QStringLiteral("its kernel is too old"));
    case Obstacle::Refused: return refused(detail);
    case Obstacle::StillUsed: return QStringLiteral("Another Comms Hub is still at work on it. Try again in a moment. Nothing is lost.");
    case Obstacle::None:
    case Obstacle::Other: break;
    }
    return QStringLiteral("The program comms-hub-vault can't show it") + inBrackets(detail) + QStringLiteral(". Try again. Nothing is lost.");
}

QString obstacle(DiskProtection::Obstacle what, const QString& detail)
{
    using Obstacle = DiskProtection::Obstacle;
    const auto refused = [](const QString& why)
    {
        return QStringLiteral("This system does not allow it") + why + QStringLiteral(". Your apps work as before, without encryption.");
    };
    const QString end = detail.endsWith(u'.') ? QString() : QStringLiteral(".");
    const QString said = detail.isEmpty() ? end : QStringLiteral(": ") + format::singleLine(detail) + end;
    switch (what)
    {
    case Obstacle::None: return {};
    case Obstacle::NoPackage: return QStringLiteral("The package fuse3 is missing.");
    case Obstacle::NoDevice: return refused(QStringLiteral(", as in most containers (it can't use /dev/fuse)"));
    case Obstacle::Refused: return refused(QStringLiteral(", as in most containers") + inBrackets(detail));
    case Obstacle::NoHelper: return QStringLiteral("A part of Comms Hub is missing.");
    case Obstacle::StillUsed: return QStringLiteral("Another Comms Hub has not let go of the encrypted folder yet.");
    case Obstacle::OldKernel: return refused(QStringLiteral(": its kernel is too old"));
    case Obstacle::Other: return QStringLiteral("The program comms-hub-vault could not show the encrypted folder") + said;
    }
    return {};
}

QString updateNews(const UpdateInfo& info)
{
    const QString name = QStringLiteral("Comms Hub ") + format::singleLine(info.latestVersion, 40);
    switch (info.status)
    {
    case UpdateInfo::Status::Checking:
    case UpdateInfo::Status::NotChecked: return {};
    case UpdateInfo::Status::UpToDate: return QStringLiteral("Comms Hub is up to date.");
    case UpdateInfo::Status::Available: return name + QStringLiteral(" is available.");
    case UpdateInfo::Status::Failed: return info.message;
    case UpdateInfo::Status::Fetching:
    case UpdateInfo::Status::Installing: return name + QStringLiteral(" is on its way.");
    case UpdateInfo::Status::Ready: return name + QStringLiteral(" is ready.");
    case UpdateInfo::Status::InstallFailed: return name + QStringLiteral(" could not be installed. ") + info.message;
    case UpdateInfo::Status::Altered: return name + QStringLiteral(" has been altered. Do not install it.");
    }
    return {};
}

QString whatHelps(DiskProtection::Obstacle what, bool isOff)
{
    using Obstacle = DiskProtection::Obstacle;
    switch (what)
    {
    case Obstacle::NoPackage: return isOff ? QStringLiteral("Install it, then try again.") : QStringLiteral("Install it and start Comms Hub again.");
    case Obstacle::NoHelper: return QStringLiteral("Install Comms Hub again.");
    case Obstacle::StillUsed:
    case Obstacle::Other: return isOff ? QStringLiteral("Try again.") : QStringLiteral("The next start tries again.");
    case Obstacle::None:
    case Obstacle::NoDevice:
    case Obstacle::Refused:
    case Obstacle::OldKernel: break;
    }
    return {};
}

QString encrypting(const QString& name) { return about(QStringLiteral("Encrypting what "), name, QStringLiteral(" has stored. This happens once.")); }

QString keyChanged(PassphraseStep step)
{
    switch (step)
    {
    case PassphraseStep::Set: return QStringLiteral("Your passphrase is set. Comms Hub asks for it at every start.");
    case PassphraseStep::Change: return QStringLiteral("Your passphrase is changed.");
    case PassphraseStep::Remove: return QStringLiteral("Your apps open without a passphrase again.");
    case PassphraseStep::Unlock: break;
    }
    return {};
}

QString keyNotChanged(PassphraseStep step, bool wrong)
{
    if (wrong) { return step == PassphraseStep::Change ? QStringLiteral("That is not the old passphrase.") : QStringLiteral("That is not the passphrase."); }
    return QStringLiteral("That did not work. Everything is as it was.");
}

QString folderHadStopped()
{
    return QStringLiteral("Comms Hub had to start again. Unsent text may be gone.");
}

QString folderHadStoppedBriefly() { return QStringLiteral("Restarted. Unsent text may be gone."); }

QString hadFrozen()
{
    return QStringLiteral("Comms Hub had stopped answering and has started again. Unsent text may be gone.");
}

QString hadFrozenBriefly() { return QStringLiteral("Restarted after a freeze. Unsent text may be gone."); }

QString restartLabel(const UpdateInfo& info)
{
    // A package asks for the system's password first, so the button must not sound as if a restart were all.
    return info.isByItself || info.isInstalled ? QStringLiteral("Restart now") : QStringLiteral("Install now");
}

QString wentBack(const QString& failed, const QString& current)
{
    return QStringLiteral("Comms Hub %1 did not start. %2 is back.").arg(failed, current);
}

QString moreFiles(const QString& name, const QString& site)
{
    return about({}, name, QStringLiteral(" wants to save more files") + (site.isEmpty() ? QStringLiteral(".") : QStringLiteral(" from %1.").arg(site)));
}

QString downloaded(const QString& file, const QString& site)
{
    return QStringLiteral("Downloaded ") + file + (site.isEmpty() ? QString() : QStringLiteral(" from ") + site) + u'.';
}

QString savedFile(const QString& file, const QString& site)
{
    const QString hint = QStringLiteral("Click to show it in its folder.");
    return file + u'\n' + (site.isEmpty() ? hint : QStringLiteral("From %1. ").arg(site) + hint);
}

QString engineLacksFixes()
{
    return QStringLiteral("misses security fixes");
}

QString engineAdvice()
{
    return QStringLiteral("A newer Comms Hub brings a newer engine. If yours uses the web engine of your system, update the system.");
}

QString fellAsleep(const Service& service, bool withButton)
{
    if (!hasReminders(service)) { return about({}, service.name, QStringLiteral(" is asleep. No alerts until you open it.")); }
    return about({}, service.name, withButton
        ? QStringLiteral(" is asleep. No alerts or reminders until you open it.")
        : QStringLiteral(" is asleep, and its reminders wait too. Switch on \"Stay awake for alerts\" to get them."));
}

QString isNowChecked(const ServiceRow& row)
{
    const QString why = whyNotChecked(row);
    return about({}, row.service.name, why.isEmpty() ? QStringLiteral(" is asleep and checked every 5 min.") : QStringLiteral(" is asleep. ") + why);
}

QString cannotSleep(const QString& name, const QString& why)
{
    return about({}, name, QStringLiteral(" can't sleep right now") + (why.isEmpty() ? QString() : QStringLiteral(": ") + why) + u'.');
}

QString hid(const QString& name) { return about(QStringLiteral("Hid "), name, QStringLiteral(". Show it again under Apps.")); }
QString isBack(const QString& name) { return about({}, name, QStringLiteral(" is back.")); }
QString dataLeft(const QString& name) { return about(QStringLiteral("Some data of "), name, QStringLiteral(" could not be deleted. Comms Hub tries again at its next start.")); }
QString notCleared(const QString& name) { return about(QStringLiteral("Some data of "), name, QStringLiteral(" could not be deleted. Try again.")); }
QString sentTest(const QString& name) { return about(QStringLiteral("Sent a test alert for "), name, QStringLiteral(".")); }

QString noTest(const QString& name, bool offForAll)
{
    return offForAll ? QStringLiteral("No test alert: pop-up alerts are off for all apps.")
                     : about(QStringLiteral("No test alert: pop-up alerts are off for "), name, QStringLiteral("."));
}

QString describe(const programs::Program& program) { return program.name + QStringLiteral(": opens its own window"); }

QString describe(const Folder& folder, const QString& name, int unread, const QStringList& marks)
{
    QStringList parts { name, QStringLiteral("folder"), folder.isOpen ? QStringLiteral("open") : QStringLiteral("closed"),
                        QStringLiteral("%1 apps").arg(folder.apps.size()) };
    if (unread > 0) { parts.append(badges::format(unread) + QStringLiteral(" unread")); }
    return (parts + marks).join(QStringLiteral(", "));
}

QString notInstalled(const QString& name) { return about({}, name, QStringLiteral(" is not installed on this computer.")); }
QString addedNotInstalled(const QString& name) { return about(QStringLiteral("Added "), name, QStringLiteral(", but it is not installed on this computer.")); }
QString notStarted(const QString& name) { return about({}, name, QStringLiteral(" could not be started.")); }

QString fullName(const catalog::App& app)
{
    return app.key == QLatin1StringView("outlook-work") ? app.name + QStringLiteral(" or school") : app.name;
}

QString advice(const QUrl& address)
{
    const catalog::App* app = catalog::forAddress(address);
    if (!app) { return {}; }
    const auto is = [app](const char* key) { return app->key == QLatin1StringView(key); };
    if (is("outlook")) { return QStringLiteral("Answer Yes to “Stay signed in?”. Outlook gives no unread count here, and its alerts may not arrive."); }
    if (is("outlook-work")) { return QStringLiteral("Answer Yes to “Stay signed in?”. It gives no unread count here, and its alerts may not arrive."); }
    if (is("yahoo") || is("aol")) { return QStringLiteral("For alerts, turn them on in its own settings, under Notifications."); }
    if (is("icloud")) { return QStringLiteral("Tick “Keep me signed in”, or it soon asks again. It gives no unread count here, and its alerts may not arrive."); }
    if (is("proton")) { return QStringLiteral("Tick “Keep me signed in”, or it asks again after a sleep."); }
    if (is("fastmail")) { return QStringLiteral("Tick “Keep me logged in”, or it asks again after a sleep."); }
    if (is("messenger")) { return QStringLiteral("It gives no unread count here, and its alerts may not arrive."); }
    if (is("google-messages"))
    {
        return QStringLiteral("Sign in with the Google account that Google Messages uses on your Android phone, and confirm it there. The phone has to stay online.");
    }
    if (!is("gmx") && !is("webde")) { return {}; }
    const QString silent = QStringLiteral("It gives no unread count and no alerts here.");
    const QString host = address.host();
    const bool maybeOther = host == QStringLiteral("gmx.net") || host.endsWith(QStringLiteral(".gmx.net")); // Where the mailboxes of most countries are.
    return maybeOther ? silent + QStringLiteral(" For a gmx.com mailbox, change the address to www.gmx.com.") : silent;
}

QString alreadyThere(const QString& name, bool hidden)
{
    const QString there = hidden ? QStringLiteral(", hidden. This one gets") : QStringLiteral(". This one gets");
    return about(about(QStringLiteral("You already have "), name, there + QStringLiteral(" a sign-in of its own. A name like “")),
                 name, QStringLiteral(" work” tells them apart."));
}

QString notReadyMade() { return QStringLiteral("Nothing ready-made by that name."); }
QString noMailbox(const QString& domain) { return about(QStringLiteral("Not known here: "), domain, QStringLiteral(". Type the address of its web mail.")); }

} // namespace hub::words
