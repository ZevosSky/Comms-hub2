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
 *      = or it does not say within KnockMs whether the cookie is there,
 *      = or it did not get at the file MaxTries + 1 times in a row and for 3 s, or for RetryUntilMs.
 *  - And the session cookies as they were when the last page closed. Fewer only when Edge took longer than ReadMs to hand them
 *    out or than RestoreMs to take them back, or refused to, and none after the end of the browser or of the program. As long
 *    as two browsers have one profile, which only happens when GateMs are over, no page is the last one and nobody can tell.
 *  - No page is asked for while somebody has the file, before GateMs are over. Nobody looks at the file while Edge may open it.
 *  - Every wish is answered once, or cancelled. It waits RetryUntilMs + GateMs for the file, KnockMs for every try and
 *    RestoreMs for answers and IdleMs for pauses at most. How long Edge takes to make a page is up to Edge.
 *  - No page is closed that an app has, none goes before its successor is there, and none stays open that nobody has.
 *  - Nothing comes back that was erased or forgotten.
 *  - What was signed in SignedInMs ago outlasts the end of the browser.
 */
#pragma once

#include "engine/common/ProfileKeeper.h"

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

/** What ProfileKeeper does not do yet. Whoever repairs it sets it to true, sees that the test still passes, and takes it out here. */
struct Repaired
{
    /** Nobody gets what a page of a forgotten profile had: not who waits when it goes, and not who comes after a page that outlived forget(). */
    bool forgottenSessionsEnd = false;
    /** What Edge is given time for does not run out while the computer sleeps. */
    bool standbyIsNoTime = false;
    /** After a page that took longer than GiveUpMs, the one that was asked for in its place is still on its way. */
    bool latePagesAreRemembered = false;
    /**
     * Nobody looks at the file right after a page that an app has had for less than half a second. It matters only when nothing
     * takes time before that page closes: after forget(), or when Edge refuses at once to hand out the session cookies.
     */
    bool shortVisitsAreWaitedFor = false;
    /** The answer that our cookie is missing counts as long as nobody has the page, also after KnockMs. */
    bool lateAnswersCount = false;
    /** RetryUntilMs is the end, also for a gate that somebody came to shortly before. Now it may take another GateMs. */
    bool retryingEndsInTime = false;
};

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
    Restart,        ///< Of the program.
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
        "ComingPagesHold", "StoresHeal", "ScannerReads", "ScannerIsFirst", "MarksAreRefused", "MarkIsLost", "FileIsBarred" };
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
    explicit Play(const QString& marksFile) : m_marksFile(marksFile)
    {
        QFile::remove(m_marksFile);
        m_profiles.at(0).name = u"mail"_s;
        m_profiles.at(1).name = u"chat"_s;
        // One is signed in since before there were marks, the other one is new.
        m_profiles.at(0).exists = true;
        m_profiles.at(0).lasting = ++m_serial;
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
    };
    const Tally& tally() const { return m_tally; }

    static constexpr int Apps = 5;

private:
    enum class Failure { None, Late, AtOnce };
    using Session = std::map<char, int>;                    ///< Names and values. Every value is given only once.
    struct Page;
    struct Life;

    /** A page that Edge was asked for. */
    struct Request
    {
        int app = 0;
        int turn = 0;
        int browser = 0;
        qint64 askedAt = 0;                                 ///< By clock().
        bool holds = false;                                 ///< Its life goes on until it is there.
        qint64 leftAt = -1;                                 ///< Since when nobody waits for it any more, without the time in standby,
        bool isGivenUp = false;                             ///< and so does ProfileKeeper. It may still come.
        bool isReplaced = false;                            ///< An earlier one has come after all.
        std::shared_ptr<Life> life;
        ProfileKeeper::Created created;
    };

    struct Profile
    {
        QString name;
        // On the disk.
        bool exists = false;
        int lasting = 0;                                    ///< The last sign-in.
        bool isMarked = false;
        const Life* holder = nullptr;                       ///< Who has the file.
        qint64 heldUntil = 0;                               ///< By nobody we know.
        int scannerIsFirst = -1;
        // In Edge.
        std::vector<std::shared_ptr<Life>> lives;
        std::vector<std::shared_ptr<Request>> requests;
        // What is expected.
        bool isMarkKnown = false;                           ///< Edge has confirmed it.
        bool mayBeExpected = false;                         ///< Perhaps it is expected all the same.
        int misses = 0;                                     ///< Pages in a row without it,
        qint64 missedSince = 0;                             ///< and the first of them.
        Session kept;
        bool mayHaveNone = false;                           ///< Edge did not hand them out in time.
        bool isMixed = false;                               ///< Two browsers had it at once, so no page was the last one.
        bool isForgotten = false;                           ///< Since the last page that an app got.
        int forgotten = 0;                                  ///< Every session cookie up to this one,
        bool wasOpen = false;                               ///< which some page may have had.
        int erased = 0;                                     ///< Every sign-in up to this one.
        // How long somebody has waited since the last one was served, by reason.
        qint64 gate = 0;                                    ///< Since Edge was last asked.
        qint64 waited = 0;                                  ///< At the gate in all, also by somebody who has gone.
        qint64 held = 0;
        qint64 asking = 0;
        qint64 idle = 0;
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
        bool isUsed = false;                                ///< An app has got a page of it.
        bool isHelpless = false;                            ///< It could not be helped if that is without the file,
        int misses = 0;                                     ///< and so were these before it.
        qint64 readAt = -1;                                 ///< When its cookies were asked for, by a page that nobody has.
        int readings = 0;
        bool wasRead = false;
        Session read;
        bool isErased = false;                              ///< Its first page was for that.
        bool isMarkKnown = false;                           ///< Edge has confirmed it, now or in an earlier life.
        bool isUnreadable = false;                          ///< Edge had nothing to say.
        bool isSleptOver = false;                           ///< Before it had tried to open the file.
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
        qint64 restoredAt = -1;
        bool isRefused = false;                             ///< What it was given back.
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
        m_browser = ++m_browsers;
        m_otherBrowser = ++m_browsers;
        m_keeper = std::make_unique<ProfileKeeper>(ProfileKeeper::World {
            .now = [this] { return m_now; },
            .after = [this](int ms, std::function<void()> then) { m_timers.emplace(m_now + ms, std::move(then)); },
            .look = [this](const QString& name) { return look(name); },
            .cipher = { [](void*, std::size_t) { return true; }, [](void*, std::size_t) { return true; } },
            .marksFile = m_marksFile });
    }

    void restart()
    {
        m_isEnding = true;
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
            profile.isForgotten = false;
            profile.misses = 0;
            served(profile);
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
                app.page->life->session['a'] = m_serial;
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
                if (step.ms % 3 == 0) { life->session.erase('b'); }
                else { life->session[step.ms % 3 == 1 ? 'b' : 'c'] = ++m_serial; }
            }
            break;
        case Does::Forget: forget(side); break;
        case Does::Erase:
        {
            App& eraser = m_apps.at(static_cast<std::size_t>(Apps + side));
            if (eraser.state != App::State::Idle) { break; }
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
        case Does::Restart: restart(); break;
        case Does::Kill:
            for (int browser = 0; browser <= m_browsers; ++browser) { endBrowser(browser); }
            restart();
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
        if (app.state == App::State::Idle) { return; }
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
        if (result < 0 || !page)
        {
            profile.misses = 0;
            if (!app.hasAsked && !m_ended.contains(app.browser)) { fault(u"somebody hears of the failure of another one"_s); }
            // As the app does it: once more, with a new browser if there is one.
            if (!app.isEraser && !app.isSecondTry) { open(app, m_browser, true); }
            return;
        }
        if (page->isClosed || page->app >= 0) { fault(u"the page is closed, or somebody else has it"_s); return; }
        if (page->life->browser != app.browser) { fault(u"the page is in another browser"_s); return; }
        for (const auto& request : profile.requests) { request->isGivenUp = true; }
        app.state = App::State::HasPage;
        app.page = page;
        page->app = app.index;
        page->wasUsed = true;
        page->hasErased = app.isEraser;
        if (!page->life->isOver) { check(profile, *page, app.isEraser); }
        if (!std::exchange(page->life->isUsed, true))
        {
            page->life->usedAt = m_awake;
            page->life->isErased = app.isEraser;
        }
        profile.misses = 0;
        if (app.isEraser)
        {
            m_edge.emplace(m_now + app.eraseMs, [this, &app, page = page->weak_from_this(), current = app.turn] { erase(app, current, page.lock()); });
            return;
        }
        profile.kept.clear();
        profile.mayHaveNone = false;
        profile.isForgotten = false;
    }

    void forget(int side)
    {
        Profile& profile = m_profiles.at(static_cast<std::size_t>(side));
        profile.kept.clear();
        profile.mayHaveNone = false;
        profile.isForgotten = true;
        profile.forgotten = m_serial;
        profile.wasOpen = std::ranges::any_of(profile.lives, [](const auto& life) { return !life->isOver; });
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
            life.leftAt = -1;
            if (life.hasFile)
            {
                write(life);
                profile.erased = m_serial;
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
        m_timers.emplace(m_now + ProfileKeeper::WriteMs + 1, [this, number] { if (m_writesPending.contains(number)) { fault(u"writeAll() takes too long"_s); } });
    }

    // ------------------------------------------------------------------------------------------------------------- Edge

    /** Whether the app that it was asked for is still waiting. */
    bool isWanted(const Request& request) const
    {
        const App& app = m_apps.at(static_cast<std::size_t>(request.app));
        return app.turn == request.turn && app.state == App::State::Waiting;
    }

    static bool isHeld(const Profile& profile, qint64 now) { return profile.holder || now < profile.heldUntil; }

    CookieFile look(const QString& name)
    {
        Profile& profile = name == m_profiles.at(0).name ? m_profiles.at(0) : m_profiles.at(1);
        for (const auto& life : profile.lives)
        {
            if (life->isOver && life->isUsed && !m_repaired.shortVisitsAreWaitedFor) { continue; }
            if (life->isOver ? !life->hasTried && !life->isSleptOver : hasPage(*life)) { fault(u"a look at the file while Edge may open it"_s); }
        }
        for (const auto& request : profile.requests)
        {
            request->isGivenUp = true;
            if (request->isReplaced && !m_repaired.latePagesAreRemembered) { continue; }
            if (clock() - request->askedAt < ProfileKeeper::GiveUpMs) { fault(u"a look at the file while Edge may open it"_s, u"a page is on its way"_s); }
        }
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
    }

    /** One page fewer. */
    void leave(const std::shared_ptr<Life>& life)
    {
        if (--life->pages > 0 || life->isOver) { return; }
        Profile& profile = m_profiles.at(static_cast<std::size_t>(life->profile));
        write(*life);
        end(life, m_fileIsFree);
        if (!life->isUsed) { return; }
        if (life->hasFile && !life->maySayNo && !life->isErased && m_awake - life->usedAt > MarkedMs && !life->isMarkKnown)
        {
            fault(u"our cookie is not kept"_s);
        }
        const bool wasSlow = !life->wasRead && life->readAt >= 0 && (life->isUnreadable || clock() - life->readAt >= ProfileKeeper::ReadMs);
        profile.kept = profile.isForgotten ? Session() : life->session;
        profile.mayHaveNone = wasSlow;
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
            if (other->isReplaced && !m_repaired.latePagesAreRemembered) { continue; }
            if (!isShared && clock() - other->askedAt < ProfileKeeper::GiveUpMs) { fault(u"two pages of a profile are on their way"_s); }
        }
        const bool isAskedBefore = std::ranges::any_of(profile.requests, [&](const auto& one) { return one->browser == app.browser; });
        const bool isInUse = isHeld(profile, m_now) || std::ranges::any_of(profile.lives, [this](const auto& life) { return hasPage(*life); });
        if (!isShared && !isAskedBefore && !m_ended.contains(app.browser) && !m_isBarred && isInUse && profile.gate < ProfileKeeper::GateMs - GateSlackMs)
        {
            fault(u"a page is asked for while somebody has the file"_s, u"after %1 ms"_s.arg(profile.gate));
        }
        app.hasAsked = true;
        const auto request = std::make_shared<Request>();
        request->app = app.index;
        request->turn = turn;
        request->browser = app.browser;
        request->askedAt = clock();
        request->created = created;
        profile.requests.push_back(request);
        profile.gate = 0;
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
            if (life && request->holds) { leave(life); }
            created(-5, nullptr);
            return;
        }
        std::for_each(next, profile.requests.end(), [&](const auto& later)
        {
            if (later->browser != request->browser) { return; }
            later->isReplaced = true;
            later->isGivenUp = later->isGivenUp || !m_repaired.latePagesAreRemembered;
        });
        if (life->isOver) { life = livingIn(profile, request->browser); }
        if (!life) { life = begin(side, request->browser, m_now + std::max(m_fileIsOpened, 0)); }
        if (life != asked || !request->holds) { ++life->pages; }
        // One that comes late, or in the place of a late one, is one more try without the pause before it.
        if (request->isReplaced || clock() - request->askedAt >= ProfileKeeper::GiveUpMs) { profile.missedSince -= TriesTakeMs; }
        const auto page = std::make_shared<Page>(*this, life);
        page->isMarkKnown = profile.isMarkKnown;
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
                if (life->wasRead && !profile.isForgotten) { profile.kept = life->read; }
                profile.mayHaveNone = true;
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
            const Inside inside(m_insideEdge);
            then();
        });
    }

    void findMark(Page& page, std::function<void(std::optional<bool>)> answer)
    {
        const bool isKnock = page.knockedAt < 0;
        if (isKnock)
        {
            page.knockedAt = clock();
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
                page.isUntold = !found.has_value() || (!m_repaired.lateAnswersCount && clock() - page.knockedAt >= ProfileKeeper::KnockMs);
                if (found == false && ++profile.misses == 1) { profile.missedSince = m_now; }
                const bool wasEnough = profile.misses > ProfileKeeper::MaxTries && m_now - profile.missedSince >= TriesTakeMs;
                page.isLastTry = found == false && (wasEnough || profile.waited >= ProfileKeeper::RetryUntilMs - GateSlackMs);
                if (page.isLastTry)
                {
                    // It is not expected again before it is confirmed, unless nobody took this page.
                    profile.isMarkKnown = page.life->isMarkKnown = false;
                    profile.mayBeExpected = true;
                }
            }
            const bool wasConfirming = std::exchange(m_isConfirming, found == true);
            answer(found);
            m_isConfirming = wasConfirming;
        });
    }

    void devTools(Page& page, std::u16string_view method, const SecretText& parameters, KeptPage::Answer answer)
    {
        const auto life = page.life;
        if (method == u"Network.getAllCookies")
        {
            const bool isLast = page.wasUsed && page.app < 0;
            if (isLast)
            {
                ++life->readings;
                life->readAt = clock();
                life->wasRead = false;
                life->isUnreadable = false;
            }
            ask(page, [this, life, reading = isLast ? life->readings : -1, answer = std::move(answer)]
            {
                if (life->readings == reading)              // An answer to an earlier one may be too old.
                {
                    (m_refuses != Failure::None ? life->isUnreadable : life->wasRead) = true;
                    life->read = life->session;
                }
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
                    profile.isMarkKnown = life->isMarkKnown = true;
                    profile.mayBeExpected = false;
                }
                answer(true, u"{}");
            });
            return;
        }
        if (method == u"Network.setCookies" && page.restoredAt < 0) { page.restoredAt = clock(); }
        const bool isSet = method == u"Network.setCookies";
        if (!isSet && method != u"Network.deleteCookies") { fault(u"Edge knows no "_s + QString::fromUtf16(method.data(), qsizetype(method.size()))); }
        ask(page, [this, &page, life, isSet, what = std::u16string(parameters), answer = std::move(answer)]
        {
            if (m_refuses != Failure::None)
            {
                page.isRefused = true;
                answer(false, {});
                return;
            }
            constexpr std::u16string_view Name = u"\"name\":\"";
            constexpr std::u16string_view Value = u"\"value\":\"";
            for (std::size_t at = what.find(Name); at != std::u16string::npos; at = what.find(Name, at + 1))
            {
                const char name = static_cast<char>(what.at(at + Name.size()));
                if (!isSet) { life->session.erase(name); continue; }
                int value = 0;
                for (std::size_t digit = what.find(Value, at) + Value.size(); what.at(digit) != u'"'; ++digit) { value = value * 10 + (what.at(digit) - u'0'); }
                life->session[name] = value;
            }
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
        return (text + u"]}"_s).toStdU16String();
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

    /** For what Edge is given time for. */
    qint64 clock() const { return m_repaired.standbyIsNoTime ? m_awake : m_now; }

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
            if (m_repaired.standbyIsNoTime) { continue; }
            for (const auto& life : profile.lives) { life->isSleptOver = !life->hasTried; }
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
        profile.waited = 0;
        profile.held = 0;
        profile.asking = 0;
        profile.idle = 0;
    }

    /** Whom somebody in this profile waits for. */
    void wait(Profile& profile, qint64 to)
    {
        const int side = profile.name == m_profiles.at(0).name ? 0 : 1;
        const bool isWaiting = std::ranges::any_of(m_apps, [side](const App& app) { return app.profile == side && app.state == App::State::Waiting; });
        const bool isMaking = !std::ranges::all_of(profile.requests, &Request::isGivenUp);
        const bool isAsking = std::ranges::any_of(m_pages, [side](const Page* page) { return page->life->profile == side && !page->isClosed && !page->wasUsed; });
        const App& eraser = m_apps.at(static_cast<std::size_t>(Apps + side));
        if (!isWaiting || (eraser.page && !eraser.page->life->isOver))
        {
            // A page that is on its way is for whoever comes next, and has waited before.
            const qint64 waited = !isWaiting && (isMaking || isAsking) ? profile.waited : 0;
            if (!isWaiting && !isMaking && !isAsking) { profile.misses = 0; }
            served(profile);
            profile.waited = waited;
            return;
        }
        const qint64 ms = to - m_now;
        if (isMaking)
        {
            profile.gate = 0;
            for (const auto& request : profile.requests)
            {
                if (request->isGivenUp || isWanted(*request)) { continue; }
                if (request->leftAt < 0) { request->leftAt = m_awake; }
                request->isGivenUp = m_awake - request->leftAt >= ProfileKeeper::GiveUpMs;
                // It may be given up by now.
                if (clock() - request->askedAt >= ProfileKeeper::GiveUpMs) { profile.gate = profile.waited += ms; }
            }
        }
        else if (isAsking)
        {
            profile.gate = 0;
            profile.asking += ms;
        }
        else
        {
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
        const qint64 file = ProfileKeeper::RetryUntilMs + (m_repaired.retryingEndsInTime ? 0 : ProfileKeeper::GateMs);
        const qint64 answers = (ProfileKeeper::MaxTries + 1) * ProfileKeeper::KnockMs
                             + (m_repaired.lateAnswersCount ? ProfileKeeper::MaxTries + 1 : 1) * ProfileKeeper::RestoreMs;
        if (profile.held > file + GateSlackMs || profile.asking > answers + GateSlackMs || profile.idle > IdleMs)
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
            const bool isLate = page.isNeverTold || (!page.wasTold && page.knockedAt >= 0 && clock() - page.knockedAt >= ProfileKeeper::KnockMs);
            life.isHelpless = !page.isMarkKnown || isLate || page.isUntold || page.isLastTry;
            life.misses = profile.misses;
            if (life.hasTried && !life.hasFile) { missed(life); }
        }
        m_tally.served += life.isUsed ? 0 : 1;
        m_tally.restored += life.isUsed || life.session.empty() ? 0 : 1;
        if (isEraser) { return; }
        if (!life.isHelpless && !life.isUsed && !page.wasMarked && !life.isMarked) { fault(u"our cookie is not set"_s); }
        if (life.hasFile && life.lasting > 0 && life.lasting <= profile.erased) { fault(u"an erased sign-in comes back"_s); }
        const bool hasForgotten = std::ranges::any_of(life.session, [&profile](const auto& one) { return one.second <= profile.forgotten; });
        if (hasForgotten)
        {
            // Another app may have gone on with it all the time.
            if (!hasApp(life, page) && (m_repaired.forgottenSessionsEnd || !profile.wasOpen)) { fault(u"a forgotten session goes on"_s); }
            profile.forgotten = 0;
            return;
        }
        const bool isMixed = std::ranges::any_of(profile.lives, [&](const auto& other) { return other.get() != &life && !other->isOver; });
        if (std::exchange(profile.isMixed, isMixed) || life.isUsed || isMixed || life.session == profile.kept || (profile.mayHaveNone && life.session.empty())) { return; }
        const bool isLess = std::ranges::includes(profile.kept, life.session);
        const bool wasSlow = page.restoredAt >= 0 && (page.isRefused || clock() - page.restoredAt >= ProfileKeeper::RestoreMs);
        if (isLess && wasSlow) { return; }
        const auto text = [](const Session& session)
        {
            QStringList parts;
            for (const auto& [name, value] : session) { parts.append(u"%1=%2"_s.arg(QChar::fromLatin1(name)).arg(value)); }
            return parts.join(u' ');
        };
        fault(isLess ? u"session cookies are lost"_s : u"session cookies come back that are out of date"_s,
              u"There were \"%1\", and now there are \"%2\"."_s.arg(text(profile.kept), text(life.session)));
    }

    void checkClose(const Page& page)
    {
        Life& life = *page.life;
        if (page.app >= 0 && !m_isEnding) { fault(u"a page is closed that an app has"_s); }
        if (m_isEnding || life.isOver) { return; }
        life.maySayNo = life.maySayNo || !life.isMarkKnown; // A page that is closed answers no more.
        if (!page.wasUsed && life.hasTried && !life.hasFile) { ++m_tally.missed; }
        const App* first = nullptr;                         // Of those who wait.
        for (const App& app : m_apps)
        {
            if (app.state == App::State::Waiting && app.profile == life.profile && (!first || app.id < first->id)) { first = &app; }
        }
        if (!first || first->browser != life.browser) { return; }
        const bool isExpected = page.isMarkKnown || m_profiles.at(static_cast<std::size_t>(life.profile)).mayBeExpected;
        if (!page.wasUsed && life.hasFile && page.wasTold && !isExpected)
        {
            fault(u"a good page is thrown away for a cookie that nobody expects"_s);
        }
        if (page.wasUsed && !page.hasErased && !hasPage(life)) { fault(u"the old page goes before the new one is there"_s); }
    }

    /** An app has a page without the lasting cookies. */
    void missed(const Life& life)
    {
        if (life.isHelpless) { ++m_tally.helpless; }
        else { fault(u"the lasting cookies are not there"_s, u"%1 pages in a row were without our cookie"_s.arg(life.misses)); }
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
        pass(90'000);
        for (App& app : m_apps)
        {
            // For a page that never comes. The app itself does not wait for ever either.
            const auto& requests = profileOf(app).requests;
            const bool isHopeless = std::ranges::any_of(requests, [this](const auto& one) { return isWanted(*one); });
            if (app.state == App::State::Waiting && isHopeless) { leave(app, ProfileKeeper::End::Closed); }
        }
        pass(90'000);
        if (std::ranges::any_of(m_apps, [](const App& app) { return app.state == App::State::Waiting; })) { fault(u"a wish is never answered"_s); }
        for (App& app : m_apps) { leave(app, ProfileKeeper::End::Closed); }
        pass(ProfileKeeper::CrashedMs + 2 * ProfileKeeper::ReadMs);
        if (!m_fault && std::ranges::any_of(m_pages, [](const Page* page) { return !page->isClosed; })) { fault(u"a page stays open that nobody has"_s); }
        for (const int app : { 0, Apps - 1 }) { open(m_apps.at(static_cast<std::size_t>(app)), m_browser); }
        pass(60'000);
        if (std::ranges::any_of(m_apps, [](const App& app) { return app.state == App::State::Waiting; })) { fault(u"a wish is never answered"_s); }
    }

    static constexpr qint64 GateSlackMs = 300;              ///< Between two looks.
    static constexpr qint64 IdleMs = 6'000;                 ///< All pauses before new tries, and after pages that nobody used.
    static constexpr qint64 LongestPauseMs = 2'000;
    static constexpr qint64 TriesTakeMs = 3'000;            ///< With pauses, so that whoever has the file can finish.
    static constexpr int MarkedMs = 2'000;                  ///< Until our cookie is confirmed.
    static constexpr int WriteSlackMs = 500;

    const Repaired m_repaired;
    const QString m_marksFile;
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
        if (random.bounded(does == Does::Restart || does == Does::Kill ? 16 : 4) == 0) { may.push_back(does); }
    }
    const int apps = oneOf({ 1, 2, Play::Apps });
    std::vector<Step> steps(static_cast<std::size_t>(6 + random.bounded(30)));
    int pagesTake = 60;
    for (Step& step : steps)
    {
        step.does = may.at(static_cast<std::size_t>(random.bounded(static_cast<int>(may.size()))));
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
        case Does::AnswersTake: step.ms = oneOf({ 1, 5, 150, 1'200, 2'900, 3'100, 5'500, 11'000, -1 }); break;
        case Does::FileIsFree: step.ms = oneOf({ 90, 140, 700, 1'900, 4'150 }); break;
        case Does::FileIsOpened: step.ms = oneOf({ -1, 0, 30, 150, 400 }); break;
        case Does::ScannerReads: step.ms = oneOf({ 20, 300, 1'500, 4'000, 15'000, 45'000 }); break;
        case Does::ScannerIsFirst: step.ms = oneOf({ 5, 200, 800, 1'500, 4'000 }); break;
        default: break;
        }
        if (step.does == Does::PagesTake) { pagesTake = step.ms; }
        // Short ones mostly, and now and then one that ends when something else does.
        const int pace = random.bounded(100);
        step.pause = pace < 40 ? random.bounded(20) : pace < 68 ? random.bounded(400) : pace < 82 ? random.bounded(3'000)
                   : pace < 90 ? random.bounded(20'000) : pace < 93 ? random.bounded(100'000)
                   : std::max(oneOf({ ProfileKeeper::KnockMs, ProfileKeeper::RestoreMs, ProfileKeeper::GiveUpMs, pagesTake }) - 20, 0) + random.bounded(60);
    }
    return steps;
}

inline std::optional<Fault> run(const std::vector<Step>& steps, const QString& marksFile, Play::Tally* sum = nullptr)
{
    // Only the next start of the program reads it.
    const bool isReadAgain = std::ranges::any_of(steps, [](const Step& step) { return step.does == Does::Restart || step.does == Does::Kill; });
    Play play(isReadAgain ? marksFile : marksFile + u"/none"_s);
    const auto fault = play.run(steps);
    if (sum)
    {
        sum->served += play.tally().served;
        sum->restored += play.tally().restored;
        sum->missed += play.tally().missed;
        sum->helpless += play.tally().helpless;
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
