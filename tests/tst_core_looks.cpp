/**
 * @file tst_core_looks.cpp
 * @brief The rules of the short checks, with a clock that only moves when told. The times are written out here, not taken from the code.
 */
#include "core/Looks.h"

#include <QTest>

#include <functional>

using namespace hub;
using namespace Qt::StringLiterals;
using Result = Looks::Result;

namespace
{

constexpr qint64 Second = 1'000;
constexpr qint64 Minute = 60 * Second;
const QUrl Inbox(u"https://mail.google.com/mail/u/0/"_s);
const QUrl SignIn(u"https://accounts.google.com/v3/signin/identifier"_s);
const QUrl Company(u"https://login.example.com/sso"_s);

Service gmail(const QString& id)
{
    Service service;
    service.id = id;
    service.name = u"Gmail"_s;
    service.url = QUrl(u"https://mail.google.com/mail/"_s);
    service.shortChecks = true;
    return service;
}

/** The program around the rules. It started an hour ago, unless a test says something else. */
struct Desk
{
    qint64 now = 10 * 60 * Minute;
    QList<Service> services;
    Looks looks;

    explicit Desk(const QStringList& ids = { u"a"_s }, qint64 startedAgo = 60 * Minute) : looks(now - startedAgo)
    {
        for (const QString& id : ids) { services.append(gmail(id)); }
        looks.setApps(services, now - startedAgo);
    }

    void begin(const QString& id = u"a"_s) { looks.begin(id, now); }
    void loading(bool on) { looks.loading(u"a"_s, on, now); }
    void goTo(const QUrl& address) { looks.wentTo(services.first(), address); }
    void count(int number, const QString& id = u"a"_s) { looks.counted(id, number, now); }

    /** Every second, as the program does. The time at which it was over, counted from now, or -1 if that is later. */
    std::optional<Looks::Found> found;
    qint64 overAfter(qint64 limit)
    {
        for (qint64 passed = 0; passed <= limit; passed += Second)
        {
            found = looks.tick(now);
            if (found) { return passed; }
            now += Second;
        }
        return -1;
    }

    /** A whole check, and five minutes until the next one. Nothing: the page never says a number. */
    Looks::Found check(std::optional<int> number, const QString& id = u"a"_s)
    {
        const qint64 began = now;
        looks.begin(id, now);
        now += Second;
        looks.loading(id, false, now);
        if (number) { looks.counted(id, *number, now); }
        overAfter(3 * Minute);
        now = began + 5 * Minute;
        return found.value_or(Looks::Found { .id = u"no end"_s });
    }
};

} // namespace

class LooksTest : public QObject
{
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }

    // ---- When a check is over ------------------------------------------------------------------------------------

    void itWaitsForThePageToSettle()
    {
        Desk desk;
        desk.begin();
        desk.goTo(Inbox);
        desk.now += 3 * Second;
        desk.count(7);                                      // Before the page has loaded.
        desk.now += 2 * Second;
        desk.loading(false);
        QCOMPARE(desk.overAfter(Minute), 20 * Second);      // Since it has loaded.
        QCOMPARE(desk.found->id, u"a"_s);
        QCOMPARE(desk.found->result, Result::Read);
        QCOMPARE(desk.found->number, std::optional<int>(7));
        QCOMPARE(desk.looks.running(), QString());
        QVERIFY(!desk.looks.tick(desk.now));                // Once.
    }

    void itWaitsForTheNumberToRest()
    {
        Desk desk;
        desk.begin();
        desk.loading(false);
        desk.count(1);
        desk.now += 18 * Second;
        desk.count(2);
        desk.now += Second;
        desk.count(2);                                      // No change.
        QCOMPARE(desk.overAfter(Minute), 4 * Second);
        QCOMPARE(desk.found->number, std::optional<int>(2));
    }

    void whenItLoadsAgainTheWaitBeginsAgain()
    {
        Desk desk;
        desk.begin();
        desk.loading(false);
        desk.count(4);
        desk.now += 19 * Second;
        desk.loading(true);
        QCOMPARE(desk.overAfter(4 * Second), -1);           // Not while it loads.
        desk.loading(false);
        QCOMPARE(desk.overAfter(Minute), 20 * Second);
        QCOMPARE(desk.found->number, std::optional<int>(4));
    }

    void onASlowNetworkItWaitsLonger_data()
    {
        QTest::addColumn<qint64>("loads");
        QTest::addColumn<qint64>("stays");                  // After that.
        QTest::newRow("as always") << 5 * Second << 20 * Second;
        QTest::newRow("slow") << 8 * Second << 32 * Second;
        QTest::newRow("until the end") << 30 * Second << 90 * Second;
    }

    void onASlowNetworkItWaitsLonger()
    {
        QFETCH(const qint64, loads);
        QFETCH(const qint64, stays);
        Desk desk;
        desk.begin();
        desk.goTo(Inbox);
        QCOMPARE(desk.overAfter(loads - Second), -1);
        desk.loading(false);
        desk.count(3);
        QCOMPARE(desk.overAfter(3 * Minute), stays);
        QCOMPARE(desk.found->number, std::optional<int>(3));

        // The slowest counts, not the last one, which may have come out of the cache.
        desk.now += 5 * Minute;
        desk.begin();
        QCOMPARE(desk.overAfter(loads - Second), -1);
        desk.loading(false);
        desk.loading(true);
        desk.now += Second;
        desk.loading(false);
        desk.count(3);
        QCOMPARE(desk.overAfter(3 * Minute), loads == 30 * Second ? 89 * Second : stays);
    }

    void theTimeThatTheComputerSleepsDoesNotCount()
    {
        constexpr qint64 Night = 8 * 60 * Minute;
        for (const bool isInTheApp : { true, false })
        {
            Desk desk;
            desk.begin();
            desk.goTo(isInTheApp ? Inbox : SignIn);
            desk.loading(false);
            desk.count(3);
            QCOMPARE(desk.overAfter(9 * Second), -1);
            desk.now += Night;
            QCOMPARE(desk.overAfter(3 * Minute), (isInTheApp ? 11 : 111) * Second);
        }
        // It has loaded after the computer woke up, and before anybody has asked.
        Desk desk;
        desk.begin();
        QCOMPARE(desk.overAfter(2 * Second), -1);
        desk.now += Night;
        desk.goTo(Inbox);
        desk.loading(false);
        desk.count(3);
        QCOMPARE(desk.overAfter(3 * Minute), 20 * Second);
        // The same for the five seconds since its number has changed.
        desk.now += 5 * Minute;
        desk.begin();
        desk.loading(false);
        QCOMPARE(desk.overAfter(18 * Second), -1);
        desk.count(4);
        QCOMPARE(desk.overAfter(0), -1);
        desk.now += Night;
        QCOMPARE(desk.overAfter(3 * Minute), 5 * Second);
        // Its alert, or its number, is the first that is heard of it.
        for (const bool isAlert : { true, false })
        {
            desk.now += 5 * Minute;
            desk.begin();
            desk.goTo(Inbox);
            desk.loading(false);
            desk.count(3);
            QCOMPARE(desk.overAfter(18 * Second), -1);
            desk.now += Night;
            if (isAlert) { desk.looks.alerted(u"a"_s, desk.now); }
            else { desk.count(4); }
            QCOMPARE(desk.overAfter(3 * Minute), 5 * Second);
        }
    }

    void whateverThePageDoesTwoMinutesAreTheEnd_data()
    {
        QTest::addColumn<std::function<void(Desk&)>>("during");
        QTest::addColumn<Result>("result");
        QTest::addColumn<std::optional<int>>("icon");
        using During = std::function<void(Desk&)>;
        const auto row = [](const char* name, const During& during, Result result, std::optional<int> icon)
        {
            QTest::newRow(name) << during << result << icon;
        };
        row("never loads", [](Desk&) {}, Result::Nothing, {});
        row("never loads, with a number", [](Desk& desk) { desk.count(2); }, Result::Read, 2);
        row("loads and says nothing", [](Desk& desk) { desk.goTo(Inbox); desk.loading(false); }, Result::Nothing, {});
        row("elsewhere", [](Desk& desk) { desk.goTo(Company); desk.loading(false); }, Result::Nothing, {});
        row("sign-in page", [](Desk& desk) { desk.goTo(SignIn); desk.loading(false); }, Result::SignedOut, 0);
        row("welcome page", [](Desk& desk) { desk.goTo(QUrl(u"https://workspace.google.com/gmail/"_s)); desk.loading(false); }, Result::SignedOut, 0);
        row("another site since one", [](Desk& desk) { desk.goTo(SignIn); desk.goTo(Company); desk.loading(false); }, Result::SignedOut, 0);
        row("in the app again", [](Desk& desk) { desk.goTo(SignIn); desk.goTo(Inbox); desk.loading(false); }, Result::Nothing, {});
        row("an error page of the engine", [](Desk& desk) { desk.goTo(SignIn); desk.goTo(QUrl(u"about:blank"_s)); }, Result::SignedOut, 0);
        // It shows what it has stored, and only then finds out.
        row("a number before the sign-in page", [](Desk& desk) { desk.goTo(Inbox); desk.count(3); desk.goTo(SignIn); desk.loading(false); },
            Result::SignedOut, 0);
        row("a number on the sign-in page", [](Desk& desk) { desk.goTo(SignIn); desk.count(3); desk.loading(false); }, Result::SignedOut, 0);
        row("a number on another site since one", [](Desk& desk) { desk.goTo(SignIn); desk.goTo(Company); desk.count(3); desk.loading(false); },
            Result::SignedOut, 0);
    }

    void whateverThePageDoesTwoMinutesAreTheEnd()
    {
        QFETCH(const std::function<void(Desk&)>, during);
        QFETCH(const Result, result);
        QFETCH(const std::optional<int>, icon);
        Desk desk;
        desk.begin();
        during(desk);
        QCOMPARE(desk.overAfter(10 * Minute), 120 * Second);
        QCOMPARE(desk.found->result, result);
        QCOMPARE(desk.found->number, icon);
    }

    void aPageThatGoesToAndFroEnds()
    {
        for (const bool endsInTheApp : { false, true })
        {
            Desk desk;
            desk.begin();
            const qint64 began = desk.now;
            for (int i = endsInTheApp ? 1 : 0; !desk.found && i < 1000; ++i)
            {
                desk.loading(true);
                desk.goTo(i % 2 == 0 ? Inbox : SignIn);
                desk.loading(false);
                desk.count(5);                              // What the title of the inbox says on both.
                desk.overAfter(6 * Second);
            }
            QVERIFY(desk.found);
            QCOMPARE(desk.now - began, 120 * Second);
            QCOMPARE(desk.found->result, endsInTheApp ? Result::Read : Result::SignedOut);
        }
    }

    void aSignInThatRenewsItselfIsWaitedFor()
    {
        Desk desk;
        desk.begin();
        desk.goTo(Inbox);
        desk.loading(false);
        desk.count(3);
        desk.now += 15 * Second;
        desk.loading(true);
        desk.goTo(SignIn);
        desk.loading(false);
        QCOMPARE(desk.overAfter(30 * Second), -1);
        desk.loading(true);
        desk.goTo(Inbox);
        desk.loading(false);
        desk.count(3);
        QCOMPARE(desk.overAfter(Minute), 20 * Second);
        QCOMPARE(desk.found->result, Result::Read);
    }

    void aBrokenPageIsNothingRead()
    {
        Desk desk;
        desk.count(3);
        desk.begin();
        desk.count(9);
        QVERIFY(!desk.looks.broke(u"b"_s));
        const std::optional<Looks::Found> found = desk.looks.broke(u"a"_s);
        QVERIFY(found);
        QCOMPARE(found->result, Result::Nothing);
        QVERIFY(!found->number && !found->isMore && !found->wantsAlert && !found->isStuck);
        QVERIFY(!desk.looks.broke(u"a"_s));
        QVERIFY(!desk.check(3).isMore);                     // It is still 3 that is known, not 9.
        QVERIFY(desk.check(4).isMore);
    }

    void aCheckThatIsTakenOverTellsWhatItHasSeen()
    {
        Desk desk;
        desk.count(3);
        desk.begin();
        desk.loading(false);
        QVERIFY(!desk.looks.takenOver(u"b"_s));
        desk.count(5);
        QCOMPARE(desk.looks.takenOver(u"a"_s), std::optional<int>(5));
        QVERIFY(!desk.looks.takenOver(u"a"_s));
        QCOMPARE(desk.overAfter(3 * Minute), -1);
        QVERIFY(!desk.check(5).isMore);
        desk.begin();
        QVERIFY(!desk.looks.takenOver(u"a"_s));             // Opened before it had a number.
        QVERIFY(desk.check(6).isMore);
    }

    void aDroppedCheckHasNeverBeen()
    {
        Desk desk;
        desk.count(3);
        desk.check({});
        desk.check({});
        desk.begin();
        desk.count(9);
        desk.looks.drop(u"b"_s);
        QCOMPARE(desk.looks.running(), u"a"_s);
        desk.looks.drop(u"a"_s);
        QCOMPARE(desk.looks.running(), QString());
        QVERIFY(!desk.looks.isStuck(u"a"_s));
        desk.now += 5 * Minute;
        QVERIFY(desk.check({}).isStuck);                    // The third, all the same.
        QVERIFY(desk.check(4).isMore);
    }

    // ---- What is new ---------------------------------------------------------------------------------------------

    void onlyMoreIsNews_data()
    {
        QTest::addColumn<std::optional<int>>("known");
        QTest::addColumn<std::optional<int>>("read");
        QTest::addColumn<bool>("isMore");
        QTest::addColumn<std::optional<int>>("icon");
        using Number = std::optional<int>;
        const auto row = [](const char* name, Number known, Number read, bool isMore, Number icon)
        {
            QTest::newRow(name) << known << read << isMore << icon;
        };
        row("more", 3, 7, true, 7);
        row("one after none", 0, 1, true, 1);
        row("the same", 3, 3, false, 3);
        row("less", 3, 2, false, 2);
        row("none after none", 0, 0, false, 0);
        row("none after some", 3, 0, false, {});            // It stays.
        row("the first since the start", {}, 5, false, 5);
        row("none at the start", {}, 0, false, 0);
        row("nothing", 3, {}, false, {});
        row("nothing at the start", {}, {}, false, {});
    }

    void onlyMoreIsNews()
    {
        QFETCH(const std::optional<int>, known);
        QFETCH(const std::optional<int>, read);
        QFETCH(const bool, isMore);
        QFETCH(const std::optional<int>, icon);
        Desk desk;
        if (known) { desk.count(*known); }                  // The app was awake.
        const Looks::Found found = desk.check(read);
        QCOMPARE(found.isMore, isMore);
        QCOMPARE(found.wantsAlert, isMore);
        QCOMPARE(found.number, icon);
        // The same again is never news.
        if (read) { QVERIFY(!desk.check(read).isMore); }
    }

    void noneCountsOnlyTheSecondTime()
    {
        using Number = std::optional<int>;
        struct Step { Number read; Number icon; bool isMore; };
        const QList<QList<Step>> stories {
            { { 3, 3, false }, { 0, {}, false }, { 3, 3, false } },                                   // The list came late once.
            { { 3, 3, false }, { 0, {}, false }, { 0, 0, false }, { 1, 1, true } },
            { { 3, 3, false }, { 0, {}, false }, { 2, 2, false }, { 0, {}, false }, { 0, 0, false } }, // Again from the beginning.
            { { 3, 3, false }, { 0, {}, false }, { {}, {}, false }, { 0, 0, false } },                // Nothing says nothing.
            { { 3, 3, false }, { 0, {}, false }, { 4, 4, true } },
        };
        for (const QList<Step>& story : stories)
        {
            Desk desk;
            for (const Step& step : story)
            {
                const Looks::Found found = desk.check(step.read);
                QCOMPARE(found.number, step.icon);
                QCOMPARE(found.isMore, step.isMore);
            }
        }
        // An app that is awake shows its page to somebody, so its word counts at once.
        Desk desk;
        desk.check(3);
        desk.check(0);
        desk.count(5);
        QCOMPARE(desk.check(0).number, Number());
        desk.count(0);
        QVERIFY(desk.check(1).isMore);
    }

    void aPageThatShowsItsOwnAlertNeedsNoneOfOurs()
    {
        Desk desk;
        desk.count(4);
        desk.begin();
        desk.loading(false);
        desk.looks.alerted(u"a"_s, desk.now);
        desk.count(5);
        desk.overAfter(Minute);
        QVERIFY(desk.found && desk.found->isMore && !desk.found->wantsAlert);
        QCOMPARE(desk.found->number, std::optional<int>(5));
        QVERIFY(desk.check(6).wantsAlert);                  // Only that time.
    }

    void itsTitleMayComeAfterItsAlert()
    {
        Desk desk;
        desk.count(3);
        desk.begin();
        desk.loading(false);
        desk.count(3);
        QCOMPARE(desk.overAfter(18 * Second), -1);
        desk.looks.alerted(u"a"_s, desk.now);
        QCOMPARE(desk.overAfter(3 * Second), -1);
        desk.count(4);
        QCOMPARE(desk.overAfter(Minute), 5 * Second);
        QVERIFY(desk.found->isMore && !desk.found->wantsAlert);
    }

    void whatAnAwakePageHasToldOfIsNoNews()
    {
        // With a conversation open the title says no number, and the alerts come all the same.
        Desk desk;
        desk.count(3);
        desk.looks.alerted(u"nobody"_s, desk.now);
        desk.looks.alerted(u"a"_s, desk.now);
        desk.looks.alerted(u"a"_s, desk.now);
        QVERIFY(!desk.check({}).wantsAlert);
        Looks::Found found = desk.check(5);
        QVERIFY(found.isMore && !found.wantsAlert);
        QCOMPARE(found.number, std::optional<int>(5));
        QVERIFY(desk.check(6).wantsAlert);
        // There is one more than it has told of.
        desk.looks.alerted(u"a"_s, desk.now);
        QVERIFY(desk.check(8).wantsAlert);
        // The title has said it since.
        desk.looks.alerted(u"a"_s, desk.now);
        desk.count(9);
        QVERIFY(desk.check(10).wantsAlert);
    }

    void whoeverSignsInNextStartsAnew()
    {
        Desk desk;
        desk.count(3);
        desk.check(0);
        desk.looks.alerted(u"a"_s, desk.now);
        desk.looks.forget(u"a"_s);
        desk.looks.forget(u"nobody"_s);
        const Looks::Found found = desk.check(40);
        QVERIFY(!found.isMore && !found.wantsAlert);
        QCOMPARE(found.number, std::optional<int>(40));
        QVERIFY(desk.check(41).wantsAlert);
        desk.check(0);
        desk.looks.forget(u"a"_s);
        QCOMPARE(desk.check(0).number, std::optional<int>(0));
    }

    void whoeverIsSignedOutHasNoNumber()
    {
        Desk desk;
        desk.count(3);
        desk.begin();
        desk.goTo(SignIn);
        desk.overAfter(3 * Minute);
        QCOMPARE(desk.found->result, Result::SignedOut);
        QCOMPARE(desk.found->number, std::optional<int>(0));
        QVERIFY(!desk.found->isStuck && !desk.looks.isStuck(u"a"_s));

        // That was no check with nothing read, and ends a row of them.
        desk.check({});
        desk.check({});
        desk.begin();
        desk.goTo(SignIn);
        desk.overAfter(3 * Minute);
        desk.check({});
        QVERIFY(!desk.looks.isStuck(u"a"_s));
        desk.check({});
        QVERIFY(!desk.looks.isStuck(u"a"_s));
        QVERIFY(desk.check({}).isStuck);
    }

    void aSignInPageMayBeOnTheAppsOwnHost()
    {
        Desk desk;
        desk.services.first().url = QUrl(u"https://app.fastmail.com/"_s);
        desk.looks.setApps(desk.services, desk.now);
        desk.begin();
        desk.goTo(QUrl(u"https://app.fastmail.com/login/"_s));
        desk.loading(false);
        desk.count(3);
        QCOMPARE(desk.overAfter(3 * Minute), 120 * Second);
        QCOMPARE(desk.found->result, Result::SignedOut);
    }

    void whatIsKnownGoesWithTheApp()
    {
        Desk desk({ u"a"_s, u"b"_s });
        desk.count(3);
        desk.count(1, u"b"_s);
        desk.count(1, u"nobody"_s);
        QVERIFY(desk.check(2, u"b"_s).isMore);              // Each has its own.
        desk.services[1].name = u"Work"_s;
        desk.looks.setApps(desk.services, desk.now);
        QVERIFY(desk.check(4).isMore);
        desk.services[0].url = QUrl(u"https://mail.google.com/mail/u/1/"_s);
        desk.looks.setApps(desk.services, desk.now);
        QVERIFY(!desk.check(9).isMore);                     // Another mailbox.
        const QList<Service> all = desk.services;
        desk.begin(u"b"_s);
        desk.looks.setApps({ all.first() }, desk.now);
        QCOMPARE(desk.looks.running(), QString());
        desk.looks.setApps(all, desk.now);
        QVERIFY(!desk.check(9, u"b"_s).isMore);
    }

    // ---- When ----------------------------------------------------------------------------------------------------

    void theFirstCheckWaitsForTheStart()
    {
        Desk desk({ u"a"_s }, 0);
        desk.now += 60 * Second - 1;
        QCOMPARE(desk.looks.due(desk.now), QStringList());
        desk.now += 1;
        QCOMPARE(desk.looks.due(desk.now), QStringList { u"a"_s });
    }

    void fiveMinutesLieBetweenTwoBeginnings()
    {
        Desk desk;
        desk.begin();
        const qint64 began = desk.now;
        desk.loading(false);
        desk.count(1);
        desk.overAfter(Minute);
        QCOMPARE(desk.looks.due(began + 5 * Minute - 1), QStringList());
        QCOMPARE(desk.looks.due(began + 5 * Minute), QStringList { u"a"_s });
    }

    void afterItsPageHasClosedAnAppIsNext()
    {
        Desk desk;
        desk.looks.setApps(desk.services, desk.now);
        QCOMPARE(desk.looks.due(desk.now), QStringList { u"a"_s }); // It has waited for an hour, because it was open.
        desk.looks.pageClosed(u"a"_s, desk.now);
        QCOMPARE(desk.looks.due(desk.now + 10 * Second - 1), QStringList()); // No sign-in is lost by opening it too early.
        QCOMPARE(desk.looks.due(desk.now + 10 * Second), QStringList { u"a"_s });
        desk.looks.pageClosed(u"nobody"_s, desk.now);
    }

    void whoHasWaitedLongestIsFirstAndAlone()
    {
        Desk desk({ u"a"_s, u"b"_s, u"c"_s });
        const qint64 start = desk.now;
        desk.looks.pageClosed(u"c"_s, start);
        desk.looks.pageClosed(u"a"_s, start + Second);
        desk.looks.pageClosed(u"b"_s, start + 2 * Second);
        desk.now += Minute;
        QCOMPARE(desk.looks.due(desk.now), (QStringList { u"c"_s, u"a"_s, u"b"_s }));
        desk.begin(u"c"_s);
        QCOMPARE(desk.looks.due(desk.now), QStringList());
        desk.begin(u"a"_s);                                 // Never two.
        QCOMPARE(desk.looks.running(), u"c"_s);
        desk.looks.drop(u"c"_s);
        QCOMPARE(desk.looks.due(desk.now), (QStringList { u"a"_s, u"b"_s }));
        QCOMPARE(desk.looks.due(desk.now + 5 * Minute), (QStringList { u"a"_s, u"b"_s, u"c"_s }));
    }

    void onlyCheckedAppsHaveATurn()
    {
        Desk desk;
        QCOMPARE(desk.looks.beat(), 30 * Second);
        desk.begin();
        QCOMPARE(desk.looks.beat(), Second);
        desk.looks.drop(u"a"_s);
        desk.begin(u"nobody"_s);
        QCOMPARE(desk.looks.running(), QString());
        const QList<std::function<void(Service&)>> changes { [](Service& one) { one.shortChecks = false; }, [](Service& one) { one.enabled = false; },
                                                             [](Service& one) { one.keepAlive = true; } };
        for (const auto& change : changes)
        {
            QList<Service> changed = desk.services;
            change(changed.first());
            desk.looks.setApps(changed, desk.now);
            QCOMPARE(desk.looks.beat(), 0);
            QCOMPARE(desk.looks.due(desk.now + 60 * Minute), QStringList());
            desk.looks.setApps(desk.services, desk.now);
            // Soon after somebody has asked for it, but not so soon that its page has only just closed.
            QCOMPARE(desk.looks.due(desk.now + 10 * Second - 1), QStringList());
            QCOMPARE(desk.looks.due(desk.now + 10 * Second), QStringList { u"a"_s });
        }
    }

    void threeTimesNothingIsSaidOnceAndThenAnHourPasses()
    {
        Desk desk;
        desk.count(3);
        for (int i = 0; i < 2; ++i)
        {
            const Looks::Found found = desk.check({});
            QVERIFY(!found.isStuck && !found.number && !desk.looks.isStuck(u"a"_s));
            QCOMPARE(desk.looks.due(desk.now), QStringList { u"a"_s });
        }
        const qint64 third = desk.now;
        Looks::Found found = desk.check({});
        QVERIFY(found.isStuck && desk.looks.isStuck(u"a"_s));
        QCOMPARE(found.number, std::optional<int>(0));
        QCOMPARE(desk.looks.due(third + 60 * Minute - 1), QStringList());
        QCOMPARE(desk.looks.due(third + 60 * Minute), QStringList { u"a"_s });

        desk.now = third + 60 * Minute;
        found = desk.check({});
        QVERIFY(!found.isStuck && !found.number && desk.looks.isStuck(u"a"_s));
        QCOMPARE(desk.looks.due(desk.now), QStringList());

        // The network is back.
        desk.looks.retry(desk.now);
        QCOMPARE(desk.looks.due(desk.now), QStringList { u"a"_s });
        found = desk.check(3);
        QVERIFY(!desk.looks.isStuck(u"a"_s) && !found.isMore);
        QCOMPARE(found.number, std::optional<int>(3));      // It is back on the icon.
        QCOMPARE(desk.looks.due(desk.now), QStringList { u"a"_s });

        // From the beginning, and then it is said again.
        desk.check({});
        desk.check({});
        QVERIFY(desk.check({}).isStuck);
    }

    void aFirstNoneBringsNoOldNumberBack()
    {
        Desk desk;
        desk.count(3);
        for (int i = 0; i < 3; ++i) { desk.check({}); }
        QCOMPARE(desk.check(0).number, std::optional<int>());
    }

    void whoIsNotStuckIsNotHurried()
    {
        Desk desk;
        desk.begin();
        desk.looks.broke(u"a"_s);
        desk.looks.retry(desk.now + Second);
        QCOMPARE(desk.looks.due(desk.now + 5 * Minute - 1), QStringList());
    }

    void anAppThatTellsItsNumberAwakeCanBeCheckedAgain()
    {
        Desk desk;
        for (int i = 0; i < 3; ++i) { desk.check({}); }
        QVERIFY(desk.looks.isStuck(u"a"_s));
        desk.count(1);
        QVERIFY(!desk.looks.isStuck(u"a"_s));
        for (int i = 0; i < 3; ++i) { desk.check({}); }
        QVERIFY(desk.looks.isStuck(u"a"_s));
        // So it can when somebody switches the checks off and on.
        for (const bool on : { false, true })
        {
            desk.services.first().shortChecks = on;
            desk.looks.setApps(desk.services, desk.now);
        }
        QVERIFY(!desk.looks.isStuck(u"a"_s));
    }

    void whatPausesTheChecks_data()
    {
        QTest::addColumn<std::function<void(Surroundings&)>>("change");
        QTest::addColumn<LookPause>("pause");
        using Change = std::function<void(Surroundings&)>;
        const auto row = [](const char* name, const Change& change, LookPause pause) { QTest::newRow(name) << change << pause; };
        row("nothing", [](Surroundings&) {}, LookPause::None);
        row("no other app is open", [](Surroundings& now) { now.isPageOpen = false; }, LookPause::Unsaid);
        row("the computer goes to sleep", [](Surroundings& now) { now.isGoingToSleep = true; }, LookPause::Unsaid);
        row("nobody here", [](Surroundings& now) { now.unusedFor = 60 * Minute; }, LookPause::Unsaid);
        row("somebody was here", [](Surroundings& now) { now.unusedFor = 60 * Minute - 1; }, LookPause::None);
        row("no network", [](Surroundings& now) { now.isOffline = true; }, LookPause::NoNetwork);
        row("metered", [](Surroundings& now) { now.isMetered = true; }, LookPause::Metered);
        row("battery saver", [](Surroundings& now) { now.savesBattery = true; }, LookPause::BatterySaver);
        row("little memory", [](Surroundings& now) { now.isMemoryShort = true; }, LookPause::LittleMemory);
        row("metered, and nobody here", [](Surroundings& now) { now.isMetered = true; now.unusedFor = 60 * Minute; }, LookPause::Metered);
        row("metered, and no app is open", [](Surroundings& now) { now.isMetered = true; now.isPageOpen = false; }, LookPause::Metered);
    }

    void whatPausesTheChecks()
    {
        QFETCH(const std::function<void(Surroundings&)>, change);
        QFETCH(const LookPause, pause);
        Surroundings now { .isPageOpen = true };
        change(now);
        QCOMPARE(pauseOf(now), pause);
    }
};

QTEST_GUILESS_MAIN(LooksTest)
#include "tst_core_looks.moc"
