/**
 * @file SealedProfiles.h
 * @brief All profiles that are encrypted while their apps sleep: the threads, their order, and what there is to tell about them. What is
 *        done to one of them is in SealedProfile.h. When it is done is for ProfileKeeper to say, and at "Quit" for end().
 *
 * WHO GOES FIRST. Whoever wakes an app waits for nobody: getting back has threads of its own. Putting away has one, for one profile after
 * the other, and what tidy() does at the start has the same one. A profile that somebody wants goes back at once, whether its turn has
 * come or not.
 *
 * WHICH FOLDER. Edge keeps the profile "app-x" in a folder of the name `prefix` + "app-x" (asked for in the lab). A later Edge may do
 * otherwise, or an administrator has moved all of them. Then found() says so, and that profile is never put away: as before, and nothing is lost.
 *
 * WHAT THE USER WANTS GONE. Forget deletes what is encrypted, and the browser its folder, as far as it can. What is left of that when the browser
 * has ended is deleted at the end, unless a page has had the profile since.
 */
#pragma once

#include "vault/ProfileStore.h"
#include "vault/SealedProfile.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QThreadPool>

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace hub
{

class SealedProfiles final : public QObject, public ProfileStore
{
    Q_OBJECT

public:
    struct Places
    {
        QString profiles;                                   ///< The folder that the browser has them in.
        QString prefix;                                     ///< What it puts before the name of each.
        QString vault;                                      ///< Beside vault.json. On the same disk.
    };
    struct Times
    {
        int putAwayAfterMs = SealedProfile::SealAfterMs;
        int settleAfterMs = SealedProfile::SettleMs;
        int edgeTakesMs = 20'000;                           ///< At most, until one that has just ended lets go of its files. See giveBack().
        int giveUpAfterMs = 60'000;                         ///< In end(): nobody has let go of any profile for so long.
    };
    struct State
    {
        QStringList onlyAtEnd;                              ///< TooLarge.
        QStringList noRoom;                                 ///< Those stay in the clear.
        QStringList failed;                                 ///< Those, too: a link in the profile, for example. The log says why.
        QStringList inUse;                                  ///< Those for now, or something of them: somebody else has a file of them open.
        QStringList elsewhere;                              ///< And those for good, see found(). Until then those of the last run.
        QStringList leftAtEnd;                              ///< See LeftBehind. One that has been encrypted since is not in here any more.
        quint64 needed = 0;                                 ///< For the largest of those.
        QStringList unreadable;                             ///< Damaged, or without its key. No page has them.
        bool operator==(const State&) const = default;
    };

    /** Also without a key: what was on its way when the program ended still has to get back. */
    SealedProfiles(Places places, MasterKeys keys, Times times, QObject* parent = nullptr);
    SealedProfiles(Places places, MasterKeys keys) : SealedProfiles(std::move(places), std::move(keys), Times()) {}
    ~SealedProfiles() override;                             ///< Undoes what is being put away.

    /** Cleans up after the last run. Whoever wants a profile meanwhile does not wait for the others. */
    void tidy();

    void run(Task task, const QString& profile, Answer answer) override;
    void stop(const QString& profile) override;
    bool canGoBack(const QString& profile) const override;
    void proved(const QString& profile) override;
    QStringList inTheClear() const override;
    void found(const QString& profile, const QString& folder) override;
    int putAwayAfterMs() const override { return m_times.putAwayAfterMs; }
    int settleAfterMs() const override { return m_times.settleAfterMs; }

    /** With the user's word: an empty profile in the place of the one that is Damaged. That file is kept. */
    bool setAside(const QString& profile);
    const State& state() const { return m_state; }

    /** From now on none is put away, or they are again. Whatever is encrypted still gets back. */
    void pause(bool isPaused) { m_isPaused = isPaused; }

    struct Given
    {
        QString profile;                                    ///< The one that could not be got back. Empty: it has nothing to do with one of them.
        StoreResult result;
    };
    /**
     * Before the browser starts: all of them back into the clear, one after the other, each compared and on the disk. `done` comes once. If one
     * could not be got back, all are encrypted as before. The encrypted files stay in any case, until somebody deletes the whole vault. When
     * this object goes meanwhile, whoever comes next goes on.
     */
    void giveBack(std::function<void(const Given& given)> done);
    /** So much has to be free for that. 0: nothing is encrypted, and whoever has no room left can turn it off all the same. */
    static std::uint64_t neededFor(const Places& places);
    /** Whether there is room for that, or so much has to be free. Waits for the disk, a moment. */
    static std::uint64_t missingFor(const Places& places);
    static QStringList damaged(const Places& places);       ///< Those that a file is kept of, see setAside().
    /** Whether there is anything that lies only here. */
    static bool hasAny(const Places& places);
    /** Before the vault is moved aside: whatever of a profile lies in it in the clear gets back, or goes. Needs no key. Waits for the disk. */
    static void tidyNow(const Places& places);

    /** The browser has gone, or is going: puts all of them away, the smallest first. `done` comes once. After this only stopEnd().
     *  Which ones it had to do is in a file until they are done, for leftAtEnd(). While paused, that is all. */
    void end(std::chrono::milliseconds within, std::function<void()> done);
    void stopEnd() { m_isStopped = true; }                  ///< Somebody waits for the program to be gone.

    /** What the last end() left in the clear, or something of it. */
    struct LeftBehind
    {
        QStringList names;                                  ///< Somebody had them open all the time, there was no room, or the PC went off.
        QStringList elsewhere;                              ///< See found().
    };
    /** If stopEnd() came, only what is elsewhere. Says it once, but that one until end() knows better. Only before any other call. */
    static LeftBehind leftAtEnd(const Places& places);
    /** For state(). */
    void remember(const LeftBehind& left);

    /** Whether it can be one that the engine has made. Everything else in these folders is left alone. */
    static bool isName(const QString& profile);

    /** For the tests, for every profile. See SealedProfile::reached. */
    std::function<void(SealedProfile::Step step)> reached;

signals:
    void changed();                                         ///< state()

private:
    struct One
    {
        One(const SealedProfile::Places& places, const MasterKeys& keys) : sealed(places, keys) {}
        std::mutex turn;                                    ///< For everything below.
        SealedProfile sealed;
        bool isTidy = false;
        std::atomic<bool> isWanted = false;                 ///< See stop().
        std::atomic<bool> isForgotten = false;              ///< Nothing of it is worth keeping until a page has it again.
    };
    struct Waiting
    {
        QString profile;
        Answer answer;
    };
    using Work = std::function<StoreResult(One& one)>;

    std::shared_ptr<One> at(const QString& profile) const;
    static SealedProfile::Places placesOf(const Places& places, const QString& profile);
    static QStringList everyName(const Places& places);
    static void makeTidy(One& one);
    void start(QThreadPool& pool, int priority, const QString& profile, Work work, Answer answer);
    void putNext();
    void note(const QString& profile, Task task, const StoreResult& result);
    Given giveAllBack(const std::vector<std::pair<QString, std::shared_ptr<One>>>& all) const;
    static Given notGiven(const Places& places);            ///< Done: everything that lies here encrypted is in the clear as well.
    void putAllAway(const std::vector<std::pair<QString, std::shared_ptr<One>>>& all, const QStringList& elsewhere, bool isPaused,
                    std::chrono::steady_clock::time_point until) const;

    const Places m_places;
    const MasterKeys m_keys;
    const Times m_times;
    State m_state;
    QHash<QString, quint64> m_needed;                       ///< By those of State::noRoom.
    QSet<QString> m_elsewhere;                              ///< See found().
    mutable std::map<QString, std::shared_ptr<One>> m_all;  ///< One for each profile, for as long as the program runs.
    std::deque<Waiting> m_waiting;                          ///< To be put away.
    QString m_putting;                                      ///< The one that is.
    bool m_isPaused = false;
    std::atomic<bool> m_isStopped = false;
    std::atomic<bool> m_isOver = false;
    QThreadPool m_quick;                                    ///< Somebody waits for these. Last: they use the members above.
    QThreadPool m_slow;                                     ///< One thread, and nobody does.
};

} // namespace hub
