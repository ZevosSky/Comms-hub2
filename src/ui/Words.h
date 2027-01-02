/**
 * @file Words.h
 * @brief What an app's state is called, and the sentences the program says about it. The same in every theme.
 *
 * Pure functions. The program owns the words, a theme only decides how they look. The panel's own labels are in
 * PanelModel.cpp, where each is used once.
 */
#pragma once

#include "ui/HubUi.h"

namespace hub::catalog { struct App; }
namespace hub::programs { struct Program; }

namespace hub::words
{

/** What an app can do for the user now. Decides its group in the panel and its mark in the rail. */
enum class Condition { Hidden, NotOpened, Asleep, Checked, Loading, Connected, SignedOut, Offline, Failed };

Condition condition(const ServiceRow& row);
bool isTrouble(Condition condition);                      ///< Silent though the user counts on it.
bool isResting(Condition condition);                      ///< Hidden, asleep, checked or not opened: no page.
bool hasReminders(const Service& service);                ///< Google Calendar: more than messages is missed while it sleeps.
bool hasAlerts(const Service& service);                   ///< All but Google Tasks. Of a page that nobody knows one cannot say that it has none.

QString trouble(const ServiceRow& row);                   ///< "offline, trying again", or empty when all is normal.
QString reason(const ServiceRow& row, bool isOpen);       ///< Why it is awake or silent: only the first reason, often none.
/** Why there is no page and what to do, below "Teams didn't load". */
QString didNotLoad(const ServiceState& state, const QString& name);
/** What sleeping would lose: "in a call or sharing", "unsent message", "unsaved changes", or empty. Stands in place of "Sleep". */
QString wouldLose(const ServiceRow& row);
QString refusal(Protection why);                          ///< The same as the end of a sentence: "it is in a call or sharing".
QString holds(const QString& name, Protection why);       ///< The same as a sentence: "Slack holds an unsent message."
QString waits(const QString& name);                        ///< "Slack is waiting for an answer." It has a box open.
QString downloading(qsizetype count);                     ///< "A download is running."
QString describeBadge(const ServiceRow& row);             ///< "12 unread", "1 new alert", or empty.
QString describe(const ServiceRow& row);                  ///< Tooltip and accessible name of an app in the rail or dock.
QString describe(const programs::Program& program);       ///< The same for another program.
/** And for a folder, by its name or those of its apps: "Google, folder, closed, 3 apps, 12 unread". `marks`: what else its tile shows. */
QString describe(const Folder& folder, const QString& name, int unread, const QStringList& marks);
QString silent(const Service& service, bool signedOut);   ///< "Teams is signed out. Messages do not arrive."
QString unread(int count);                                ///< "7 unread", for an alert. In full: "99+" twice would say nothing new.
QString notChecked(const QString& name);                  ///< Three checks in a row have read nothing.
QString checks(const ServiceRow& row);                    ///< How those of an app go, in brief: "checked every 5 min", "checks paused".
QString whyNotChecked(const ServiceRow& row);             ///< "Checks paused: metered network.", or empty if nothing is in the way.
QString pause(LookPause why);                             ///< Of that only "metered network".
QString whenUnused(const ServiceRow& row, const Settings& settings); ///< What the user's choice means right now, below the three words.

QString downloadProblem(DownloadProblem problem);         ///< One sentence, or empty when nobody knows.
QString moreFiles(const QString& name, const QString& site); ///< Nobody clicked for them. `site` sends them and may be empty.
QString downloaded(const QString& file, const QString& site);
QString savedFile(const QString& file, const QString& site); ///< The same for a notification, below "Download complete".
QString closing(const Settings& settings);                ///< What the X does, with the switches as they stand.
QString update(const UpdateInfo& info);                   ///< "up to date", "1.4.0 is available"...
QString updateNews(const UpdateInfo& info);               ///< The same as a sentence.
QString restartLabel(const UpdateInfo& info);             ///< For the button once it is ready.
QString wentBack(const QString& failed, const QString& current);
QString engineLacksFixes();                               ///< "misses security fixes"
QString engineAdvice();                                   ///< What to do about it.

// What becomes of the sign-ins on the disk.
QString protection(const DiskProtection& now);            ///< Below its heading in the settings. Empty while nobody has looked.
// Those that end in "Briefly" are for the title bar of a small window. The settings have the whole of it.
/** Why nothing can be encrypted on this system. */
QString obstacle(DiskProtection::Obstacle what, const QString& detail);
/** One sentence more: "Install it and start Comms Hub again." `isOff`: nothing is to be encrypted at the next start either, unless the user
 *  asks for it once more. */
QString whatHelps(DiskProtection::Obstacle what, bool isOff = false);
QString obstacleBriefly(DiskProtection::Obstacle what);
/** The same at the start, when the sign-ins are encrypted already. With what helps. */
QString notOpened(DiskProtection::Obstacle what, const QString& detail);
/** What the user should know before that, one paragraph each. */
QStringList beforeEncrypting();
QStringList beforeDecrypting(bool byPassphrase, const QStringList& damaged); ///< `damaged`: the apps that a damaged file is kept of.
QString roomToDecrypt(qint64 bytes);                      ///< So much is missing.
QString noRoomBriefly();
QString notEncrypted();                                   ///< The user has just asked for it.
QString notEncryptedBriefly();
QString leftAtQuit(const QStringList& names);             ///< Windows, at the next start: these stayed as they were. `names`: the apps.
QString leftAtQuitBriefly();
QString removedApp();                                     ///< In such a list, for whatever is left of apps that nobody knows the name of any more.
QString decrypted();                                      ///< Done, after a start.
QString notDecrypted(const QString& why);                 ///< It has nothing to do with an app. `why` without a full stop.
QString inUse(const QStringList& names);                  ///< That was why. `names`: the apps that share the profile it failed at.
QString notReadable(const QStringList& names, bool isOwn); ///< The same for a damaged one. `isOwn`: the user has added the app.
QString notDecryptedBriefly();
QString encrypting(const QString& name);                  ///< On the app's page, meanwhile.
QString keyChanged(PassphraseStep step);                  ///< Done.
QString keyNotChanged(PassphraseStep step, bool wrong);   ///< `wrong`: the passphrase of now was not the right one.
QString folderHadStopped();                               ///< And the program has started again.
QString folderHadStoppedBriefly();
QString hadFrozen();                                      ///< The same, because of the browser engine.
QString hadFrozenBriefly();

// Messages. Each is one whole sentence with the app's name in it.
QString fellAsleep(const Service& service, bool withButton = false); ///< The button keeps it awake, so the text need not say how.
QString isNowChecked(const ServiceRow& row);              ///< The same for one that is checked.
QString cannotSleep(const QString& name, const QString& why = {}); ///< `why` without a full stop.
QString hid(const QString& name);
QString isBack(const QString& name);
QString dataLeft(const QString& name);                    ///< Its profile is to be deleted, and something of it could not be.
QString notCleared(const QString& name);                  ///< The same for an app that stays.
QString sentTest(const QString& name);
QString noTest(const QString& name, bool offForAll);
QString notInstalled(const QString& name);                ///< Another program, with a button to its maker's page.
QString addedNotInstalled(const QString& name);           ///< The same when its button has just come: it has come all the same.
QString notStarted(const QString& name);

// About adding an app.
QString fullName(const catalog::App& app);                ///< Where one cannot see what stands beside it: "Outlook for work or school".
/** What to know before one signs in to a ready-made app, below its address. Empty for most. */
QString advice(const QUrl& address);
QString alreadyThere(const QString& name, bool hidden);   ///< The name is taken, so this one has a number.
QString notReadyMade();
QString noMailbox(const QString& domain);                 ///< The part of a mail address behind the "@".

} // namespace hub::words
