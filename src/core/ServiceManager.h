/**
 * @file ServiceManager.h
 * @brief Decides which apps are loaded, protects busy ones, and puts idle ones to sleep. Owns every service view.
 *
 * Port of electron/serviceManager.js. Works only through WebView, so tests drive it with a fake view and clock.
 */
#pragma once

#include "core/Types.h"
#include "engine/WebView.h"

#include <QObject>
#include <QTimer>

#include <functional>
#include <map>
#include <memory>

namespace hub
{

enum class ServiceStatus { Disabled, Unloaded, Loading, Active, Protected, Idle, Sleeping, Error };
enum class Protection { None, Active, KeepAlive, Capture, Popup, Draft, Media, UnloadVeto };
/** What remains of a short check. ToHome: the app opens there next time. SignedOut: it is, until somebody has signed in again. */
enum class LookEnd { Plain, ToHome, SignedOut };

struct ServiceState
{
    ServiceStatus status = ServiceStatus::Unloaded;
    Protection protection = Protection::None;
    QString error;
    bool canGoBack = false;
    bool canGoForward = false;
    bool manuallySlept = false;
    bool hasView = false;       ///< A page exists, whatever its status, so there is memory to free.
    bool blank = false;         ///< The page is on its way and there is nothing of it to look at yet.
    bool woken = false;         ///< It was asleep before this page was opened.
    bool offline = false;       ///< The error is about the connection.
    LoadFailure reason = LoadFailure::Other; ///< Why a page could not be loaded, while there is an error.
    bool givenUp = false;       ///< After this error nothing is tried any more until the user does it.
    bool signedOut = false;     ///< It shows, or showed when it went to sleep, a sign-in page. Nothing arrives until the user opens it.
    bool operator==(const ServiceState&) const = default;
};

class ServiceManager : public QObject
{
    Q_OBJECT

public:
    using ViewFactory = std::function<std::unique_ptr<WebView>(const Service&)>;
    using Clock = std::function<qint64()>; ///< Monotonic milliseconds.

    ServiceManager(ViewFactory factory, Clock clock, QObject* parent = nullptr);
    ~ServiceManager() override;

    /** Applies the config: creates, reloads, releases and reschedules as needed. Idempotent. */
    void sync(const HubConfig& config);
    /** The first one: the open app has the computer to itself until it has loaded, then the others follow one after another. Those in
     *  `locked` open no page until unlock(). */
    void syncAtStart(const HubConfig& config, const QStringList& locked = {});

    WebView* activeView() const;                   ///< Null while the selected app shows an error. See view().
    WebView* view(const QString& id) const;        ///< Null when asleep or not loaded.
    QString serviceIdFor(const WebView* view) const;
    ServiceState state(const QString& id) const;
    QStringList loadedIds() const;

    void reload(const QString& id, bool bypassCache); ///< The selected app is loaded if it is not; others are left asleep.
    void reloadActive(bool bypassCache);
    void goHome();
    /**
     * "Sleep now". False when refused at once: the selected app, not loaded, or popups open without `force`. Otherwise the
     * page is asked, and a call, an unsent message or its own objection still refuses: see sleepRefused().
     */
    bool sleep(const QString& id, bool force = false);
    /**
     * The computer is short of memory: of the apps nobody has used for `unusedMs`, the one unused for longest is asked as if
     * its time was up. One at a time, and only one that sleeps by itself at all: with "Put idle apps to sleep" off, those with short
     * checks. A page that does not say in full that nothing goes on in it is left until its time is really up.
     */
    void sleepOldest(qint64 unusedMs);
    void retryFailed();                             ///< Network came back, or the PC woke up.
    /**
     * Closes every page, runs `between`, and opens the same ones again, each where it was. False, and nothing happens,
     * while one of them is in a call, plays sound or has a pop-out. What only the page knows has to be asked before.
     */
    bool reopenPages(const std::function<void()>& between);

    /** Closes these apps' pages, forgets where they were, and opens none until unlock(): their sign-in data is being deleted. */
    void lock(const QStringList& ids);
    void unlock(const QStringList& ids);            ///< The selected one and those kept awake open again, at their home address.

    /**
     * A short check, see Looks.h: the app's home address opens without sound, while state(), view() and loadedIds() go on saying that the app
     * has no page, and nothing of its own changes. viewCreated() and viewClosing() come as for any page, and serviceIdFor() knows it. False,
     * and nothing happens, when the app is not one that is checked, is hidden, locked or signed out, has a page or a window, or had one a moment ago.
     *
     * endLook() closes the page. So does everything that would close an ordinary one: hiding, removing, lock(), reopenPages(), another address.
     * If the user opens the app or has it stay awake, this very page goes on as its ordinary one, and stateChanged() says so.
     */
    bool look(const QString& id);
    bool canLook(const QString& id) const;         ///< Whether it would.
    void endLook(const QString& id, LookEnd end = LookEnd::Plain);
    /** From look() until the page is closed, or goes on as the ordinary one. */
    bool isLooking(const QString& id) const;
    /** Whether this is the page of a check. viewClosing() can still ask: by then the app may have a page of its own. */
    bool isLook(const WebView* view) const;

    void protectCapture(const QString& id);         ///< Camera, microphone or screen was just granted.
    void popupOpened(const QString& id);
    void popupClosed(const QString& id);

    /** Where the home address landed after server redirects only; counts as the app's own site. During a check: that of the check. */
    QUrl landingUrl(const QString& id) const;

    /** Runs every due timer now. Tests call it after advancing the clock; the app uses an internal QTimer. */
    void tick();

signals:
    void stateChanged(const QString& id);
    /** The answer to sleep(): it stays awake, because of `why`. Capture, Draft, UnloadVeto, or Popup for one opened meanwhile. */
    void sleepRefused(const QString& id, hub::Protection why);
    /** It was put to sleep because nobody used it. Never after sleep(). */
    void fellAsleep(const QString& id);
    /** The page of a check did not load or has crashed. Comes before its viewClosing(), which needs no endLook(). */
    void lookBroke(const QString& id);
    void viewCreated(const QString& id, hub::WebView* view);
    void viewClosing(const QString& id, hub::WebView* view); ///< Last chance to un-parent widget().
    void activeViewChanged(hub::WebView* view);              ///< Null: nothing to show (loading failed, disabled).
    /** Whether there is an app awake that sleepOldest() could close, sooner or later. */
    void spareAppsChanged(bool any);
    /** The app's last view is gone and none is coming back: asleep, checked, disabled, removed or crashed for good. */
    void profileIdle(const QString& id);

private:
    void apply(const HubConfig& config);
    void close(const QStringList& ids);

    struct Entry;
    std::map<QString, std::unique_ptr<Entry>> m_entries;
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace hub
