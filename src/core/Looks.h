/**
 * @file Looks.h
 * @brief The rules of the short checks: whose turn it is, when a check is over, and what it has found.
 *
 * Every few minutes a sleeping app is opened out of sight, its unread number is read, and it closes again. Nothing here opens a page, shows
 * an alert or knows the time: that is passed in, always from the same clock that only goes forward. One check at a time.
 */
#pragma once

#include "core/Types.h"

#include <QStringList>

#include <map>
#include <optional>

namespace hub
{

/** In milliseconds. Only tests have others. */
struct LookTimes
{
    qint64 afterStart = 60'000;       ///< Before this the program has better things to do.
    qint64 afterPage = 10'000;        ///< Opened at once after its last page, an app can come up without its sign-in.
    qint64 every = 5 * 60'000;        ///< From the beginning of one check to the next.
    qint64 whenStuck = 60 * 60'000;   ///< The same while an app can't be checked.
    qint64 settled = 20'000;          ///< Since the page has loaded: it may renew its sign-in after it has shown its number. Longer on a slow network.
    qint64 steady = 5'000;            ///< Since the number has changed.
    qint64 limit = 120'000;           ///< For a whole check, whatever the page does.
    qint64 gap = 30'000;              ///< After more than this without a beat the computer has slept, and the page with it.
    qint64 nobodyHere = 60 * 60'000;  ///< Since somebody has used the computer.
    qint64 beat = 30'000;
    qint64 fastBeat = 1'000;
};

/** What the computer is like right now, as far as anybody knows. What nobody can tell speaks against nothing. */
struct Surroundings
{
    bool isPageOpen = false;          ///< Of any app. Without one, a check would have to start the whole browser.
    bool isGoingToSleep = false;      ///< From then until it is awake again and has its network back.
    std::optional<qint64> unusedFor {};
    bool isOffline = false;
    bool isMetered = false;
    bool savesBattery = false;
    bool isMemoryShort = false;
};

/** Why no check may begin. Unsaid: for a reason that the user need not hear of. */
enum class LookPause { None, Unsaid, NoNetwork, Metered, BatterySaver, LittleMemory };
LookPause pauseOf(const Surroundings& now, const LookTimes& times = {});

class Looks
{
public:
    enum class Result { Read, SignedOut, Nothing };

    /** What has to follow from a check that is over. */
    struct Found
    {
        QString id;
        Result result = Result::Nothing;
        std::optional<int> number {}; ///< For the icon from now on. Without one it keeps what it has.
        bool isMore = false;          ///< More than before, so the app should open where that is.
        bool wantsAlert = false;      ///< It is more, and the page has not shown an alert itself.
        bool isStuck = false;         ///< The app can't be checked, and that has to be said. Only once in a row.
    };

    explicit Looks(qint64 startedAt, const LookTimes& times = {}) : m_times(times), m_startedAt(startedAt) {}

    /** All there are, whenever the settings change. What is known of an app goes with it, and with its address. */
    void setApps(const QList<Service>& services, qint64 now);

    /** Whose turn it is, who has waited longest first. None during a check. Whether they may open now is not known here. */
    QStringList due(qint64 now) const;
    int beat() const;                 ///< When to ask again, be it due() or tick(). 0: never, because no app is checked.
    bool isStuck(const QString& id) const;
    void retry(qint64 now);           ///< Network came back, or the PC woke up: what can't be checked is tried at once.
    void pageClosed(const QString& id, qint64 now); ///< The ordinary page of an app, not that of a check.
    void forget(const QString& id);   ///< What its titles have said: whoever signs in next may be somebody else.

    // ---- The check that is going on. Whatever is said of another app's page means nothing. -----------------------
    void begin(const QString& id, qint64 now);
    QString running() const { return m_running ? m_running->id : QString(); }
    void loading(const QString& id, bool isLoading, qint64 now);
    /** Before the title is read for this address. */
    void wentTo(const Service& service, const QUrl& address);
    void alerted(const QString& id, qint64 now); ///< The page has shown an alert of its own. Also without a check.
    /** What a title says, and only that. Also without a check: an app that is awake tells what is known, too. */
    void counted(const QString& id, int number, qint64 now);

    // ---- Its end -------------------------------------------------------------------------------------------------
    std::optional<Found> tick(qint64 now);            ///< When it is over: once.
    std::optional<Found> broke(const QString& id);    ///< The page did not load, or has crashed.
    void drop(const QString& id);                     ///< As if it had never been.
    /** The page goes on as the app's ordinary one. What it has counted so far is for the icon. */
    std::optional<int> takenOver(const QString& id);

private:
    struct App
    {
        QUrl address;
        bool isChecked = false;
        std::optional<int> known {};  ///< The last number that a title has said since the program started.
        int alerts = 0;               ///< Those that its own page has shown since then.
        bool saidNone = false;        ///< The last check read 0 after a higher number. The next one has to say so, too.
        int failures = 0;             ///< Checks in a row with nothing read.
        qint64 dueAt = 0;
    };
    struct Running
    {
        QString id;
        qint64 began = 0;
        qint64 heardAt = 0;           ///< The latest time that anybody has named.
        qint64 loadingSince = 0;
        qint64 longestLoad = 0;
        std::optional<qint64> loadedAt {};
        std::optional<int> number {};
        qint64 numberAt = 0;
        bool isInApp = true;
        bool isSignedOut = false;     ///< On a sign-in page, or on another site since one.
        bool hasAlerted = false;
    };

    Running* running(const QString& id) { return m_running && m_running->id == id ? &*m_running : nullptr; }
    void hear(qint64 now);            ///< Before any time of a check is compared or kept.
    Found end(Result result);

    const LookTimes m_times;
    const qint64 m_startedAt;
    std::map<QString, App> m_apps;
    std::optional<Running> m_running; ///< Always of an app in m_apps.
};

} // namespace hub
