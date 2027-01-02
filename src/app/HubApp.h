/**
 * @file HubApp.h
 * @brief The application: connects pages, settings, windows and the desktop, and applies every policy.
 *
 * Widgets reach it as HubActions, pages as WebViewDelegate. It is the only place where the two meet.
 *
 * LIFETIME: views go first, then the engine (which holds the profiles), then QApplication. The destructor takes that
 * order; main() destroys this object after exec() has returned and before QApplication.
 */
#pragma once

#include "app/DownloadGate.h"
#include "app/PermissionBroker.h"
#include "app/PopupGate.h"
#include "app/Updater.h"
#include "core/Looks.h"
#include "core/NotificationPolicy.h"
#include "core/ServiceManager.h"
#include "engine/Engine.h"
#include "platform/OtherProgram.h"
#include "ui/HubUi.h"
#include "ui/Windows.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace hub
{

class Box;
class PassphraseBox;
enum class VaultChange;
class ConfigStore;
class DesktopMotion;
class DockStage;
class Downloads;
class LinkOpener;
class MemoryStats;
class MemoryWatch;
class Notifier;
class PaceKeeper;
class PortalGreeting;
class ProfileVault;
class Prompts;
class ScreenWatch;
class TaskbarBadge;
class Tray;
class WakeWatcher;
class WindowHome;
struct MemorySample;
struct Shortcut;
struct SystemMemory;
struct Toast;

struct HubOptions
{
    QString dataFolder;                      ///< AppPaths::data, already prepared.
    QString folderWarning;                   ///< From AppPaths::prepare(). Shown once.
    QString electronFolder;                  ///< Empty: import nothing.
    QString downloadFolder;                  ///< Empty: the user's Downloads folder.
    ProfileVault* vault = nullptr;           ///< Opened, and outlives this. Null: the profiles are where the engine has them, and that is all.
    bool vaultHadStopped = false;            ///< That is why the program has started again by itself.
    bool hadFrozen = false;                  ///< The same, because the engine had.
    bool startHidden = false;
    bool startShown = false;                 ///< The user has just had it before him, so "Start in the tray" does not count.
    int trayWaitMs = 15000;                  ///< How long a hidden start waits for a desktop that is still starting to offer a tray.
    int trayGuardMs = 30000;                 ///< How often a window hidden in the tray checks that the tray still exists.
    /** False for tests and for the self-test: no tray, notifications, taskbar badge, login item or update check. */
    bool desktopIntegration = true;
    bool standardProfile = false;            ///< Not a test folder: "Start at login" and the automatic update check apply.
    std::function<bool(const QUrl&)> launch; ///< Hands a link to the system. Empty: QDesktopServices.
    /** Where another program is, and starting it. Empty: platform/OtherProgram.h. */
    std::function<std::optional<FoundProgram>(const programs::Program&)> findProgram;
    std::function<bool(const FoundProgram&, const QString& leave)> startProgram;
    /** What the desktop offers for the dock. Empty: DockStage::create() and DockStage::platformForDock(). */
    std::function<std::unique_ptr<DockStage>(ScreenWatch&, QString*)> dockStage;
    std::function<QByteArray()> dockPlatform; ///< Gives nothing where the user has chosen Qt's platform.
    int quietCheckMs = 60000;                ///< How often an outdated engine looks for a quiet moment to restart.
    int outdatedWarningMs = 24 * 60 * 60 * 1000; ///< After this long without one the user is told.
    QUrl updateEndpoint;                     ///< Empty: where the releases are.
    std::function<Updater::Parts()> updateParts; ///< Empty: what this copy can do, but only the one with the standard profile.
    int firstUpdateCheckMs = 15000;
    int updateCheckMs = 24 * 60 * 60 * 1000; ///< Then this often, but only when somebody comes to the app or the PC wakes up.
    std::function<SystemMemory()> systemMemory; ///< Empty: the computer's own.
    int memoryCheckMs = 30000;               ///< How often that is looked at while an app nobody uses is awake.
    int spareAfterMs = 60000;                ///< Not used for this long, an app goes when the memory runs short.
    int signedOutMs = 120000;                ///< Renewing a session passes through a sign-in page. Only one that stays means signed out.
    int sleepLineMs = 60 * 60 * 1000;        ///< Between two lines about apps that have fallen asleep. They do it one soon after the other.
    LookTimes lookTimes;                     ///< Of the short checks. Only tests have others.
    std::function<Surroundings()> surroundings; ///< Empty: the computer's own. Pages, sleep and memory are added to either.
};

class HubApp : public QObject, public HubActions, public WebViewDelegate
{
    Q_OBJECT

public:
    HubApp(HubOptions options, std::unique_ptr<Engine> engine);
    ~HubApp() override;

    void start();
    void reveal();                           ///< Brings the app back in its current mode. A second launch does this.
    void saveNow();                          ///< Writes pending settings and sign-ins, in a second at most. The session is ending.

    ServiceManager& services() const { return *m_manager; }
    ConfigStore& config() const { return *m_config; }
    MainWindow* mainWindow() const { return m_main.get(); }
    /** Pop-out windows an app has open. */
    int popupCount(const QString& serviceId) const { return m_popupGate.openCount(serviceId); }
    /** Windows and links refused because nobody clicked. */
    int refusedCount(const QString& serviceId) const { return m_refused.value(serviceId).count; }
    bool isDownloading(const QString& serviceId) const;
    /** Why no short check began when that was last asked. None also as long as no app is checked. */
    LookPause lookPause() const { return m_lookPause; }
    HubSnapshot snapshot() const;

    // HubActions
    void selectService(const QString& id) override;
    void reorderServices(const QStringList& ids) override;
    void setFolders(const QList<Folder>& folders, const QStringList& ids) override;
    QString saveService(const ServiceDraft& draft) override;
    void removeService(const QString& id, bool deleteData) override;
    void clearData(const QString& id) override;
    void setServiceEnabled(const QString& id, bool enabled) override;
    void setWhenUnused(const QString& id, WhenUnused way) override;
    void setServiceNotifications(const QString& id, const NotificationSettings& settings) override;
    void setZoom(const QString& id, double factor) override;
    void sleepService(const QString& id) override;
    void resetPermissions(const QString& id) override;
    void openInBrowser(const QString& id) override;
    void sendTestAlert(const QString& id) override;
    void addProgram(const QString& id) override;
    void openProgram(const QString& id) override;
    void removeProgram(const QString& id) override;
    void reload(bool bypassCache) override;
    void reloadService(const QString& id) override;
    void startAfresh(const QString& id) override;
    void goBack() override;
    void goForward() override;
    void goHome() override;
    void find(const QString& text, bool forward) override;
    void openDevTools() override;
    void changeSettings(const Settings& settings) override;
    void encryptSignIns(bool on) override;
    void askForPassphrase(PassphraseStep step) override;
    void enterDockMode() override;
    void enterFullMode() override;
    void checkForUpdates() override;
    void openUpdatePage() override;
    void installUpdate() override;
    void restartForUpdate() override;
    void quit() override;

    // WebViewDelegate
    void newWindow(WebView& source, std::shared_ptr<NewWindowRequest> request) override;
    void permission(WebView& source, const QUrl& origin, Permission permission, std::function<void(bool)> answer) override;
    QString screenAsker(WebView& source, const QUrl& origin) override;
    void screenChosen(WebView& source) override;
    void notification(WebView& source, WebNotification notification) override;
    void externalLink(WebView& source, const QUrl& url, bool userInitiated) override;
    bool allowNavigation(WebView& source, const QUrl& url, bool userInitiated) override;
    QString downloadPath(WebView& source, const QString& suggestedName, const DownloadOrigin& from = {}) override;
    void moreDownloads(WebView& source, const QUrl& origin, std::function<void(bool)> answer) override;
    void downloadFinished(WebView& source, const QString& path, bool ok, DownloadProblem problem = DownloadProblem::Unknown) override;
    void closeRequested(WebView& source) override;
    bool keyPressed(WebView& source, int qtKey, Qt::KeyboardModifiers modifiers, bool autoRepeat) override;

signals:
    void quitRequested();
    /** The user has agreed, and the settings are saved. `hidden`: nothing was to be seen of it, and so it is to stay. */
    void restartRequested(bool hidden = false);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** A window a page opened. `window` deletes itself; the entry goes with its closed() signal. */
    struct Popup
    {
        /** Blank: the page's first address decides whether this is a pop-out or a link in disguise. */
        enum class Stage { Blank, Opening, Settled };
        QPointer<PopupWindow> window;
        QPointer<WebView> view;
        QString serviceId;
        Stage stage = Stage::Blank;
        bool clicked = false; ///< Somebody clicked to open it, or in it. Only then may it leave the app's own site.
    };

    /** A running download keeps its app awake. The entry goes when it ends or the last page that could tell does. */
    struct Download
    {
        QString path;
        QString serviceId;
        QPointer<WebView> source; ///< The app's own page once the window that started it has closed.
        QString site;             ///< The host that sends it, for the user. Empty when nobody can tell.
    };

    /** A download that nobody clicked for. */
    struct HeldFile
    {
        QString sender;           ///< As DownloadGate has it.
        QString site;             ///< The host, for the user.
        std::function<void(bool)> answer; ///< Empty when it cannot be started from here.
    };

    /** Those of one page. They wait for the user's yes, for each sender one, and are forgotten with the page. */
    struct Held
    {
        QList<HeldFile> files;
        QHash<QString, qint64> quietUntil; ///< By sender. One message for a page that keeps trying.
        bool isMissed = false;    ///< The user was in another window when it came. Said again when he is back.
    };

    /** Windows and links refused because nobody clicked, since the app's page was loaded. */
    struct Refused
    {
        int count = 0;
        qint64 quietUntil = 0; ///< One message for a page that keeps trying.
    };

    /** One page that was asked what it holds. */
    struct Asked
    {
        QPointer<WebView> page; ///< Null: closed before it had answered, so it holds nothing any more.
        QString serviceId;
        GuestState guest {};
    };

    /** Something that is about to close, and what to ask when that would lose something. */
    struct Leaving
    {
        QString key {};                  ///< An app's id, one per window, "dock mode", or empty for the whole program. The last wish counts.
        QString question {};             ///< "Quit Comms Hub?"
        QString button {};               ///< "Quit"
        QStringList details {};          ///< Said before what would be lost. With one, the question comes in any case.
        QList<WebView*> pages {};
        qsizetype downloads = 0;         ///< That would end with it.
        QPointer<PopupWindow> window {}; ///< Where to ask. Null: in the main window or the dock.
        bool fromAnywhere = false;       ///< Asked for in the tray, say, while the user looks at another program.
        std::function<void()> then {};
    };

    struct Asking
    {
        Leaving about;
        quint64 turn = 0;                ///< Tells its answers from those to a question that it took the place of.
        QPointer<Box> box {};            ///< Null: its pages are being asked.
    };

    /** An app that nothing arrives from. The entry goes when it works again. */
    struct Silence
    {
        int failures = 0;                ///< In a row.
        bool failed = false;             ///< The last thing heard of it.
        bool told = false;
        std::optional<qint64> signedOutAt {};
    };

    /** What the rail badge is made of. */
    struct Attention
    {
        int unreadInTitle = 0;
        int unseenAlerts = 0;
    };

    // Lookup
    const Service* service(const QString& id) const;
    QString serviceIdFor(const WebView& view) const;  ///< Popups count for the app that opened them.
    Popup* popupFor(const WebView& view);
    const Popup* popupFor(const WebView& view) const { return const_cast<HubApp*>(this)->popupFor(view); }
    bool isOnScreen(const WebView& view) const;        ///< A pop-out only together with its app.
    bool isClosedPopup(const WebView& view) const;
    bool isOwnSite(const QUrl& url, const Service& service) const;
    int badgeFor(const Service& service, bool* alerts) const;
    bool isViewing(const QString& serviceId) const;

    // Windows
    bool dockMode() const;                             ///< There is a dock. The settings may want one that is not possible here.
    std::unique_ptr<DockStage> makeStage(QString* problem) const;
    void findDockWay();
    void askToRestartForDock();
    void releaseDock();                                ///< After dock mode.
    void followFullScreen(WebView& view);
    void leaveFullScreen();                            ///< Every page of the hub.
    void leaveStaleFullScreen();                       ///< The page of an app that has given way to another one.
    PageHost* host() const;                            ///< Shows the selected page: the main window or the dock.
    QWidget* hostWindow() const;                       ///< Its window when the user can see it, else null.
    void applyWindowMode(bool hidden);
    void ensureMainWindow();
    void showMainWindow();
    void goToTaskbar();                      ///< A hidden window without a tray. Hidden again when that comes back.
    void watchTray();
    void releaseMainWindow();
    void giveHome(QObject* shown);                     ///< Any other window of ours: none may stay out of sight when its screen goes.
    void presentPage();
    void onMainCloseRequested();
    void onTrayReady(bool available);
    void startPages();
    QStringList appsIn(const QStringList& folders) const;
    QStringList namesIn(const QStringList& folders) const;
    QStringList everyNameIn(const QStringList& folders) const; ///< Also if there is something of an app that was removed and left its data here.
    DiskProtection protection() const;
    void onKeyChanged(VaultChange result);
    void tellOfVault();                      ///< At the start: what has become of the wish to have no encryption any more.
    void tellHindrance(const QString& briefly, const QString& text); ///< In the title bar, and below the switch.
    void onEncrypted(bool isDone);
    void onRoomFound(qint64 missing, const QStringList& damaged);
    void restartForVault(bool isAsked);
    void stopEncrypting();
    void onDecrypting(bool needsStart);
    void eraseProfile(const QString& id, std::function<void(bool)> done);
    void followLoginItem();                  ///< The switch shows what the system will really do.
    // HubAppPrograms.cpp
    std::optional<FoundProgram> whereIs(const programs::Program& program) const;
    void tellNotInstalled(const programs::Program& program, const QString& text);
    void stepAside();
    // HubAppUpdates.cpp
    struct News { QString text; Tone tone = Tone::Info; StatusAction action; };
    void startUpdates();
    void recallUpdates();
    void whenNobodyShares(std::function<void()> then); ///< Once no page uses the camera, the microphone or the screen. Else never.
    void onUpdateChanged();
    void tellReady();
    void tellNews();
    void tellWhatRuns();                     ///< After a start: a new version, or the one before it again.
    void checkForUpdatesAgain();             ///< The user or the PC is back. Mostly nothing: see UpdateChecker::checkIfDue().
    void welcomeFromElectron();              ///< On the one start that copied the old app's settings.

    // Reactions
    void onConfigChanged();
    void onViewCreated(const QString& id, WebView* view);
    void onViewClosing(const QString& id, WebView* view);
    void readTitle(const QString& id, const WebView& view, const QString& title);
    void setUnread(const QString& id, int count);    ///< What the page counts in its title.
    void onServiceState(const QString& id);
    void onSleepRefused(const QString& id, Protection why);
    void onFellAsleep(const QString& id);
    const Service* unsaidSleeper() const;    ///< Whose sleep is to be told right now. Null: nobody's, or this is not the moment.
    void tellOfSleep();
    void watchSilence(const QString& id);
    void tellSilence(const Service& owner, const QString& text);
    // HubAppChecks.cpp
    bool isChecked(const Service& service) const;      ///< Its number is read while it sleeps, and that is good for something.
    bool isLook(const WebView& view) const;            ///< The page of a check, which nobody has asked for and nobody sees.
    Surroundings surroundings() const;
    void followChecks();
    bool mayCheckNow();                                ///< And notes what speaks against it.
    void beatChecks();
    void followTakeover(const QString& id);
    void onChecked(const Looks::Found& found);
    void onCheckBroke(const QString& id);
    void scheduleRender();
    void render();
    void renderDue();                        ///< What is still to be drawn, now: whoever presses means what is so, and not what was.
    void updateAttention();
    void updateMemorySampling();
    void dropLostDownloads();
    void holdDownload(const WebView& source, const Service& owner, HeldFile file);
    void offerHeldDownloads(const Service& owner); ///< One line in the title row for each sender, with a button.
    void saveHeldDownloads(const QString& id, const QString& sender);
    void dropHeldDownloads(const QString& id);
    void markSeen(const QString& id);
    void forgetAlerts(const QString& id);              ///< Of an app that goes: the count, what is on the desktop and what waits.
    bool runShortcut(int qtKey, Qt::KeyboardModifiers modifiers, bool autoRepeat);
    void runShortcutAction(const Shortcut& shortcut);
    void activate(const QString& id);                  ///< Selects an app without bringing a window up.
    void uncoverPage();                                ///< The user asks for the page, and the settings may be in its place.
    void updateService(const QString& id, const std::function<void(Service&)>& edit);

    // Messages
    void showStatus(const QString& text, Tone tone = Tone::Info, const StatusAction& action = {}, const QString& about = {});
    bool showToast(Toast toast, bool evenWhenOff = false);
    void showFoldedToasts();
    void openLink(const QUrl& url, const QString& source, const QString& appName, bool clicked = true);
    void refuseUnasked(const WebView& source, const Service& owner, const QUrl& url);
    std::optional<PermissionBroker::Request> requestOf(WebView& source, const QUrl& origin, Permission permission);
    void onQuestionRefused(const QString& id, const QWidget* window);

    // Popups
    void addPopup(const Service& owner, NewWindowRequest& request, bool clicked);
    void showPopup(PopupWindow& window);               ///< In front, because the user asked for it.
    bool isCoveredByDock(const QRect& window) const;
    void popupGone(const PopupWindow* window);
    void closePopupSoon(const WebView& view);          ///< Queued: the page is still running its own code.
    void closePopups(const QString& serviceId);
    void sleepClosingPopups(const QString& id);

    // Leaving, see HubAppLeaving.cpp.
    QList<WebView*> pagesOf(const QString& serviceId) const; ///< Its own page first, then its pop-outs.
    QList<WebView*> everyPage() const;
    qsizetype downloadsOf(const QStringList& serviceIds) const;
    qsizetype downloadsLost(const QStringList& serviceIds) const; ///< The same, where they end with the app's pages.
    static Protection heldBy(const GuestState& guest);       ///< What a page said it would lose. None also when it said nothing.
    Protection atStake(const Asked& one) const;              ///< The same, and for an app that said nothing now what it has said before.
    void askPages(const QList<WebView*>& pages, int answerMs, std::function<void(const QList<Asked>&)> done);
    void askIfBusy(const Leaving& leaving);
    void askToClose(PopupWindow& window);
    void askToSendAgain(WebView& view, bool bypassCache);    ///< See WebView::formHeld().
    void quitNow();
    void leaveNow(std::function<void()> then); ///< `then` ends the program. Everything is saved by then.
    void removeNow(const QString& id, bool deleteData);
    void hideNow(const QString& id);
    void clearNow(const QString& id);
    QStringList sharingProfile(const QString& serviceId) const; ///< Every app there is that signs in together with this one.

    // A newer engine
    static bool isInUse();                             ///< The user is in one of our windows, or a box is open.
    void onEngineOutdated();
    void restartEngineWhenQuiet();                     ///< One look.
    void restartEngine();

    HubOptions m_options;
    std::unique_ptr<ScreenWatch> m_screens; ///< Outlives every window that listens to it.
    std::unique_ptr<Engine> m_engine;
    std::unique_ptr<ConfigStore> m_config;
    std::unique_ptr<Prompts> m_prompts;
    std::unique_ptr<LinkOpener> m_links;
    std::unique_ptr<PermissionBroker> m_permissions;
    std::unique_ptr<Downloads> m_downloads;
    std::unique_ptr<Tray> m_tray;
    std::unique_ptr<Notifier> m_notifier;
    std::unique_ptr<TaskbarBadge> m_taskbar;
    std::unique_ptr<Updater> m_updates;
    std::unique_ptr<WakeWatcher> m_wake;
    std::unique_ptr<DesktopMotion> m_motion;
    std::unique_ptr<PortalGreeting> m_portal;
    std::unique_ptr<MemoryStats> m_memory;
    std::unique_ptr<MemoryWatch> m_memoryWatch;
    std::unique_ptr<PaceKeeper> m_pace;
    std::unique_ptr<ServiceManager> m_manager;
    std::unique_ptr<MainWindow> m_main;
    QPointer<WindowHome> m_mainHome;        ///< The main window's own.
    QPointer<PassphraseBox> m_passphraseBox;
    std::optional<PassphraseStep> m_keyStep; ///< What is being done with the key right now.
    QString m_vaultHindrance;               ///< See DiskProtection::hindrance.
    QElapsedTimer m_vaultAsked;             ///< Valid while the encryption is being turned on or off, or somebody looks whether there is room without it.
    bool m_isSavingKey = false;             ///< The first or the second of those.
    bool m_wasAskedToStop = false;          ///< The user, before it is turned off.
    std::unique_ptr<DockStage> m_stage;     ///< Both exist only in dock mode.
    std::unique_ptr<DockUi> m_dock;

    std::vector<Popup> m_popups;            ///< Open windows only.
    QList<QPointer<PopupWindow>> m_popupWindows; ///< Closed ones as well, until Qt has deleted them.
    QPointer<MainWindow> m_retired;         ///< A main window waiting to be deleted.
    /** What this desktop has for the dock. Known from start() on. */
    struct DockWay
    {
        QString problem;                    ///< Why there can be no dock. Empty when there can.
        QString note;                       ///< What the user should know about the dock here.
        bool needsRestart = false;          ///< It works, but not in this process.
    };
    DockWay m_dockWay;
    QList<QPointer<WebView>> m_films;       ///< Pages in full screen.
    QList<Download> m_running;              ///< Downloads.
    PopupGate m_popupGate;
    QHash<QString, Refused> m_refused;
    RateLimiter m_refusedNotices { 5, 600000 };
    RateLimiter m_downloadNotices { 1, 60000 };
    RateLimiter m_programStarts { 1, 5000 };
    DownloadGate m_downloadGate;
    QHash<QString, Held> m_held;
    QHash<QString, qint64> m_emptyWindowUntil; ///< The user allowed one empty window without a click, until then.
    QHash<QString, Attention> m_attention;
    QHash<QString, qint64> m_memoryByService;
    qint64 m_memoryTotal = -1;
    qint64 m_memoryShell = -1;
    ToastThrottle m_throttle;
    QSet<QString> m_sleepAsked;             ///< Apps the user asked to put to sleep; the outcome is reported once.
    QStringList m_dozedOff;                 ///< Those that fell asleep by themselves. Some may be awake again.
    qint64 m_sleepQuietUntil = 0;           ///< See HubOptions::sleepLineMs.
    std::map<QString, Asking> m_leaving;    ///< At most one for each Leaving::key.
    quint64 m_leavingTurn = 0;
    QSet<QString> m_clearing;               ///< Profiles that are being deleted. Their apps stay closed until then.
    QHash<QString, Silence> m_silence;      ///< At most one for each app.
    Looks m_looks;
    LookPause m_lookPause = LookPause::None;
    bool m_isGoingToSleep = false;          ///< The PC. Until its network is back.
    QPointer<WebView> m_searched;           ///< The page whose find highlight still has to be cleared.
    QPointer<WebView> m_presented;          ///< The page in the window. Null: the shell's own words are there instead.
    QString m_awaited;                      ///< The app whose page those words stand for,
    QPointer<QWidget> m_focusBefore;        ///< and what had the focus when they came.

    QTimer m_renderTimer;
    QTimer m_foldTimer;
    QTimer m_silenceTimer;                  ///< Runs while an app has just come to a sign-in page.
    QTimer m_lookTimer;                     ///< Runs while any app is checked.
    QTimer m_trayGuard;                     ///< Runs while the app is only reachable through the tray, and while it waits for one.
    QTimer m_quietTimer;                    ///< Runs while the engine is outdated.
    QTimer m_stepAside;                     ///< The dock folds at its end, because another program was opened from it.
    int m_quietChecks = 0;                  ///< How many in a row found nobody in the app.
    QDateTime m_warnOutdatedAt;
    bool m_startHidden = false;
    bool m_waitsForTray = false;            ///< The window is in the taskbar only because the tray went away.
    bool m_updateAsked = false;             ///< The user pressed the button, so the outcome is announced.
    bool m_installAsked = false;            ///< The same for "Install".
    std::optional<News> m_news;             ///< Waits for the user to be back.
    QDateTime m_readyToldAt;                ///< When this start has announced the one in Settings::readyUpdate.
    QString m_alteredTold;                  ///< The version that is not what was built, once the user knows.
    bool m_isLeaving = false;               ///< The sign-ins are being written, and then the program ends. No check may open a page any more.
    bool m_closing = false;
};

} // namespace hub
