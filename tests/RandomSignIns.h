/**
 * @file RandomSignIns.h
 * @brief Plays random sequences against ProfileKeeper, with an Edge as it was measured, and watches over what must always hold.
 *
 * A sequence is a list of steps, and nothing else is random: what Edge, Windows and a virus scanner do are steps as well.
 * So one that fails can be cut down, and what is left says why.
 *
 * WHAT MUST HOLD
 *  - Whoever is handed a page gets the lasting cookies. It cannot be helped only when somebody took the file between our look
 *    and Edge, and
 *      = Edge has not confirmed our cookie in this profile yet, or not again since every try failed,
 *      = or it does not say within KnockMs whether the cookie is there, nor before somebody has the page,
 *      = or it did not get at the file MaxTries + 1 times in a row and for 3 s, or for RetryUntilMs, and nobody else has it now.
 *    If somebody else does have it, there is no page at all.
 *  - And the session cookies as they were when the last page closed. Fewer only when Edge took longer than ReadMs to hand them
 *    out or than RestoreMs to take them back, or refused to. After the end of the browser it is those of the last copy, and
 *    after the end of the program none. As long as two browsers have one profile, which only happens when GateMs are over, no
 *    page is the last one and nobody can tell.
 *  - Every page of a profile has the same session, also when Edge drops it while some of them stay open: at once, or LookAgainMs
 *    and a few answers later. It cannot be helped only when Edge was slow or refused something, or when a site has changed its
 *    cookies between the page that went, or was asked for, and that moment.
 *  - No page is asked for while somebody has the file, before GateMs or RetryUntilMs are over. Nobody looks at the file while
 *    Edge may open it.
 *  - Every wish is answered once, or cancelled. It waits RetryUntilMs and a pause for the file and for answers, KnockMs and
 *    RestoreMs for the last ones, and IdleMs for nothing at most. How long Edge takes to make a page is up to Edge. What the profile
 *    was made of gets one more try, and so another pause and KnockMs.
 *  - What Edge is given time for does not run out while the computer sleeps.
 *  - No page is closed that an app has, none goes before its successor is there, and none stays open that nobody has.
 *  - Nothing comes back that was erased or forgotten. Only a forgotten session, when RetryUntilMs are over: then it is more
 *    important that a page opens at all.
 *  - What was signed in SignedInMs ago outlasts the end of the browser.
 *  - With a store that encrypts the profiles, whatever comes to an end in the middle:
 *      = a page finds the sign-in that the last one has left. It cannot be helped only when the files have broken since, and there is
 *        nothing any more that they were made of, or Edge has not said that our cookie is gone.
 *      = The store and Edge never have a profile at the same time, and whoever waits for one that is being put away gets it at once.
 *      = What a profile was made of goes only when Edge has shown our cookie in it, and never takes the place of one that was good.
 *      = In the end every profile that nobody uses is encrypted.
 */
#pragma once

#include "engine/common/ProfileKeeper.h"
#include "vault/ProfileStore.h"

#include <QFile>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace play
{

using namespace Qt::StringLiterals;
using namespace hub;

/** `who` is an app, except where a profile or a browser is named. `ms` is what the step is about. */
enum class Does
{
    // The apps.
    Open,           ///< In the browser of the day.
    OpenElsewhere,  ///< In the other browser process.
    Leave,          ///< Closes its page, or no longer wants one.
    Crash,          ///< The page's own process ends.
    SignIn,         ///< New lasting and session cookies.
    LeaveSignIn,    ///< The page has left the sign-in page.
    ChangeSession,  ///< Of a profile. Its page may be one that is being closed.
    Forget,         ///< Of a profile.
    Erase,          ///< Of a profile. Takes Edge `ms`.
    WriteAll,
    MoveToNewEdge,  ///< Edge was updated: every page closes, and the next ones open in another browser.
    Restart,        ///< Of the program. `who`: 1 if every profile is encrypted before it ends.
    Kill,           ///< Of the program, and Edge with it.
    // Edge, Windows and whatever else runs there.
    BrowserEnds,    ///< `who`: 0 is the browser of the day. We hear of it after `ms`.
    Standby,        ///< `who`: 0 if our timers run out meanwhile, 1 if they stand still.
    PagesTake,      ///< From asking to having. -1: for ever.
    NextPageFails,  ///< `who`: 1 if Edge says so while it is being asked.
    AnswersTake,    ///< -1: for ever.
    AnswersAre,     ///< `who`: 0 as they should be, 1 a refusal, 2 a refusal while Edge is being asked.
    FileIsFree,     ///< `ms` after the last page.
    FileIsOpened,   ///< `ms` after the page is there. -1: as soon as it was asked for.
    ComingPagesHold, ///< `who`: 1 if a page that is being made keeps the profile open.
    StoresHeal,     ///< `who`: 1 if a store without the file gets it a second after it is free.
    ScannerReads,   ///< The file of a profile, for `ms`.
    ScannerIsFirst, ///< It gets there between our look and Edge, and stays for `ms`. Of a profile.
    MarksAreRefused, ///< `who`: 1 if Edge keeps none from now on, such as by a rule of the company.
    MarkIsLost,     ///< Of a profile.
    FileIsBarred,   ///< `who`: 1 if we have no rights to the file and cannot see whether it is free.
    SharedPagesDrop, ///< The session, `ms` after a page beside others has closed (`who`: 1) or was made (2), or never (0).
    // The store. There is one if any of these is among the steps.
    StoreTakes,     ///< For everything that it is asked for.
    StoreIs,        ///< `who`: 0 as it should be, 1 without room, 2 kept from the files by somebody, 3 failing, 4 slow with large profiles.
    ProfileBreaks,  ///< Of a profile that nobody has. Its files are there, and Edge finds nothing in them.
    StoreComes,     ///< There was none until now: the user turns the encryption on.
    EntriesAreLost, ///< At the next start nobody knows any more which profiles have our cookie.
    Count
};

struct Step
{
    Does does = Does::Open;
    int who = 0;
    int ms = 0;
    int pause = 0;                                          ///< Milliseconds until the next one.

    bool operator==(const Step&) const = default;
};

struct Fault
{
    QString rule;                                           ///< The same for every sequence that breaks it.
    QString details;
};

inline QString nameOf(Does does)
{
    static constexpr std::array Names {
        "Open", "OpenElsewhere", "Leave", "Crash", "SignIn", "LeaveSignIn", "ChangeSession", "Forget", "Erase", "WriteAll", "MoveToNewEdge",
        "Restart", "Kill", "BrowserEnds", "Standby", "PagesTake", "NextPageFails", "AnswersTake", "AnswersAre", "FileIsFree", "FileIsOpened",
        "ComingPagesHold", "StoresHeal", "ScannerReads", "ScannerIsFirst", "MarksAreRefused", "MarkIsLost", "FileIsBarred", "SharedPagesDrop",
        "StoreTakes", "StoreIs", "ProfileBreaks", "StoreComes", "EntriesAreLost" };
    static_assert(Names.size() == static_cast<std::size_t>(Does::Count));
    return QString::fromLatin1(Names.at(static_cast<std::size_t>(does)));
}

/** As it can be put into a test. */
inline QString describe(const std::vector<Step>& steps)
{
    QStringList lines;
    for (const Step& step : steps) { lines.append(u"{ Does::%1, %2, %3, %4 }"_s.arg(nameOf(step.does)).arg(step.who).arg(step.ms).arg(step.pause)); }
    return lines.join(u",\n"_s);
}

class Play
{
public:
    Play(const QString& marksFile, bool hasStore) : m_marksFile(marksFile), m_hasStore(hasStore)
    {
        QFile::remove(m_marksFile);
        m_profiles.at(0).name = u"mail"_s;
        m_profiles.at(1).name = u"chat"_s;
        // One is signed in since before there were marks, the other one is new.
        m_profiles.at(0).exists = true;
        m_profiles.at(0).lasting = m_profiles.at(0).left = ++m_serial;
        for (std::size_t i = 0; i < m_apps.size(); ++i)
        {
            m_apps.at(i).index = static_cast<int>(i);
            m_apps.at(i).profile = i < Apps ? (i < 3 ? 0 : 1) : static_cast<int>(i - Apps);
            m_apps.at(i).isEraser = i >= Apps;
        }
        start();
    }
    ~Play()
    {
        m_isEnding = true;
        m_keeper.reset();
        // They hold each other.
        m_edge.clear();
        for (Profile& profile : m_profiles) { profile.requests.clear(); profile.lives.clear(); }
    }
    Play(const Play&) = delete;
    Play& operator=(const Play&) = delete;

    std::optional<Fault> run(const std::vector<Step>& steps)
    {
        for (const Step& step : steps)
        {
            act(step);
            pass(step.pause);
            checkPages();
            if (m_fault) { return m_fault; }
        }
        finish();
        return m_fault;
    }

    /** So that nobody takes a sequence in which nothing happens for a good one. */
    struct Tally
    {
        int served = 0;                                     ///< Pages that apps got, without those beside another one.
        int restored = 0;                                   ///< Those that got session cookies back.
        int missed = 0;                                     ///< Pages that Edge made without the file, and that nobody got.
        int helpless = 0;                                   ///< Those that somebody got, because it could not be helped.
        int dropped = 0;                                    ///< Sessions that Edge dropped while a page went on, without those that nobody could keep.
        int encrypted = 0;                                  ///< Profiles.
        int gotBack = 0;                                    ///< Those of them that somebody woke.
        int wentBack = 0;                                   ///< To what they were made of.
    };
    const Tally& tally() const { return m_tally; }

    static constexpr int Apps = 5;

private:
    using Task = ProfileStore::Task;
    using Outcome = StoreResult::Outcome;
    enum class Failure { None, Late, AtOnce };
    enum class Drops { Never, WhenOneCloses, WhenOneIsMade };
    using Session = std::map<char, int>;                    ///< Names and values. Every value is given only once.
    struct Page;
    struct Life;

    /** A page that Edge was asked for. */
    struct Request
    {
        int app = 0;
        int turn = 0;
        int browser = 0;
        qint64 askedAt = 0;                                 ///< Without the time in standby, as everywhere here.
        int answersTook = 0;                                ///< At that moment, so also what was read just before it.
        bool holds = false;                                 ///< Its life goes on until it is there.
        qint64 leftAt = -1;                                 ///< Since when nobody waits for it any more,
        bool isGivenUp = false;                             ///< and so does ProfileKeeper. It may still come.
        bool isReplaced = false;                            ///< An earlier one has come after all.
        std::shared_ptr<Life> life;
        ProfileKeeper::Created created;
    };

    /** What the store is doing with a profile. */
    struct Job
    {
        Task task = Task::GetBack;
        ProfileStore::Answer answer;
        bool moves = false;                                 ///< The folder.
        bool isDecided = false;                             ///< It only has to answer.
        bool isStopped = false;
        bool isOver = false;
    };
    struct Files
    {
        int lasting = 0;
        bool isMarked = false;
    };

    struct Profile
    {
        QString name;
        // On the disk.
        bool exists = false;
        int lasting = 0;                                    ///< The last sign-in.
        bool isMarked = false;
        bool isBroken = false;
        std::optional<Files> sealed;                        ///< Encrypted.
        std::optional<Files> madeOf;                        ///< What the folder was made of.
        bool hasGoneBack = false;                           ///< One that did not work is kept, and that happens only once.
        bool isDoubtful = false;                            ///< It has gone back, and Edge has never shown our cookie in it since.
        // With the store.
        std::shared_ptr<Job> job;
        int left = 0;                                       ///< The sign-in that the next page has to find.
        bool mayBeEmpty = false;                            ///< The user wanted that, and it may not have worked.
        bool isProven = false;                              ///< Edge has shown our cookie since it came back,
        bool isConfirmed = false;                           ///< or a new one,
        bool isBelieved = false;                            ///< which may be in its memory only.
        bool isGivenUp = false;                             ///< Every try was without it since it came back.
        bool isRefused = false;                             ///< The store could not do what somebody waited for,
        bool isKeptBusy = false;                            ///< because somebody had a file of a broken one.
        bool mustGoBack = false;                            ///< It was asked for, and has not happened yet.
        bool staysClear = false;                            ///< It could not be put away, and nobody has used it since.
        qint64 unstopped = 0;                               ///< How long somebody has waited while it was being put away,
        qint64 goingBack = 0;                               ///< and between two tries to go back.
        const Life* holder = nullptr;                       ///< Who has the file.
        qint64 heldUntil = 0;                               ///< By nobody we know.
        int scannerIsFirst = -1;
        // In Edge.
        std::vector<std::shared_ptr<Life>> lives;
        std::vector<std::shared_ptr<Request>> requests;
        // What is expected.
        bool isMarkKnown = false;                           ///< Edge has confirmed it.
        bool wasMarkKnown = false;                          ///< Until the last try.
        bool mayBeExpected = false;                         ///< Perhaps it is expected all the same.
        bool wasUnheard = false;                            ///< The last page went because Edge did not say whether it is there.
        int misses = 0;                                     ///< Pages in a row without it,
        qint64 missedSince = 0;                             ///< and the first of them.
        Session kept;
        Session signedInSince;                              ///< After it was forgotten, in a page that went on. It may be kept, too.
        bool mayHaveNone = false;                           ///< Edge did not hand them out in time.
        bool isMixed = false;                               ///< Two browsers had it at once, so no page was the last one.
        bool isUnclear = false;                             ///< It could not be helped that some were lost.
        int forgotten = 0;                                  ///< Every session cookie up to this one.
        int erased = 0;                                     ///< Every sign-in up to this one.
        bool isSeenHeld = false;                            ///< At the last look.
        bool mayBeRefused = false;                          ///< Somebody had the file when Edge was last asked for a page.
        // How long somebody has waited since the last one was served, by reason.
        qint64 gate = 0;                                    ///< Since Edge was last asked.
        qint64 waited = 0;                                  ///< At the gate and for answers in all, also by somebody who has gone.
        qint64 held = 0;
        qint64 asking = 0;
        qint64 idle = 0;
        bool wasLate = false;                               ///< There was no time left for another try when somebody was last served.
    };

    /** Of a profile in one browser process, from its first page to its last. */
    struct Life
    {
        int profile = 0;
        int browser = 0;
        int pages = 0;                                      ///< With those on their way.
        bool isOver = false;
        bool hasTried = false;                              ///< To open the file.
        bool hasFile = false;
        int lasting = 0;
        bool isMarked = false;
        Session session;
        bool hasOurs = false;                               ///< The session cookie of ProfileKeeper.
        int oursComing = 0;                                 ///< How often it is being set, and nothing with it.
        Session meant;                                      ///< The session as the sites have left it.
        Session given;                                      ///< What was kept for its first page.
        qint64 changedAt = -1;                              ///< When they last did something about it.
        int drops = 0;
        bool isUnclear = false;                             ///< Edge dropped it and nobody could help it.
        bool isSlow = false;                                ///< Edge took too long over an answer, or refused one.
        bool isUsed = false;                                ///< An app has got a page of it.
        bool isHelpless = false;                            ///< It could not be helped if that is without the file,
        int misses = 0;                                     ///< and so were these before it.
        qint64 readAt = -1;                                 ///< When its cookies were asked for, by a page that nobody has.
        int readings = 0;
        bool wasRead = false;
        std::optional<Session> known;                       ///< The last ones that were handed out, also while an app has a page.
        bool isForgotten = false;
        bool isSeenHeld = false;                            ///< Somebody had the file right before Edge was asked,
        bool mayBeUnmarked = false;                         ///< or nobody could tell.
        bool isErased = false;                              ///< Its first page was for that,
        bool isErasedOnly = false;                          ///< and so was every other one.
        bool isMarkKnown = false;                           ///< Edge has confirmed it, now or in an earlier life.
        bool isLess = false;                                ///< There was not the sign-in that the last page has left.
        bool isUnreadable = false;                          ///< Edge had nothing to say.
        qint64 usedAt = -1;                                 ///< Since when an app has a page of it.
        bool maySayNo = false;                              ///< Edge was too slow or refused something, so the mark may be unknown.
        qint64 leftAt = -1;                                 ///< When a page of it has left the sign-in page,
        int left = 0;                                       ///< and with what.
        bool isAskedToWrite = false;                        ///< Since then, and it has not done it yet.
    };

    struct Page final : KeptPage, std::enable_shared_from_this<Page>
    {
        Page(Play& in, std::shared_ptr<Life> of) : play(in), life(std::move(of)) { play.m_pages.insert(this); }
        ~Page() override
        {
            Page::close();
            play.m_pages.erase(this);
        }

        void findMark(std::function<void(std::optional<bool>)> answer) override { play.findMark(*this, std::move(answer)); }
        void setMark() override
        {
            wasMarked = true;
            life->isMarked = !play.m_refusesMarks;
            life->maySayNo = life->maySayNo || play.m_refusesMarks;
        }
        void devTools(const char16_t* method, const SecretText& parameters, Answer answer) override
        {
            play.devTools(*this, method, parameters, std::move(answer));
        }
        void refuseAll() override { refuses = true; }
        void close() override
        {
            if (std::exchange(isClosed, true)) { return; }
            play.checkClose(*this);
            // Not inside a call from Edge.
            if (play.m_insideEdge > 0) { play.m_edge.emplace(play.m_now, [&in = play, of = life] { in.leave(of); }); }
            else { play.leave(life); }
        }

        Play& play;
        const std::shared_ptr<Life> life;
        int app = -1;                                       ///< Who has it.
        bool wasUsed = false;
        bool hasErased = false;
        bool refuses = false;
        bool isClosed = false;
        qint64 knockedAt = -1;                              ///< When it was first asked for the mark.
        bool isMarkKnown = false;                           ///< When it came.
        bool wasMarked = false;
        bool isNeverTold = false;                           ///< Whether it has the mark.
        bool wasTold = false;
        bool isUntold = false;                              ///< Edge had nothing to say about it, or not in time.
        bool isLastTry = false;                             ///< It has none, and nor had the ones before.
        bool mayGoBack = false;                             ///< There is something that the profile was made of,
        bool couldBeHelped = false;                         ///< when the page came.
        qint64 restoredAt = -1;
        bool isRefused = false;                             ///< What it was given back.
    };

    struct Store final : ProfileStore
    {
        explicit Store(Play& in) : play(in) {}
        void run(Task task, const QString& profile, Answer answer) override { play.store(task, profile, std::move(answer)); }
        void stop(const QString& profile) override { play.stopStore(profile); }
        bool canGoBack(const QString& profile) const override
        {
            const Profile& known = play.named(profile);
            return known.exists && known.madeOf;
        }
        QStringList inTheClear() const override
        {
            QStringList names;
            for (const Profile& profile : play.m_profiles) { if (profile.exists) { names.append(profile.name); } }
            return names;
        }
        void found(const QString&, const QString&) override {}
        void proved(const QString& profile) override { play.named(profile).hasGoneBack = false; }
        int putAwayAfterMs() const override { return PutAwayMs; }
        int settleAfterMs() const override { return SettleMs; }

        Play& play;
    };

    struct App
    {
        enum class State { Idle, Waiting, HasPage };

        int index = 0;
        int profile = 0;
        bool isEraser = false;
        int eraseMs = 0;
        State state = State::Idle;
        quint64 id = 0;
        int turn = 0;                                       ///< Names its wishes.
        int browser = 0;
        bool isSecondTry = false;
        bool hasAsked = false;                              ///< Edge, for a page of its own.
        Page* page = nullptr;
    };

    // ------------------------------------------------------------------------------------------------------- the program

    void start()
    {
        m_isEnding = false;
        if (std::exchange(m_losesEntries, false))
        {
            QFile::remove(m_marksFile);
            for (Profile& profile : m_profiles) { profile.isMarkKnown = profile.mayBeExpected = false; }
        }
        m_browser = ++m_browsers;
        m_otherBrowser = ++m_browsers;
        m_keeper = std::make_unique<ProfileKeeper>(ProfileKeeper::World {
            .now = [this] { return m_awake; },
            .after = [this](int ms, std::function<void()> then) { m_timers.emplace(m_now + ms, std::move(then)); },
            .look = [this](const QString& name) { return look(name); },
            .cipher = { [](void*, std::size_t) { return true; }, [](void*, std::size_t) { return true; } },
            .marksFile = m_marksFile,
            .store = m_hasStore ? &m_store : nullptr });
    }

    void restart(bool encrypts)
    {
        m_isEnding = true;
        ++m_programs;
        for (App& app : m_apps)
        {
            app.state = App::State::Idle;
            ++app.turn;
            if (app.page) { app.page->app = -1; }
            app.page = nullptr;
        }
        m_keeper.reset();
        m_timers.clear();
        m_writesPending.clear();
        for (Profile& profile : m_profiles)
        {
            // Edge has gone with it, and may take a while over that. What it was still to open never comes.
            profile.requests.clear();
            for (const auto& life : std::vector(profile.lives))
            {
                write(*life);
                life->hasTried = true;
                end(life, m_fileIsFree);
            }
            profile.kept.clear();
            profile.mayHaveNone = false;
            profile.misses = 0;
            served(profile);
            profile.job.reset();
            profile.isProven = profile.isConfirmed = profile.isBelieved = profile.isGivenUp = profile.staysClear = false;
            if (!encrypts || !m_hasStore || !profile.exists) { continue; }
            profile.heldUntil = m_now;                      // It waits for that.
            putAway(profile);
        }
        start();
    }

    static const void* address(int browser)
    {
        static const std::array<char, 1000> Browsers {};
        return &Browsers.at(static_cast<std::size_t>(browser));
    }

    void act(const Step& step)
    {
        App& app = m_apps.at(static_cast<std::size_t>(step.who) % Apps);
        const int side = step.who % static_cast<int>(m_profiles.size());
        Profile& profile = m_profiles.at(static_cast<std::size_t>(side));
        switch (step.does)
        {
        case Does::Open: open(app, m_browser); break;
        case Does::OpenElsewhere: open(app, m_otherBrowser); break;
        case Does::Leave: leave(app, ProfileKeeper::End::Closed); break;
        case Does::Crash: leave(app, ProfileKeeper::End::Crashed); break;
        case Does::SignIn:
            if (app.page && !app.page->life->isOver)
            {
                app.page->life->lasting = ++m_serial;
                change(*app.page->life, 'a', m_serial);
            }
            break;
        case Does::LeaveSignIn:
            if (app.page && !app.page->life->isOver)
            {
                app.page->life->leftAt = m_awake;
                app.page->life->left = app.page->life->lasting;
                app.page->life->isAskedToWrite = false;
                m_keeper->signInLeft(profileOf(app).name);
            }
            break;
        case Does::ChangeSession:
            for (const auto& life : profile.lives)
            {
                if (!life->isUsed || !hasPage(*life)) { continue; }
                if (step.ms % 3 == 0) { change(*life, 'b', 0); }
                else { change(*life, step.ms % 3 == 1 ? 'b' : 'c', ++m_serial); }
            }
            break;
        case Does::Forget: forget(side); break;
        case Does::Erase:
        {
            App& eraser = m_apps.at(static_cast<std::size_t>(Apps + side));
            if (eraser.state != App::State::Idle) { break; }
            profile.mayBeEmpty = true;
            forget(side);
            for (App& one : m_apps) { if (one.profile == side && !one.isEraser) { leave(one, ProfileKeeper::End::Closed); } }
            eraser.eraseMs = step.ms;
            open(eraser, m_browser);
            break;
        }
        case Does::WriteAll: writeAll(); break;
        case Does::MoveToNewEdge:
            for (App& one : m_apps) { if (one.browser == m_browser) { leave(one, ProfileKeeper::End::Closed); } }
            m_keeper->letCrashedGo();
            m_browser = ++m_browsers;
            break;
        case Does::Restart: restart(step.who % 2 == 1); break;
        case Does::Kill:
            for (int browser = 0; browser <= m_browsers; ++browser) { endBrowser(browser); }
            restart(false);
            break;
        case Does::BrowserEnds:
        {
            const int browser = step.who % 2 == 0 ? m_browser : m_otherBrowser;
            if (!endBrowser(browser)) { break; }
            // Every page of it says so.
            for (const int ms : { step.ms, step.ms + 3 }) { m_edge.emplace(m_now + ms, [this, browser] { browserHasEnded(browser); }); }
            break;
        }
        case Does::Standby: standby(step.ms, step.who % 2 == 0); break;
        case Does::PagesTake: m_pagesTake = step.ms; break;
        case Does::NextPageFails: m_nextPageFails = step.who % 2 == 0 ? Failure::Late : Failure::AtOnce; break;
        case Does::AnswersTake: m_answersTake = step.ms; break;
        case Does::AnswersAre: m_refuses = std::array { Failure::None, Failure::Late, Failure::AtOnce }.at(static_cast<std::size_t>(step.who) % 3); break;
        case Does::FileIsFree: m_fileIsFree = step.ms; break;
        case Does::FileIsOpened: m_fileIsOpened = step.ms; break;
        case Does::ComingPagesHold: m_comingPagesHold = step.who % 2 == 1; break;
        case Does::StoresHeal: m_storesHeal = step.who % 2 == 1; break;
        case Does::ScannerReads:
            if (profile.exists && !profile.holder) { profile.heldUntil = std::max(profile.heldUntil, m_now + step.ms); }
            break;
        case Does::ScannerIsFirst: profile.scannerIsFirst = step.ms; break;
        case Does::MarksAreRefused: m_refusesMarks = step.who % 2 == 1; break;
        case Does::MarkIsLost:
            profile.isMarked = false;
            for (const auto& life : profile.lives)
            {
                life->isMarked = false;
                life->maySayNo = true;
            }
            break;
        case Does::FileIsBarred: m_isBarred = step.who % 2 == 1; break;
        case Does::SharedPagesDrop:
            m_drops = std::array { Drops::Never, Drops::WhenOneCloses, Drops::WhenOneIsMade }.at(static_cast<std::size_t>(step.who) % 3);
            m_dropsAfter = step.ms;
            break;
        case Does::StoreTakes: m_storeTakes = step.ms; break;
        case Does::StoreIs:
            m_storeIs = std::array { Outcome::Done, Outcome::NoRoom, Outcome::NotNow, Outcome::Failed, Outcome::TooLarge }.at(static_cast<std::size_t>(step.who) % 5);
            break;
        case Does::ProfileBreaks:
            if (!m_hasStore || !profile.exists || profile.holder || !profile.lives.empty() || profile.job) { break; }
            profile.lasting = 0;
            profile.isMarked = false;
            profile.isBroken = true;
            if (!profile.madeOf) { profile.left = 0; }      // Nobody can help that.
            break;
        case Does::StoreComes:
            if (std::exchange(m_hasStore, true)) { break; }
            m_keeper->keepWith(m_store);
            break;
        case Does::EntriesAreLost: m_losesEntries = true; break;
        case Does::Count: break;
        }
    }

    // ---------------------------------------------------------------------------------------------------------- the apps

    Profile& profileOf(const App& app) { return m_profiles.at(static_cast<std::size_t>(app.profile)); }

    void open(App& app, int browser, bool isSecondTry = false)
    {
        if (app.state != App::State::Idle) { return; }
        app.state = App::State::Waiting;
        app.browser = browser;
        app.isSecondTry = isSecondTry;
        app.hasAsked = false;
        const int turn = ++app.turn;
        const bool wasInside = std::exchange(m_insideOpen, true);
        app.id = std::numeric_limits<quint64>::max();       // The last one, until it has a number.
        app.id = m_keeper->open({ .profile = profileOf(app).name, .browser = address(browser),
                                  .purpose = app.isEraser ? ProfileKeeper::Purpose::Erasing : ProfileKeeper::Purpose::Page,
                                  .create = [this, &app, turn](const ProfileKeeper::Created& created) { create(app, turn, created); },
                                  .opened = [this, &app, turn](long result, KeptPage* page) { opened(app, turn, result, static_cast<Page*>(page)); } });
        m_insideOpen = wasInside;
    }

    void leave(App& app, ProfileKeeper::End end)
    {
        if (app.state == App::State::Idle)
        {
            ++app.turn;                                     // It does not try again either.
            return;
        }
        const bool isWaiting = app.state == App::State::Waiting;
        Profile& profile = profileOf(app);
        app.state = App::State::Idle;
        ++app.turn;
        if (isWaiting)
        {
            if (!m_keeper->cancel(app.id)) { fault(u"a wish is unknown before it was answered"_s); }
            // Whoever waits behind it goes on waiting at the same gate.
            const auto [gate, waited] = std::pair(profile.gate, profile.waited);
            served(profile);
            profile.gate = gate;
            profile.waited = waited;
            return;
        }
        Page* const page = std::exchange(app.page, nullptr);
        page->app = -1;
        if (page->life->isOver) { profile.mayHaveNone = true; } // It is asked once more, and the browser has nothing to say.
        if (m_keeper->cancel(app.id)) { fault(u"a wish waits after it was answered"_s); }
        m_keeper->close(app.id, m_heardOf.contains(app.browser) ? ProfileKeeper::End::Lost : end);
    }

    void opened(App& app, int turn, long result, Page* page)
    {
        if (m_insideOpen) { fault(u"answered from inside open()"_s); }
        if (app.turn != turn || app.state != App::State::Waiting)
        {
            fault(u"a wish is answered twice, or after it was cancelled"_s);
            return;
        }
        Profile& profile = profileOf(app);
        app.state = App::State::Idle;
        served(profile);
        if (result == ProfileKeeper::NotBack)
        {
            if (!profile.isRefused) { fault(u"refused, and the store has done what it was asked for"_s); }
            if (!app.isEraser) { m_timers.emplace(m_now + RefusedMs, [this, &app, turn] { if (app.turn == turn) { open(app, m_browser); } }); }
            return;
        }
        if (result < 0 || !page)
        {
            const bool wasMissed = std::exchange(profile.misses, 0) > 0;
            if (result == ProfileKeeper::InUse)
            {
                const bool wasUnheard = std::exchange(profile.wasUnheard, false);
                if (!wasMissed && !wasUnheard && !m_wereMissed && !profile.isKeptBusy) { fault(u"refused without a try"_s); }
                if (!profile.mayBeRefused && !profile.isKeptBusy) { fault(u"refused, and nobody has the file"_s); }
                profile.isMarkKnown = profile.isMarkKnown || std::exchange(profile.wasMarkKnown, false); // Then it is still expected.
                // Everybody who waits hears it at once.
                m_wereMissed = true;
                m_timers.emplace(m_now, [this] { m_wereMissed = false; });
                m_timers.emplace(m_now + RefusedMs, [this, &app, turn] { if (app.turn == turn) { open(app, m_browser); } });
                return;
            }
            if (!app.hasAsked && !m_ended.contains(app.browser)) { fault(u"somebody hears of the failure of another one"_s); }
            // As the app does it: once more, with a new browser if there is one.
            if (!app.isEraser && !app.isSecondTry) { open(app, m_browser, true); }
            return;
        }
        if (page->isClosed || page->app >= 0) { fault(u"the page is closed, or somebody else has it"_s); return; }
        if (page->life->browser != app.browser) { fault(u"the page is in another browser"_s); return; }
        for (const auto& request : profile.requests) { request->isGivenUp = true; }
        profile.wasMarkKnown = false;
        app.state = App::State::HasPage;
        app.page = page;
        page->app = app.index;
        page->wasUsed = true;
        page->hasErased = app.isEraser;
        if (!page->life->isOver) { check(profile, *page, app.isEraser); }
        const bool isShared = std::exchange(page->life->isUsed, true);
        if (!isShared)
        {
            page->life->meant = page->life->session;
            page->life->usedAt = m_awake;
            page->life->isErased = page->life->isErasedOnly = app.isEraser;
        }
        profile.misses = 0;
        if (app.isEraser)
        {
            m_edge.emplace(m_now + app.eraseMs, [this, &app, page = page->weak_from_this(), current = app.turn] { erase(app, current, page.lock()); });
            return;
        }
        profile.staysClear = false;
        page->life->isErasedOnly = false;
        // Nobody has told yet that its browser has ended.
        if (isShared && page->life->isOver) { return; }
        if (!isShared) { page->life->given = profile.kept; }
        profile.kept.clear();
        profile.mayHaveNone = false;
    }

    void forget(int side)
    {
        Profile& profile = m_profiles.at(static_cast<std::size_t>(side));
        profile.kept.clear();
        profile.mayHaveNone = false;
        profile.forgotten = m_serial;
        for (const auto& life : profile.lives)
        {
            life->isForgotten = life->isForgotten || life->isUsed || !life->session.empty();
            // What Edge had dropped at this moment is gone for good.
            if (life->isForgotten) { life->meant = life->session; }
        }
        m_keeper->forget(profile.name);
    }

    void erase(App& app, int turn, const std::shared_ptr<Page>& page)
    {
        if (app.turn != turn || app.state != App::State::HasPage) { return; }
        Profile& profile = profileOf(app);
        if (page && !page->life->isOver && !page->life->hasTried)
        {
            m_edge.emplace(m_now + 5, [this, &app, turn, page] { erase(app, turn, page); });
            return;
        }
        if (page && !page->life->isOver)
        {
            Life& life = *page->life;
            life.lasting = 0;
            life.isMarked = false;
            life.session.clear();
            life.meant.clear();
            life.hasOurs = false;
            life.leftAt = -1;
            if (life.hasFile)
            {
                write(life);
                // A browser that still makes a page from before may write what it has once more. Nobody can take that page back.
                const bool isAlone = std::ranges::all_of(profile.requests, [&life](const auto& one) { return !one->life || one->life.get() == &life; });
                if (isAlone) { profile.erased = m_serial; }
            }
            profile.isMarkKnown = false;
            m_keeper->emptied(profile.name);
        }
        leave(app, ProfileKeeper::End::Closed);
    }

    void writeAll()
    {
        const int number = ++m_writes;
        m_writesPending.insert(number);
        m_keeper->writeAll([this, number] { if (m_writesPending.erase(number) == 0) { fault(u"writeAll() ends twice"_s); } });
        checkWrite(number, m_awake + ProfileKeeper::WriteMs);
    }

    void checkWrite(int number, qint64 until)
    {
        m_timers.emplace(m_now + until - m_awake + 1, [this, number, until]
        {
            if (!m_writesPending.contains(number)) { return; }
            if (m_awake <= until) { checkWrite(number, until); }
            else { fault(u"writeAll() takes too long"_s); }
        });
    }

    // ------------------------------------------------------------------------------------------------------------- Edge

    /** Whether the app that it was asked for is still waiting. */
    bool isWanted(const Request& request) const
    {
        const App& app = m_apps.at(static_cast<std::size_t>(request.app));
        return app.turn == request.turn && app.state == App::State::Waiting;
    }

    static bool isHeld(const Profile& profile, qint64 now) { return profile.holder || now < profile.heldUntil; }

    Profile& named(const QString& name) { return name == m_profiles.at(0).name ? m_profiles.at(0) : m_profiles.at(1); }

    CookieFile look(const QString& name)
    {
        Profile& profile = named(name);
        for (const auto& life : profile.lives)
        {
            if (life->isOver ? !life->hasTried : hasPage(*life)) { fault(u"a look at the file while Edge may open it"_s); }
        }
        for (const auto& request : profile.requests)
        {
            request->isGivenUp = true;
            if (m_ended.contains(request->browser)) { continue; }
            if (m_awake - request->askedAt < ProfileKeeper::GiveUpMs) { fault(u"a look at the file while Edge may open it"_s, u"a page is on its way"_s); }
        }
        profile.isSeenHeld = !m_isBarred && profile.exists && isHeld(profile, m_now);
        if (m_isBarred) { return CookieFile::Unknown; }
        return !profile.exists ? CookieFile::Missing : isHeld(profile, m_now) ? CookieFile::Held : CookieFile::Free;
    }

    bool hasPage(const Life& life) const
    {
        return std::ranges::any_of(m_pages, [&life](const Page* page) { return page->life.get() == &life && !page->isClosed; });
    }
    /** Whether another app has a page of it. */
    bool hasApp(const Life& life, const Page& except) const
    {
        return std::ranges::any_of(m_pages, [&](const Page* page) { return page->life.get() == &life && page != &except && page->app >= 0; });
    }

    static std::shared_ptr<Life> livingIn(const Profile& profile, int browser)
    {
        const auto found = std::ranges::find_if(profile.lives, [&](const auto& life) { return !life->isOver && life->browser == browser; });
        return found == profile.lives.end() ? nullptr : *found;
    }

    std::shared_ptr<Life> begin(int profile, int browser, qint64 opensAt)
    {
        Profile& known = m_profiles.at(static_cast<std::size_t>(profile));
        const auto life = std::make_shared<Life>();
        life->profile = profile;
        life->browser = browser;
        known.lives.push_back(life);
        if (const int ms = std::exchange(known.scannerIsFirst, -1); ms >= 0 && known.exists && !known.holder) { known.heldUntil = std::max(known.heldUntil, opensAt + ms); }
        m_edge.emplace(opensAt, [this, life] { openFile(life); });
        return life;
    }

    void openFile(const std::shared_ptr<Life>& life)
    {
        Profile& profile = m_profiles.at(static_cast<std::size_t>(life->profile));
        const bool isFirst = !std::exchange(life->hasTried, true);
        const bool isLate = life->isOver;                   // Its last page has gone, but Edge has begun with it.
        if (isLate) { std::erase(profile.lives, life); }
        if (m_ended.contains(life->browser) || (isLate && !isFirst)) { return; }
        if (isHeld(profile, m_now))
        {
            if (isFirst && life->isUsed) { missed(*life); }
            if (m_storesHeal && !isLate) { m_edge.emplace(std::max(profile.heldUntil, m_now) + 1'000, [this, life] { openFile(life); }); }
            return;
        }
        if (profile.job && profile.job->moves) { fault(u"Edge opens a profile that is with the store"_s); }
        life->isLess = profile.lasting != profile.left;
        if (life->isLess && isFirst && life->isUsed) { less(*life); }
        profile.exists = true;
        if (isLate)
        {
            profile.heldUntil = m_now + m_fileIsFree;
            return;
        }
        life->hasFile = true;
        profile.holder = life.get();
        if (life->lasting == 0) { life->lasting = profile.lasting; }
        life->isMarked = life->isMarked || profile.isMarked;
    }

    void write(const Life& life)
    {
        if (!life.hasFile) { return; }
        Profile& profile = m_profiles.at(static_cast<std::size_t>(life.profile));
        profile.lasting = life.lasting;
        profile.isMarked = life.isMarked;
        // A broken one that never had our cookie looks as good as any with it, also when that page goes before it is confirmed.
        if (profile.isBroken && !profile.isMarkKnown && life.isMarked) { profile.left = profile.lasting; }
        if (!life.isUsed) { return; }                       // Nobody has signed in or out there.
        profile.left = life.lasting;
        profile.isBroken = profile.mayBeEmpty = false;
    }

    /** A site sets one, or deletes it. */
    void change(Life& life, char name, int value)
    {
        // Nobody knows which of the others it would have deleted, had they been there.
        life.isUnclear = life.isUnclear || life.session != life.meant;
        life.changedAt = m_awake;
        for (Session* const session : { &life.session, &life.meant })
        {
            if (value == 0) { session->erase(name); }
            else { (*session)[name] = value; }
        }
    }

    /** `since`: what the sites have changed after that, nobody could know. */
    void drop(const std::shared_ptr<Life>& life, qint64 since, int ms)
    {
        if (ms > 0)
        {
            m_edge.emplace(m_now + ms, [this, life, since] { drop(life, since, 0); });
            return;
        }
        if (life->isOver || !life->isUsed) { return; }
        life->session.clear();
        life->hasOurs = false;
        if (life->isForgotten) { life->meant.clear(); }
        // Also when a site has just deleted the last one: that may come back.
        // Edge does things in the order in which it was asked. Here a cookie is only set when the answer comes, and so after this.
        const bool isTooEarly = !life->hasTried || life->oursComing > 0;
        life->isUnclear = life->isUnclear || life->isSlow || isTooEarly || life->changedAt > since || isBesideAnother(*life);
        if (life->session == life->meant) { return; }
        m_tally.dropped += life->isUnclear ? 0 : 1;
        checkDropped(life, ++life->drops, m_awake + ProfileKeeper::LookAgainMs + DroppedMs);
    }

    /** Two browsers have the profile, or had it a moment ago, and ProfileKeeper keeps one session only. */
    bool isBesideAnother(const Life& life) const
    {
        const Profile& profile = m_profiles.at(static_cast<std::size_t>(life.profile));
        return profile.isMixed || std::ranges::any_of(profile.lives, [&life](const auto& other) { return other.get() != &life && !other->isOver; });
    }

    void checkDropped(const std::shared_ptr<Life>& life, int drop, qint64 until)
    {
        m_timers.emplace(m_now + until - m_awake + 1, [this, life, drop, until]
        {
            if (m_awake <= until)
            {
                checkDropped(life, drop, until);
                return;
            }
            const bool isInUse = std::ranges::any_of(m_pages, [&life](const Page* page) { return page->life == life && page->app >= 0; });
            if (life->isOver || !isInUse || life->drops != drop) { return; }
            if (life->isUnclear || life->isSlow || life->isForgotten || isBesideAnother(*life)) { return; }
            if (life->session != life->meant) { fault(u"a session that Edge has dropped is not put back"_s, differ(life->meant, life->session)); }
        });
    }

    static QString differ(const Session& expected, const Session& found)
    {
        const auto text = [](const Session& session)
        {
            QStringList parts;
            for (const auto& [name, value] : session) { parts.append(u"%1=%2"_s.arg(QChar::fromLatin1(name)).arg(value)); }
            return parts.join(u' ');
        };
        return u"There were \"%1\", and now there are \"%2\"."_s.arg(text(expected), text(found));
    }

    /** One page fewer. */
    void leave(const std::shared_ptr<Life>& life, bool wasMade = true)
    {
        if (--life->pages > 0 || life->isOver)
        {
            // Before somebody has the first page there is a second one only when Edge was too slow for the first.
            // The last reading may be two answers old, if Edge had dropped them once before.
            if (m_drops == Drops::WhenOneCloses && life->isUsed && wasMade) { drop(life, m_awake - 2 * std::max(m_answersTake, 0) - 1, m_dropsAfter); }
            return;
        }
        Profile& profile = m_profiles.at(static_cast<std::size_t>(life->profile));
        write(*life);
        end(life, m_fileIsFree);
        if (!life->isUsed) { return; }
        const bool mayBeMarked = life->hasFile && !life->maySayNo && !life->isErased && !life->mayBeUnmarked;
        if (mayBeMarked && m_awake - life->usedAt > MarkedMs && !life->isMarkKnown)
        {
            fault(u"our cookie is not kept"_s);
        }
        const bool wasSlow = !life->wasRead && life->readAt >= 0 && (life->isUnreadable || m_awake - life->readAt >= ProfileKeeper::ReadMs);
        profile.kept = life->isForgotten || life->isErasedOnly ? Session() : life->meant;
        profile.signedInSince = life->isForgotten ? life->session : Session();
        profile.mayHaveNone = wasSlow;
        profile.isUnclear = life->isUnclear || (life->session != life->meant && life->isSlow);
    }

    void end(const std::shared_ptr<Life>& life, int heldMs)
    {
        Profile& profile = m_profiles.at(static_cast<std::size_t>(life->profile));
        life->isOver = true;
        if (profile.holder == life.get())
        {
            profile.holder = nullptr;
            profile.heldUntil = std::max(profile.heldUntil, m_now + heldMs);
        }
        if (life->hasTried) { std::erase(profile.lives, life); }
    }

    void create(App& app, int turn, const ProfileKeeper::Created& created)
    {
        Profile& profile = profileOf(app);
        const auto living = livingIn(profile, app.browser);
        const bool isShared = static_cast<bool>(living);
        for (const auto& other : profile.requests)
        {
            other->isGivenUp = true;
            if (!m_ended.contains(other->browser) && !isShared && m_awake - other->askedAt < ProfileKeeper::GiveUpMs) { fault(u"two pages of a profile are on their way"_s); }
        }
        const bool isAskedBefore = std::ranges::any_of(profile.requests, [&](const auto& one) { return one->browser == app.browser; });
        const bool isInUse = isHeld(profile, m_now) || std::ranges::any_of(profile.lives, [this](const auto& life) { return hasPage(*life); });
        const bool mayAsk = profile.gate >= ProfileKeeper::GateMs - GateSlackMs || profile.waited >= ProfileKeeper::RetryUntilMs - GateSlackMs;
        const bool isUnheard = std::ranges::any_of(m_ended, [this](int browser) { return !m_heardOf.contains(browser); });
        profile.mayBeRefused = isInUse || isUnheard || !profile.requests.empty() || profile.scannerIsFirst >= 0;
        if (!isShared && !isAskedBefore && !m_ended.contains(app.browser) && !m_isBarred && isInUse && !mayAsk)
        {
            fault(u"a page is asked for while somebody has the file"_s, u"after %1 ms"_s.arg(profile.gate));
        }
        app.hasAsked = true;
        const auto request = std::make_shared<Request>();
        request->app = app.index;
        request->turn = turn;
        request->browser = app.browser;
        request->askedAt = m_awake;
        request->answersTook = m_answersTake;
        request->created = created;
        profile.requests.push_back(request);
        profile.gate = 0;
        profile.isKeptBusy = false;
        const Failure failure = std::exchange(m_nextPageFails, Failure::None);
        if (failure == Failure::AtOnce || m_heardOf.contains(app.browser))
        {
            made(app.profile, request, true);
            return;
        }
        if (m_pagesTake < 0) { return; }
        if (!m_ended.contains(app.browser))
        {
            request->life = isShared ? living : begin(app.profile, app.browser, m_fileIsOpened < 0 ? m_now + 1 : m_now + m_pagesTake + m_fileIsOpened);
            if (!isShared)
            {
                request->life->isSeenHeld = profile.isSeenHeld && !isAskedBefore;
                request->life->mayBeUnmarked = profile.mayBeRefused;
            }
            request->holds = !isShared || m_comingPagesHold;
            if (request->holds) { ++request->life->pages; }
        }
        m_edge.emplace(m_now + m_pagesTake, [this, request, fails = failure != Failure::None, side = app.profile]
        {
            const Inside inside(m_insideEdge);
            made(side, request, fails);
        });
    }

    void made(int side, const std::shared_ptr<Request>& request, bool fails)
    {
        Profile& profile = m_profiles.at(static_cast<std::size_t>(side));
        const auto place = std::ranges::find(profile.requests, request);
        if (place == profile.requests.end()) { return; }
        const auto next = profile.requests.erase(place);
        const auto asked = std::exchange(request->life, nullptr);
        auto life = asked;
        const auto created = std::exchange(request->created, nullptr);
        const bool isGone = m_ended.contains(request->browser);
        if (fails || isGone)
        {
            if (life && request->holds) { leave(life, false); }
            created(-5, nullptr);
            return;
        }
        std::for_each(next, profile.requests.end(), [&](const auto& later)
        {
            if (later->browser == request->browser) { later->isReplaced = true; }
        });
        if (life->isOver) { life = livingIn(profile, request->browser); }
        if (!life)
        {
            life = begin(side, request->browser, m_now + std::max(m_fileIsOpened, 0));
            life->mayBeUnmarked = true;                     // Nobody has looked right before.
        }
        if (life != asked || !request->holds) { ++life->pages; }
        // One that comes late, or in the place of a late one, is one more try without the pause before it.
        if (request->isReplaced || m_awake - request->askedAt >= ProfileKeeper::GiveUpMs)
        {
            profile.missedSince -= TriesTakeMs;
            life->mayBeUnmarked = true;                     // Whoever gets it did not look at the file for it.
        }
        if (m_drops == Drops::WhenOneIsMade && life->pages > 1)
        {
            // Answers do not overtake each other in Edge, and here they may. And what was read too long ago does not count.
            const qint64 since = m_awake - request->askedAt;
            const bool isKnown = since > 2 * std::max(m_answersTake, request->answersTook) && since + m_dropsAfter + SlowMs < ProfileKeeper::FreshMs - ProfileKeeper::LookAgainMs;
            drop(life, isKnown ? request->askedAt - 1 : std::numeric_limits<qint64>::min(), m_dropsAfter);
        }
        const auto page = std::make_shared<Page>(*this, life);
        page->isMarkKnown = profile.isMarkKnown;
        page->couldBeHelped = canBeHelped(profile);
        life->isMarkKnown = life->isMarkKnown || profile.isMarkKnown;
        created(0, page);
    }

    bool endBrowser(int browser)
    {
        if (!m_ended.insert(browser).second) { return false; }
        for (Profile& profile : m_profiles)
        {
            for (const auto& life : std::vector(profile.lives))
            {
                if (life->browser != browser || life->isOver) { continue; }
                const bool isLate = life->leftAt >= 0 && m_awake - life->leftAt > ProfileKeeper::SignedInMs + WriteSlackMs;
                if (isLate && life->hasFile && hasPage(*life) && !life->isAskedToWrite && profile.lasting < life->left)
                {
                    fault(u"a sign-in was not written in time"_s);
                }
                life->hasTried = true;
                end(life, 30);
                if (!life->isUsed) { continue; }
                // Those of a page that was closing anyway may be known already.
                const bool isInUse = std::ranges::any_of(m_pages, [&life](const Page* page) { return page->life == life && page->app >= 0; });
                // What a page has got back is not dropped at once.
                const Session given = m_awake - life->usedAt <= ProfileKeeper::FreshMs + SlowMs ? life->given : Session();
                profile.kept = life->isForgotten || life->isErasedOnly ? Session() : life->known.value_or(given);
                profile.mayHaveNone = !isInUse || !life->known;
                profile.isUnclear = life->isUnclear || (life->session != life->meant && life->isSlow);
            }
        }
        return true;
    }

    void browserHasEnded(int browser)
    {
        m_heardOf.insert(browser);
        if (m_browser == browser) { m_browser = ++m_browsers; }
        if (m_otherBrowser == browser) { m_otherBrowser = ++m_browsers; }
        const Inside inside(m_insideEdge);
        m_keeper->lost(address(browser));
    }

    /** `then` runs when Edge has done what it was asked for, or has refused to. */
    void ask(const Page& page, std::function<void()> then)
    {
        page.life->isSlow = page.life->isSlow || m_answersTake < 0 || m_answersTake > SlowMs || m_refuses != Failure::None;
        page.life->maySayNo = page.life->maySayNo || m_answersTake < 0 || m_answersTake > MarkedMs / 4 || m_refuses != Failure::None;
        // It has no more to say when its process has gone, and says so at once.
        if (page.life->isOver || m_refuses == Failure::AtOnce)
        {
            const Failure before = std::exchange(m_refuses, Failure::AtOnce);
            then();
            m_refuses = before;
            return;
        }
        if (m_answersTake >= 0) { answerLater(page.weak_from_this(), m_answersTake, std::move(then)); }
    }

    void answerLater(const std::weak_ptr<const Page>& page, int ms, std::function<void()> then)
    {
        m_edge.emplace(m_now + ms, [this, page, then = std::move(then)]
        {
            const auto held = page.lock();
            if (!held || held->isClosed || held->life->isOver) { return; }
            if (!held->life->hasTried)
            {
                answerLater(page, 5, then);                 // Before it has tried to open the file, Edge has nothing to say.
                return;
            }
            held->life->isSlow = held->life->isSlow || m_refuses != Failure::None;
            const Inside inside(m_insideEdge);
            then();
        });
    }

    void findMark(Page& page, std::function<void(std::optional<bool>)> answer)
    {
        const bool isKnock = page.knockedAt < 0;
        if (isKnock)
        {
            page.knockedAt = m_awake;
            page.isNeverTold = m_answersTake < 0;
        }
        ask(page, [this, &page, isKnock, answer = std::move(answer)]
        {
            page.life->maySayNo = page.life->maySayNo || m_refuses != Failure::None;
            const std::optional<bool> found = m_refuses != Failure::None ? std::nullopt : std::optional(page.life->isMarked);
            if (isKnock)
            {
                Profile& profile = m_profiles.at(static_cast<std::size_t>(page.life->profile));
                page.wasTold = found.has_value();
                page.isUntold = !found.has_value();
                if (found == false && ++profile.misses == 1) { profile.missedSince = m_now; }
                const bool wasEnough = profile.misses > ProfileKeeper::MaxTries && m_now - profile.missedSince >= TriesTakeMs;
                page.isLastTry = found == false && (wasEnough || profile.waited >= ProfileKeeper::RetryUntilMs - GateSlackMs);
                profile.isGivenUp = profile.isGivenUp || page.isLastTry;
                page.mayGoBack = canBeHelped(profile);
                if (page.isLastTry && !page.life->isSeenHeld)
                {
                    // It is not expected again before it is confirmed, unless nobody took this page.
                    profile.wasMarkKnown = profile.isMarkKnown;
                    profile.isMarkKnown = page.life->isMarkKnown = false;
                    profile.mayBeExpected = true;
                }
                // Then it may be known all the time, and nobody has to confirm it again.
                if (found == true && profile.mayBeExpected) { page.life->maySayNo = true; }
            }
            if (found == true)
            {
                Profile& profile = m_profiles.at(static_cast<std::size_t>(page.life->profile));
                profile.isDoubtful = false;
                if (!page.life->hasFile) { profile.isBelieved = true; }
                else if (!page.wasMarked && !page.wasUsed) { profile.isProven = true; } // Later nobody listens any more.
            }
            const bool wasConfirming = std::exchange(m_isConfirming, found == true);
            answer(found);
            m_isConfirming = wasConfirming;
        });
    }

    void devTools(Page& page, std::u16string_view method, const SecretText& parameters, KeptPage::Answer answer)
    {
        const auto life = page.life;
        if (method == u"Network.getCookies")
        {
            ask(page, [this, life, answer = std::move(answer)]
            {
                if (m_refuses != Failure::None) { answer(false, {}); }
                else { answer(true, life->hasOurs ? u"{\"cookies\":[" + std::u16string(Ours) + u"]}" : u"{\"cookies\":[]}"); }
            });
            return;
        }
        if (method == u"Network.getAllCookies")
        {
            const bool isLast = page.wasUsed && page.app < 0;
            if (isLast)
            {
                ++life->readings;
                life->readAt = m_awake;
                life->wasRead = false;
                life->isUnreadable = false;
            }
            ask(page, [this, life, reading = isLast ? life->readings : -1, answer = std::move(answer)]
            {
                if (life->readings == reading) { (m_refuses != Failure::None ? life->isUnreadable : life->wasRead) = true; }
                if (m_refuses == Failure::None && !life->isOver) { life->known = life->meant; }
                answer(m_refuses == Failure::None, m_refuses == Failure::None ? cookiesOf(*life) : std::u16string());
            });
            return;
        }
        if (method == u"Storage.clearDataForOrigin")
        {
            const bool confirms = m_isConfirming;
            life->isAskedToWrite = true;
            ask(page, [this, life, confirms, answer = std::move(answer)]
            {
                if (m_refuses != Failure::None)
                {
                    life->maySayNo = true;
                    answer(false, {});
                    return;
                }
                write(*life);
                life->isAskedToWrite = false;
                if (confirms)
                {
                    Profile& profile = m_profiles.at(static_cast<std::size_t>(life->profile));
                    // Without it nobody could notice, and now it looks as good as any.
                    if (profile.isBroken && !profile.isMarkKnown && life->hasFile) { profile.left = profile.lasting; }
                    profile.isMarkKnown = life->isMarkKnown = true;
                    profile.isConfirmed = profile.isConfirmed || life->hasFile;
                    profile.mayBeExpected = false;
                }
                answer(true, u"{}");
            });
            return;
        }
        const bool isSet = method == u"Network.setCookies";
        // Ours alone is no part of the session.
        const bool isOurs = isSet && parameters.starts_with(u"{\"cookies\":[{\"name\":\"here\"");
        if (isSet && !isOurs && page.restoredAt < 0) { page.restoredAt = m_awake; }
        if (isSet && !isOurs && life->isUsed && life->isForgotten) { fault(u"a forgotten session is put back"_s); }
        if (!isSet && method != u"Network.deleteCookies") { fault(u"Edge knows no "_s + QString::fromUtf16(method.data(), qsizetype(method.size()))); }
        // What a new life is given may arrive only after somebody has its page, and may be given twice then.
        const bool isNew = !life->isUsed || m_awake - life->usedAt <= ProfileKeeper::FreshMs + SlowMs;
        life->oursComing += isOurs ? 1 : 0;
        ask(page, [this, &page, life, isSet, isOurs, isNew, what = std::u16string(parameters), answer = std::move(answer)]
        {
            life->oursComing -= isOurs ? 1 : 0;
            const bool isWhole = life->session == life->meant;
            if (m_refuses != Failure::None)
            {
                page.isRefused = page.isRefused || !isOurs;
                answer(false, {});
                return;
            }
            constexpr std::u16string_view Name = u"\"name\":\"";
            constexpr std::u16string_view Value = u"\"value\":\"";
            constexpr std::u16string_view Our = u"here\"";
            for (std::size_t at = what.find(Name); at != std::u16string::npos; at = what.find(Name, at + 1))
            {
                if (what.compare(at + Name.size(), Our.size(), Our) == 0)
                {
                    life->hasOurs = true;
                    continue;
                }
                const char name = static_cast<char>(what.at(at + Name.size()));
                if (!isSet) { life->session.erase(name); continue; }
                int value = 0;
                for (std::size_t digit = what.find(Value, at) + Value.size(); what.at(digit) != u'"'; ++digit) { value = value * 10 + (what.at(digit) - u'0'); }
                life->session[name] = value;
            }
            if (isNew && isWhole) { life->meant = life->session; }
            answer(true, u"{}");
        });
    }

    /** One cookie that lasts is always there, also when the file was not opened. */
    static std::u16string cookiesOf(const Life& life)
    {
        QString text = u"{\"cookies\":[{\"name\":\"stray\",\"value\":\"1\",\"domain\":\"mail.example.com\",\"path\":\"/\",\"secure\":true,\"session\":false}"_s;
        for (const auto& [name, value] : life.session)
        {
            text += u",{\"name\":\"%1\",\"value\":\"%2\",\"domain\":\"mail.example.com\",\"path\":\"/\",\"secure\":true,\"session\":true}"_s
                        .arg(QChar::fromLatin1(name)).arg(value);
        }
        return text.toStdU16String() + (life.hasOurs ? u"," + std::u16string(Ours) : std::u16string()) + u"]}";
    }

    static constexpr std::u16string_view Ours =
        u"{\"name\":\"here\",\"value\":\"1\",\"domain\":\"here.comms-hub.invalid\",\"path\":\"/\",\"secure\":true,\"session\":true}";

    // --------------------------------------------------------------------------------------------------------- the store

    /** It has lost our cookie, and what it was made of has not. Only once until Edge has shown the cookie again. */
    static bool canBeHelped(const Profile& profile)
    {
        return profile.exists && !profile.isMarked && profile.madeOf && profile.madeOf->isMarked && !profile.hasGoneBack && !profile.isDoubtful;
    }

    /** Whether Edge has it, or may still open it. */
    bool isWithEdge(const Profile& profile) const
    {
        return std::ranges::any_of(profile.lives, [this](const auto& life) { return life->isOver ? !life->hasTried : hasPage(*life); })
            || std::ranges::any_of(profile.requests, [this](const auto& one) { return !m_ended.contains(one->browser) && one->life; });
    }

    void store(Task task, const QString& name, ProfileStore::Answer answer)
    {
        Profile& profile = named(name);
        if (profile.job) { fault(u"the store is asked for two things at once"_s); }
        const bool moves = task == Task::PutAway || task == Task::GoBack || (task == Task::GetBack && !profile.exists && (profile.sealed || profile.madeOf));
        if (moves && isWithEdge(profile)) { fault(u"the store gets a profile that Edge has"_s); }
        const auto job = std::make_shared<Job>();
        job->task = task;
        job->answer = std::move(answer);
        job->moves = moves;
        profile.job = job;
        // Between the two it can be killed.
        const int takes = task == Task::Settle ? std::min(m_storeTakes, 600) : m_storeTakes;
        m_edge.emplace(m_now + takes * 3 / 4, [this, takes, &profile, job, program = m_programs]
        {
            if (program != m_programs || job->isOver) { return; }
            job->isDecided = true;
            const Outcome outcome = decide(profile, job->task);
            m_edge.emplace(m_now + takes / 4, [this, &profile, job, program, outcome]
            {
                if (program == m_programs) { answerFrom(profile, *job, outcome); }
            });
        });
    }

    void stopStore(const QString& name)
    {
        Profile& profile = named(name);
        const auto job = profile.job;
        if (!job || job->task != Task::PutAway || std::exchange(job->isStopped, true) || job->isDecided) { return; }
        job->isOver = true;
        m_edge.emplace(m_now + std::min(m_storeTakes, 20), [this, &profile, job, program = m_programs]
        {
            if (program == m_programs) { answerFrom(profile, *job, Outcome::Stopped); }
        });
    }

    void answerFrom(Profile& profile, const Job& job, Outcome outcome)
    {
        profile.job.reset();
        const bool isDone = outcome == Outcome::Done;
        profile.isRefused = !isDone && (job.task == Task::GetBack || job.task == Task::Forget);
        // Edge deletes what is left of an erased one when it ends.
        profile.staysClear = job.task == Task::PutAway ? outcome == Outcome::TooLarge
                           : profile.staysClear || (job.task == Task::Forget && isDone);
        if (job.task == Task::GoBack) { profile.isKeptBusy = profile.mustGoBack = outcome == Outcome::NotNow; }
        else if (isDone && job.task != Task::GetBack) { profile.mustGoBack = false; }
        if (job.task == Task::GetBack && outcome == Outcome::Done) { profile.isGivenUp = false; }
        StoreResult result { outcome };
        result.hasOurs = job.task == Task::GetBack && isDone && profile.exists && profile.madeOf && profile.isMarked;
        profile.mayBeExpected = profile.mayBeExpected || result.hasOurs;
        const Inside inside(m_insideEdge);
        job.answer(result);
    }

    Outcome decide(Profile& profile, Task task)
    {
        const bool isBarred = m_storeIs == Outcome::NotNow;
        switch (task)
        {
        case Task::GetBack:
            if (profile.exists)
            {
                if (profile.sealed) { profile.madeOf = std::exchange(profile.sealed, std::nullopt); }
                return Outcome::Done;
            }
            if (!profile.sealed && !profile.madeOf) { return Outcome::Done; } // A new one.
            if (m_storeIs == Outcome::NoRoom || m_storeIs == Outcome::Failed || isBarred) { return isBarred ? Outcome::Failed : m_storeIs; }
            if (profile.sealed) { profile.madeOf = std::exchange(profile.sealed, std::nullopt); }
            profile.exists = true;
            profile.lasting = profile.madeOf->lasting;
            profile.isMarked = profile.madeOf->isMarked;
            profile.isProven = profile.isConfirmed = profile.isBelieved = false;
            ++m_tally.gotBack;
            return Outcome::Done;
        case Task::PutAway:
            if (!profile.exists) { return Outcome::Done; }
            if (isBarred || isHeld(profile, m_now)) { return Outcome::NotNow; }
            if (m_storeIs != Outcome::Done) { return m_storeIs; }
            putAway(profile);
            return Outcome::Done;
        case Task::Settle:
            if (!profile.isMarked) { return Outcome::Done; } // It looks into the file as well, and then nothing goes.
            if (!profile.isProven && !profile.isBelieved) { fault(u"what a profile was made of goes before that has proved good"_s); }
            profile.madeOf.reset();
            profile.hasGoneBack = false;
            return Outcome::Done;
        case Task::GoBack:
            if (!profile.isGivenUp) { fault(u"it goes back, though the profile is good"_s); }
            if (isBarred || isHeld(profile, m_now)) { return Outcome::NotNow; }
            if (!profile.madeOf || profile.hasGoneBack || profile.isMarked) { return Outcome::Failed; }
            if (m_storeIs == Outcome::Failed) { return Outcome::NotNow; } // There is something, so nobody gets a page until it works.
            profile.exists = profile.isMarked = profile.isBroken = false;
            profile.lasting = 0;
            profile.left = profile.madeOf->lasting;
            profile.hasGoneBack = profile.isDoubtful = true;
            ++profile.goingBack;
            ++m_tally.wentBack;
            return Outcome::Done;
        case Task::Forget:
            if (m_storeIs == Outcome::Failed && (profile.sealed || profile.madeOf)) { return Outcome::Failed; }
            if (!profile.exists && profile.sealed)
            {
                profile.left = 0;
                profile.erased = m_serial;
            }
            profile.sealed.reset();
            profile.madeOf.reset();
            profile.hasGoneBack = false;
            return Outcome::Done;
        }
        return Outcome::Failed;
    }

    void putAway(Profile& profile)
    {
        profile.sealed = Files { profile.lasting, profile.isMarked };
        profile.isDoubtful = profile.isDoubtful && !profile.isConfirmed;
        profile.left = profile.lasting;                     // If it was broken, that is so now.
        profile.madeOf.reset();
        profile.exists = profile.isMarked = profile.isBroken = profile.hasGoneBack = false;
        profile.isProven = profile.isConfirmed = profile.isBelieved = false;
        profile.lasting = 0;
        ++m_tally.encrypted;
    }

    // --------------------------------------------------------------------------------------------------------- the clock

    struct Inside
    {
        explicit Inside(int& depth) : m_depth(depth) { ++m_depth; }
        ~Inside() { --m_depth; }
        Inside(const Inside&) = delete;
        Inside& operator=(const Inside&) = delete;
        int& m_depth;
    };

    /** One event after the other. */
    void pass(qint64 ms)
    {
        const qint64 end = m_now + ms;
        while (!m_fault)
        {
            const bool isEdge = !m_edge.empty() && (m_timers.empty() || m_edge.begin()->first <= m_timers.begin()->first);
            auto& queue = isEdge ? m_edge : m_timers;
            if (queue.empty() || queue.begin()->first > end) { break; }
            const auto next = queue.extract(queue.begin());
            m_eventsNow = next.key() > m_now ? 0 : m_eventsNow + 1;
            if (m_eventsNow > 10'000) { fault(u"it goes round in circles"_s); }
            advance(next.key());
            next.mapped()();
        }
        advance(end);
    }

    void advance(qint64 to)
    {
        if (to <= m_now) { return; }
        for (Profile& profile : m_profiles) { wait(profile, to); }
        m_awake += to - m_now;
        m_now = to;
    }

    /** Edge sleeps as well, and nothing there goes on. Whether timers do is up to Windows. */
    void standby(qint64 ms, bool timersGoOn)
    {
        const auto postpone = [ms](auto& queue)
        {
            std::remove_reference_t<decltype(queue)> later;
            for (auto& [at, then] : queue) { later.emplace(at + ms, std::move(then)); }
            queue = std::move(later);
        };
        postpone(m_edge);
        if (!timersGoOn) { postpone(m_timers); }
        for (Profile& profile : m_profiles) { if (profile.heldUntil > m_now) { profile.heldUntil += ms; } }
        m_now += ms;
        for (Profile& profile : m_profiles)
        {
            // The pause that it slept over counts.
            profile.gate += std::min(ms, LongestPauseMs);
            profile.waited += std::min(ms, LongestPauseMs);
        }
    }

    // ------------------------------------------------------------------------------------------------- what must hold

    void fault(const QString& rule, const QString& details = {})
    {
        if (!m_fault) { m_fault = Fault { rule, u"%1 ms after the start. %2"_s.arg(m_now).arg(details) }; }
    }

    static void served(Profile& profile)
    {
        profile.gate = 0;
        profile.wasLate = std::exchange(profile.waited, 0) >= ProfileKeeper::RetryUntilMs - GateSlackMs;
        profile.held = 0;
        profile.asking = 0;
        profile.idle = 0;
        profile.unstopped = 0;
        profile.goingBack = 0;
    }

    /** Whom somebody in this profile waits for. */
    void wait(Profile& profile, qint64 to)
    {
        const int side = profile.name == m_profiles.at(0).name ? 0 : 1;
        const bool isWaiting = std::ranges::any_of(m_apps, [side](const App& app) { return app.profile == side && app.state == App::State::Waiting; });
        const bool isMaking = std::ranges::any_of(profile.requests, [](const auto& one) { return !one->isGivenUp && !one->isReplaced; });
        const bool isAsking = std::ranges::any_of(m_pages, [side](const Page* page)
        {
            return page->life->profile == side && !page->isClosed && !page->wasUsed && !page->refuses;
        });
        const App& eraser = m_apps.at(static_cast<std::size_t>(Apps + side));
        if (!isWaiting || (eraser.page && !eraser.page->life->isOver))
        {
            // A page that is on its way is for whoever comes next, and has waited before.
            const qint64 waited = !isWaiting && (isMaking || isAsking) ? profile.waited + (isMaking ? 0 : to - m_now) : 0;
            if (!isWaiting && !isMaking && !isAsking) { profile.misses = 0; }
            served(profile);
            profile.waited = waited;
            return;
        }
        const qint64 ms = to - m_now;
        if (m_hasStore && m_keeper->isWithStore(profile.name))
        {
            // How long the store takes is up to the store.
            if (!profile.job) { profile.goingBack += ms; }
            else if (profile.job->task == Task::PutAway && !profile.job->isStopped) { profile.unstopped += ms; }
            if (profile.goingBack > ProfileKeeper::GoBackMs + LongestPauseMs) { fault(u"an app waits too long for what the profile was made of"_s); }
            if (profile.unstopped > StopMs) { fault(u"an app waits while its profile is being put away"_s); }
            return;
        }
        if (isMaking)
        {
            profile.gate = 0;
            for (const auto& request : profile.requests)
            {
                if (request->isGivenUp || isWanted(*request)) { continue; }
                if (request->leftAt < 0) { request->leftAt = m_awake; }
                request->isGivenUp = m_awake - request->leftAt >= ProfileKeeper::GiveUpMs;
                // It may be given up by now.
                if (m_awake - request->askedAt >= ProfileKeeper::GiveUpMs) { profile.gate = profile.waited += ms; }
            }
        }
        else if (isAsking)
        {
            profile.gate = 0;
            profile.waited += ms;
            profile.asking += ms;
        }
        else
        {
            // It was asked for in the place of a late one that somebody has got since.
            const bool isComing = std::ranges::any_of(profile.requests, [this](const auto& one) { return m_awake - one->askedAt < ProfileKeeper::GiveUpMs; });
            if (isComing) { return; }
            profile.gate += ms;
            profile.waited += ms;
            const qint64 freeAt = profile.holder || !profile.lives.empty() ? to : std::clamp(profile.heldUntil, m_now, to);
            profile.held += freeAt - m_now;
            profile.idle += to - freeAt;
        }
        const auto details = [&profile]
        {
            return u"%1 ms for the file, %2 ms for answers, %3 ms for nothing"_s
                       .arg(profile.held).arg(profile.asking).arg(profile.idle);
        };
        // Every try pauses once more after going back, and a pause that somebody interrupts is not counted.
        const bool isAgain = profile.goingBack > 0;
        const qint64 file = ProfileKeeper::RetryUntilMs + (isAgain ? 2 : 1) * LongestPauseMs + GateSlackMs;
        const bool isTooLong = profile.held > file || profile.idle > IdleMs + (isAgain ? TriesTakeMs : 0)
                            || profile.held + profile.asking > file + (isAgain ? 2 : 1) * ProfileKeeper::KnockMs + ProfileKeeper::RestoreMs;
        if (isTooLong)
        {
            fault(u"an app waits too long"_s, details());
        }
    }

    void check(Profile& profile, const Page& page, bool isEraser)
    {
        Life& life = *page.life;
        const App& eraser = m_apps.at(static_cast<std::size_t>(Apps + life.profile));
        if (!isEraser && eraser.page && !eraser.page->life->isOver) { fault(u"a page opens beside one that erases"_s); }
        for (const Page* other : m_pages)
        {
            if (other != &page && other->life == page.life && !other->isClosed && other->app < 0) { fault(u"the old page is still there"_s); }
        }
        if (!life.isUsed)
        {
            const bool isLate = page.isNeverTold || (!page.wasTold && page.knockedAt >= 0 && m_awake - page.knockedAt >= ProfileKeeper::KnockMs);
            // Who knew that somebody has the file, and could not find our cookie, had to say so.
            life.isHelpless = !life.isSeenHeld && (!page.isMarkKnown || isLate || page.isUntold || page.isLastTry);
            life.misses = profile.misses;
            if (life.hasTried && !life.hasFile) { missed(life); }
            if (life.isLess && !isEraser) { less(life); }
            if (page.isLastTry && page.mayGoBack && life.hasFile && life.isLess) { fault(u"a profile is broken, and nobody takes what it was made of"_s); }
            // Nor may anybody get it without a question.
            const bool isEmptied = (profile.mustGoBack || (page.knockedAt < 0 && page.couldBeHelped)) && profile.madeOf && !isEraser && life.hasFile && life.isLess;
            if (isEmptied) { fault(u"an app gets an empty profile, and the one that works is still there"_s); }
            if (page.isLastTry && life.isSeenHeld) { fault(u"a page is handed out that is known to be signed out"_s); }
        }
        m_tally.served += life.isUsed ? 0 : 1;
        m_tally.restored += life.isUsed || life.session.empty() ? 0 : 1;
        if (isEraser) { return; }
        if (!life.isHelpless && !life.isUsed && !page.wasMarked && !life.isMarked) { fault(u"our cookie is not set"_s); }
        if (life.hasFile && life.lasting > 0 && life.lasting <= profile.erased) { fault(u"an erased sign-in comes back"_s); }
        const bool hasForgotten = std::ranges::any_of(life.session, [&profile](const auto& one) { return one.second <= profile.forgotten; });
        if (hasForgotten)
        {
            // Another app may have gone on with it all the time, or a page that is still being made. Nobody can take that one back.
            const bool isKept = std::ranges::any_of(profile.requests, [&life](const auto& one) { return one->holds && one->life.get() == &life; });
            if (!hasApp(life, page) && !isKept && !profile.wasLate) { fault(u"a forgotten session goes on"_s); }
            profile.forgotten = 0;
            return;
        }
        if (profile.wasLate) { profile.forgotten = 0; }     // Edge may also give it back only after this.
        const bool isMixed = std::ranges::any_of(profile.lives, [&](const auto& other) { return other.get() != &life && !other->isOver; });
        // Two browsers had a session of their own each. That stays so for as long as the pages of one of them go on.
        const bool goesOn = life.isUsed && profile.isMixed;
        const bool isUnclear = std::exchange(profile.isUnclear, false);
        const bool isStillToCome = m_dropsAfter > 0;        // It is looked after a little later.
        if (life.isUsed && !life.isUnclear && !life.isSlow && !isStillToCome && life.session != life.meant)
        {
            fault(u"a page does not have the session of the others"_s, differ(life.meant, life.session));
        }
        if (std::exchange(profile.isMixed, isMixed || goesOn) || isUnclear || life.isUsed || isMixed) { return; }
        if (life.session == profile.kept || (profile.mayHaveNone && life.session.empty())) { return; }
        if (life.session == profile.signedInSince) { return; }
        const bool isLess = std::ranges::includes(profile.kept, life.session);
        const bool wasSlow = page.restoredAt >= 0 && (page.isRefused || m_awake - page.restoredAt >= ProfileKeeper::RestoreMs);
        if (isLess && wasSlow) { return; }
        fault(isLess ? u"session cookies are lost"_s : u"session cookies come back that are out of date"_s, differ(profile.kept, life.session));
    }

    void checkClose(const Page& page)
    {
        Life& life = *page.life;
        if (page.app >= 0 && !m_isEnding) { fault(u"a page is closed that an app has"_s); }
        if (m_isEnding || life.isOver) { return; }
        life.maySayNo = life.maySayNo || !life.isMarkKnown; // A page that is closed answers no more.
        const bool isLate = !page.wasTold && page.knockedAt >= 0 && m_awake - page.knockedAt >= ProfileKeeper::KnockMs;
        m_profiles.at(static_cast<std::size_t>(life.profile)).wasUnheard = !page.wasUsed && (isLate || page.isUntold);
        if (!page.wasUsed && life.hasTried && !life.hasFile) { ++m_tally.missed; }
        const App* first = nullptr;                         // Of those who wait.
        for (const App& app : m_apps)
        {
            if (app.state == App::State::Waiting && app.profile == life.profile && (!first || app.id < first->id)) { first = &app; }
        }
        if (!first || first->browser != life.browser) { return; }
        const bool isExpected = page.isMarkKnown || m_profiles.at(static_cast<std::size_t>(life.profile)).mayBeExpected;
        const bool mayBeForgotten = life.isForgotten || page.restoredAt >= 0;
        if (!page.wasUsed && life.hasFile && page.wasTold && !isExpected && !mayBeForgotten && !life.isSeenHeld)
        {
            fault(u"a good page is thrown away for a cookie that nobody expects"_s);
        }
        if (page.wasUsed && !page.hasErased && !life.isForgotten && !hasPage(life)) { fault(u"the old page goes before the new one is there"_s); }
    }

    /** An app has a page without the lasting cookies. */
    void missed(const Life& life)
    {
        if (life.isHelpless) { ++m_tally.helpless; }
        else { fault(u"the lasting cookies are not there"_s, u"%1 pages in a row were without our cookie"_s.arg(life.misses)); }
    }

    /** It has the file, and not what the last page has left there. */
    void less(const Life& life)
    {
        Profile& profile = m_profiles.at(static_cast<std::size_t>(life.profile));
        if ((profile.isBroken && (life.isHelpless || profile.isGivenUp)) || (profile.mayBeEmpty && profile.lasting == 0))
        {
            ++m_tally.helpless;
            profile.left = profile.lasting;                 // Nor can anybody notice it later.
        }
        else { fault(u"a page does not find the last sign-in"_s, u"%1 instead of %2"_s.arg(profile.lasting).arg(profile.left)); }
    }

    void checkPages()
    {
        for (const Page* page : m_pages)
        {
            if (!page->isClosed && page->wasUsed && page->app < 0 && !page->refuses) { fault(u"a page that nobody has asks for something"_s); }
        }
    }

    /** Everything calms down, everybody is served, sleeps, and wakes once more. */
    void finish()
    {
        m_pagesTake = 100;
        m_answersTake = 5;
        m_refuses = Failure::None;
        m_nextPageFails = Failure::None;
        m_storeTakes = 60;
        m_storeIs = Outcome::Done;
        pass(90'000);
        for (App& app : m_apps)
        {
            // For a page that never comes. The app itself does not wait for ever either.
            const auto& requests = profileOf(app).requests;
            const bool isHopeless = std::ranges::any_of(requests, [this](const auto& one) { return isWanted(*one); });
            if (app.state == App::State::Waiting && isHopeless) { leave(app, ProfileKeeper::End::Closed); }
            // Nor do two browsers want the same profile for ever.
            if (app.browser != m_browser) { leave(app, ProfileKeeper::End::Closed); }
        }
        pass(m_hasStore ? 180'000 : 90'000);                // With a profile that is broken, and Edge slow in giving up its file.
        if (std::ranges::any_of(m_apps, [](const App& app) { return app.state == App::State::Waiting; })) { fault(u"a wish is never answered"_s); }
        for (App& app : m_apps) { leave(app, ProfileKeeper::End::Closed); }
        pass(ProfileKeeper::CrashedMs + 2 * ProfileKeeper::ReadMs);
        if (!m_fault && std::ranges::any_of(m_pages, [](const Page* page) { return !page->isClosed; })) { fault(u"a page stays open that nobody has"_s); }
        if (m_hasStore)
        {
            for (Profile& profile : m_profiles) { profile.heldUntil = std::min(profile.heldUntil, m_now); }
            pass(PutAwayMs + 60'000 + ProfileKeeper::PutAwayAgainMs);
            const auto isLeft = [](const Profile& one) { return one.exists && !one.staysClear && one.requests.empty(); };
            if (std::ranges::any_of(m_profiles, isLeft)) { fault(u"a profile is not encrypted"_s); }
        }
        for (const int app : { 0, Apps - 1 }) { open(m_apps.at(static_cast<std::size_t>(app)), m_browser); }
        pass(m_hasStore ? 120'000 : 60'000);
        if (std::ranges::any_of(m_apps, [](const App& app) { return app.state == App::State::Waiting; })) { fault(u"a wish is never answered"_s); }
    }

    static constexpr qint64 GateSlackMs = 300;              ///< Between two looks.
    static constexpr qint64 IdleMs = 6'000;                 ///< All pauses before new tries, and after pages that nobody used.
    static constexpr qint64 LongestPauseMs = 2'000;
    static constexpr qint64 TriesTakeMs = 3'000;            ///< With pauses, so that whoever has the file can finish.
    static constexpr int MarkedMs = 2'000;                  ///< Until our cookie is confirmed.
    static constexpr int WriteSlackMs = 500;
    static constexpr int SlowMs = 150;                      ///< Slower than that, ProfileKeeper may give up.
    static constexpr int DroppedMs = 2'000;                 ///< For the answers until a session is back that Edge has dropped.
    static constexpr int RefusedMs = 30'000;                ///< Until an app tries again by itself.
    static constexpr int PutAwayMs = 3'000;                 ///< Really it is minutes, and so is the next one.
    static constexpr int SettleMs = 2'000;
    static constexpr qint64 StopMs = 100;

    const QString m_marksFile;
    bool m_hasStore;
    qint64 m_now = 0;
    qint64 m_awake = 0;                                     ///< Without the time in standby.
    int m_eventsNow = 0;                                    ///< One after the other, and no time went by.
    std::multimap<qint64, std::function<void()>> m_timers;  ///< Ours.
    std::multimap<qint64, std::function<void()>> m_edge;
    int m_serial = 0;                                       ///< Of the last cookie.
    std::array<Profile, 2> m_profiles;
    std::array<App, Apps + 2> m_apps;                       ///< At the end one for each profile that erases it.
    std::set<Page*> m_pages;
    int m_insideEdge = 0;
    bool m_insideOpen = false;
    bool m_isEnding = false;
    bool m_isConfirming = false;                            ///< Whether our cookie has just been shown.
    bool m_wereMissed = false;                              ///< Somebody has just been refused.
    int m_writes = 0;
    std::set<int> m_writesPending;

    int m_browsers = 0;
    int m_browser = 0;
    int m_otherBrowser = 0;
    std::set<int> m_ended;
    std::set<int> m_heardOf;                                ///< Those of them that we know of.

    int m_pagesTake = 60;
    Failure m_nextPageFails = Failure::None;
    int m_answersTake = 5;
    Failure m_refuses = Failure::None;
    int m_fileIsFree = 700;
    int m_fileIsOpened = 0;
    bool m_comingPagesHold = false;
    bool m_storesHeal = false;
    bool m_refusesMarks = false;
    bool m_isBarred = false;
    Drops m_drops = Drops::Never;
    int m_dropsAfter = 0;

    Store m_store { *this };
    int m_storeTakes = 60;
    Outcome m_storeIs = Outcome::Done;
    bool m_losesEntries = false;
    int m_programs = 0;                                     ///< What an earlier one was doing never comes to its end.

    std::unique_ptr<ProfileKeeper> m_keeper;
    std::optional<Fault> m_fault;
    Tally m_tally;
};

/** The times are those that the lab and the self-test have seen on Windows, and those just beyond the constants of ProfileKeeper. */
inline std::vector<Step> sequence(quint32 seed)
{
    QRandomGenerator random(seed);
    const auto oneOf = [&random](std::initializer_list<int> values) { return *(values.begin() + random.bounded(static_cast<int>(values.size()))); };
    // Only some of what can happen, or everything would drown in it.
    std::vector<Does> may { Does::Open, Does::Open, Does::Open, Does::Open, Does::Leave, Does::Leave, Does::Leave, Does::SignIn };
    for (int i = 0; i < static_cast<int>(Does::Count); ++i)
    {
        const Does does = static_cast<Does>(i);
        // With a new start the file of marks has to be on the disk, and that takes longer than all the rest.
        // And of sessions that Edge drops only few matter: somebody has to be signed in, and somebody else has to be there.
        const int oneIn = does == Does::Restart || does == Does::Kill ? 16 : does == Does::SharedPagesDrop ? 2 : 4;
        if (does < Does::StoreTakes && random.bounded(oneIn) == 0) { may.push_back(does); }
    }
    // Half of them have a store, and every fourth of these not from the start.
    const bool hasStore = random.bounded(2) == 0;
    if (hasStore) { for (const Does does : { Does::StoreTakes, Does::StoreIs, Does::ProfileBreaks }) { if (random.bounded(2) == 0) { may.push_back(does); } } }
    const int apps = oneOf({ 1, 2, Play::Apps });
    std::vector<Step> steps(static_cast<std::size_t>(6 + random.bounded(30)));
    int pagesTake = 60;
    for (Step& step : steps)
    {
        step.does = hasStore && &step == &steps.front() ? Does::StoreTakes : may.at(static_cast<std::size_t>(random.bounded(static_cast<int>(may.size()))));
        step.who = random.bounded(2);
        switch (step.does)
        {
        case Does::Open:
        case Does::OpenElsewhere:
        case Does::Leave:
        case Does::Crash:
        case Does::SignIn:
        case Does::LeaveSignIn: step.who = random.bounded(apps); break;
        case Does::ChangeSession: step.ms = random.bounded(3); break;
        case Does::AnswersAre: step.who = random.bounded(3); break;
        case Does::Erase: step.ms = oneOf({ 30, 800, 3'000 }); break;
        case Does::BrowserEnds: step.ms = oneOf({ 0, 20, 300 }); break;
        case Does::Standby: step.ms = oneOf({ 2'000, 15'000, 25'000, 3'600'000 }); break;
        case Does::PagesTake: step.ms = oneOf({ 30, 60, 170, 900, 1'400, 4'000, 9'900, 10'010, 12'000, 25'000, -1 }); break;
        case Does::AnswersTake: step.ms = oneOf({ 1, 5, 150, 1'200, 2'900, 5'500, 9'900, 10'100, 15'500, -1 }); break;
        case Does::FileIsFree: step.ms = oneOf({ 90, 140, 700, 1'900, 4'150 }); break;
        case Does::FileIsOpened: step.ms = oneOf({ -1, 0, 30, 150, 400 }); break;
        case Does::ScannerReads: step.ms = oneOf({ 20, 300, 1'500, 4'000, 15'000, 45'000 }); break;
        case Does::SharedPagesDrop:
            step.who = oneOf({ 0, 1, 1, 1, 2 });
            step.ms = oneOf({ 0, 0, 0, 30, 300, 900 });
            break;
        case Does::ScannerIsFirst: step.ms = oneOf({ 5, 200, 800, 1'500, 4'000 }); break;
        case Does::StoreTakes: step.ms = oneOf({ 0, 60, 60, 600, 3'000, 30'000 }); break;
        case Does::StoreIs: step.who = oneOf({ 0, 0, 1, 2, 3, 4 }); break;
        default: break;
        }
        if (step.does == Does::PagesTake) { pagesTake = step.ms; }
        // Short ones mostly, and now and then one that ends when something else does.
        const int pace = random.bounded(100);
        step.pause = pace < 40 ? random.bounded(20) : pace < 68 ? random.bounded(400) : pace < 82 ? random.bounded(3'000)
                   : pace < 90 ? random.bounded(20'000) : pace < 93 ? random.bounded(100'000)
                   : std::max(oneOf({ ProfileKeeper::KnockMs, ProfileKeeper::RestoreMs, ProfileKeeper::GiveUpMs, pagesTake }) - 20, 0) + random.bounded(60);
    }
    if (hasStore && random.bounded(4) == 0) { steps.at(static_cast<std::size_t>(random.bounded(static_cast<int>(steps.size())))).does = Does::StoreComes; }
    if (hasStore && random.bounded(4) == 0) { steps.at(static_cast<std::size_t>(1 + random.bounded(static_cast<int>(steps.size()) - 1))).does = Does::EntriesAreLost; }
    return steps;
}

inline std::optional<Fault> run(const std::vector<Step>& steps, const QString& marksFile, Play::Tally* sum = nullptr)
{
    // Only the next start of the program reads it.
    const bool isReadAgain = std::ranges::any_of(steps, [](const Step& step) { return step.does == Does::Restart || step.does == Does::Kill; });
    const bool hasStore = std::ranges::any_of(steps, [](const Step& step) { return step.does >= Does::StoreTakes; })
                       && std::ranges::none_of(steps, [](const Step& step) { return step.does == Does::StoreComes; });
    Play play(isReadAgain ? marksFile : marksFile + u"/none"_s, hasStore);
    const auto fault = play.run(steps);
    if (sum)
    {
        sum->served += play.tally().served;
        sum->restored += play.tally().restored;
        sum->missed += play.tally().missed;
        sum->helpless += play.tally().helpless;
        sum->dropped += play.tally().dropped;
        sum->encrypted += play.tally().encrypted;
        sum->gotBack += play.tally().gotBack;
        sum->wentBack += play.tally().wentBack;
    }
    return fault;
}

/** The shortest that still breaks the same rule. */
inline std::vector<Step> cutDown(std::vector<Step> steps, const QString& rule, const QString& marksFile)
{
    const auto stillFails = [&](const std::vector<Step>& fewer)
    {
        const auto fault = run(fewer, marksFile);
        return fault && fault->rule == rule;
    };
    for (bool isShorter = true; isShorter;)
    {
        isShorter = false;
        for (std::size_t length = std::max<std::size_t>(steps.size() / 2, 1); length > 0; length /= 2)
        {
            for (std::size_t from = 0; from + length <= steps.size();)
            {
                std::vector<Step> fewer = steps;
                fewer.erase(fewer.begin() + static_cast<std::ptrdiff_t>(from), fewer.begin() + static_cast<std::ptrdiff_t>(from + length));
                // Without what stood there, but not sooner.
                std::vector<Step> later = fewer;
                if (from > 0) { for (std::size_t i = from; i < from + length; ++i) { later.at(from - 1).pause += steps.at(i).pause; } }
                if (stillFails(fewer)) { steps = std::move(fewer); isShorter = true; }
                else if (later != fewer && stillFails(later)) { steps = std::move(later); isShorter = true; }
                else { ++from; }
            }
        }
        for (std::size_t i = 0; i < steps.size(); ++i)
        {
            for (const int pause : { 0, 1, 10, 100, 1'000, 5'000, 10'000, 20'000 })
            {
                std::vector<Step> simpler = steps;
                if (pause >= steps.at(i).pause) { break; }
                simpler.at(i).pause = pause;
                if (!stillFails(simpler)) { continue; }
                steps = std::move(simpler);
                isShorter = true;
                break;
            }
        }
    }
    return steps;
}

} // namespace play
