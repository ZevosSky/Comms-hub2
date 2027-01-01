/**
 * @file tst_core_lifecycle.cpp
 * @brief The memory saver, driven by a clock that only moves when told and by views that count how many exist.
 */
#include "FakeWebView.h"
#include "core/ServiceManager.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

using namespace Qt::StringLiterals;
using namespace hub;
using hub::test::FakeWebView;
using hub::test::FakeWebViews;

namespace
{

constexpr qint64 Second = 1'000;
constexpr qint64 Minute = 60 * Second;
const QUrl Home(u"https://mail.example.com/"_s);

Service makeService(const QString& id, const QUrl& address = Home, bool keepAlive = false)
{
    Service service;
    service.id = id;
    service.name = id;
    service.url = address;
    service.keepAlive = keepAlive;
    return service;
}

/** An app whose unread number is read while it sleeps. Only with an address like this one there are such checks. */
const QUrl Mail(u"https://mail.google.com/mail/"_s);
const QUrl Inbox(u"https://mail.google.com/mail/u/0/"_s);

Service makeChecked(const QString& id)
{
    Service service = makeService(id, Mail);
    service.shortChecks = true;
    return service;
}

struct Harness
{
    FakeWebViews views;
    qint64 time = 0;
    HubConfig config;
    std::unique_ptr<ServiceManager> manager;

    QStringList created;
    QStringList closing;
    QStringList idleProfiles;
    QStringList changed;
    QList<QPointer<WebView>> shown;       ///< Every activeViewChanged, null included.
    QList<Protection> refusals;           ///< Why "Sleep now" did not.
    QStringList dozedOff;                 ///< Every fellAsleep.
    QStringList looksBroken;
    QStringList looksClosed;              ///< Those of `closing` that were the page of a check.
    int liveWhenIdle = -1;
    int factoryFailures = 0;              ///< How many of the next factory calls return nothing.
    int factoryCalls = 0;

    explicit Harness(const QList<Service>& services)
    {
        config.services = services;
        config.settings.activeServiceId = services.isEmpty() ? QString() : services.first().id;
        manager = std::make_unique<ServiceManager>(
            [this](const Service& service) -> std::unique_ptr<WebView>
            {
                ++factoryCalls;
                if (factoryFailures > 0) { --factoryFailures; return nullptr; }
                return std::make_unique<FakeWebView>(views, service);
            },
            [this] { return time; });
        QObject::connect(manager.get(), &ServiceManager::viewCreated, manager.get(), [this](const QString& id, WebView* view)
        {
            QVERIFY(view);
            QCOMPARE(manager->serviceIdFor(view), id);
            QCOMPARE(manager->view(id), manager->isLook(view) ? nullptr : view);
            created.append(id);
        });
        QObject::connect(manager.get(), &ServiceManager::viewClosing, manager.get(), [this](const QString& id, WebView* view)
        {
            // The view must still be whole: hosts take its widget out of their layout now.
            QVERIFY(dynamic_cast<FakeWebView*>(view));
            QVERIFY(manager->view(id) != view);
            closing.append(id);
            if (manager->isLook(view)) { looksClosed.append(id); }
        });
        QObject::connect(manager.get(), &ServiceManager::profileIdle, manager.get(), [this](const QString& id)
        {
            idleProfiles.append(id);
            liveWhenIdle = views.live;
        });
        QObject::connect(manager.get(), &ServiceManager::stateChanged, manager.get(), [this](const QString& id) { changed.append(id); });
        QObject::connect(manager.get(), &ServiceManager::activeViewChanged, manager.get(), [this](WebView* view) { shown.append(view); });
        QObject::connect(manager.get(), &ServiceManager::sleepRefused, manager.get(), [this](const QString&, Protection why) { refusals.append(why); });
        QObject::connect(manager.get(), &ServiceManager::fellAsleep, manager.get(), [this](const QString& id)
        {
            QVERIFY(asleep(id));
            dozedOff.append(id);
        });
        QObject::connect(manager.get(), &ServiceManager::lookBroke, manager.get(), [this](const QString& id) { looksBroken.append(id); });
        sync();
    }

    Service& service(const QString& id)
    {
        return *std::find_if(config.services.begin(), config.services.end(), [&](const Service& item) { return item.id == id; });
    }

    /** Lets deferred work run: views are deleted, profiles are reported idle. */
    static void pump()
    {
        for (int round = 0; round < 6; ++round)
        {
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
    }

    void sync()
    {
        manager->sync(config);
        pump();
    }
    void select(const QString& id)
    {
        config.settings.activeServiceId = id;
        sync();
    }
    void advance(qint64 ms)
    {
        time += ms;
        manager->tick();
        pump();
    }
    FakeWebView* view(const QString& id) const { return static_cast<FakeWebView*>(manager->view(id)); }
    ServiceStatus status(const QString& id) const { return manager->state(id).status; }
    Protection protection(const QString& id) const { return manager->state(id).protection; }
    bool asleep(const QString& id) const { return !manager->view(id) && status(id) == ServiceStatus::Sleeping; }
};

/** Two loaded apps, the first one opened and then left for the second. */
struct Background : Harness
{
    Background() : Harness({ makeService(u"a"_s), makeService(u"b"_s) })
    {
        view(u"a"_s)->reportCommit(Home);
        select(u"b"_s);
        view(u"b"_s)->reportCommit(Home);
    }
    FakeWebView* a() const { return view(u"a"_s); }
};

/** One that is checked and sleeps, somewhere deep in its pages, and another one that is open. */
struct Checked : Harness
{
    static inline const QUrl Deep { u"https://mail.google.com/mail/u/0/#inbox/42"_s };

    Checked() : Harness({ makeChecked(u"a"_s), makeService(u"b"_s) })
    {
        view(u"a"_s)->reportCommit(Inbox);
        view(u"a"_s)->reportUrl(Deep);
        select(u"b"_s);
        view(u"b"_s)->reportCommit(Home);
        advance(10 * Minute);
        for (QStringList* const list : { &created, &closing, &idleProfiles, &changed, &dozedOff }) { list->clear(); }
    }
    /** Begins a check and returns its page. */
    FakeWebView* look()
    {
        const bool began = manager->look(u"a"_s);
        pump();
        return began ? views.last() : nullptr;
    }
    /** Where the app is when the user opens it. */
    QUrl opensAt()
    {
        select(u"a"_s);
        return view(u"a"_s)->loads.value(0);
    }
};

} // namespace

class LifecycleTest : public QObject
{
    Q_OBJECT

private slots:
    void theOpenAppStartsFirst();
    void sameSiteAppsHaveTheirOwnViews();
    void duplicateAndEmptyIdsAreIgnored();
    void idleAppSleepsOnTimeAndWakesWhereItWas();
    void everyIdleAppGetsItsFullPeriod();
    void idlePeriodFollowsTheSetting();
    void pinnedAppsStayAndSaverOffKeepsVisitedOnes();
    void busyAppsAreAskedOnlyWhenAboutToSleep();
    void onlyWhatFallsAsleepByItselfIsAnnounced();

    void whenMemoryRunsShortTheOldestGoesFirst();
    void aShortageClosesNothingThatIsHeld();
    void aShortageTakesNoSilenceForConsent();
    void itIsKnownWhetherAShortageCouldCloseAnything();

    void draftProtectsUntilItIsGone();
    void unloadVetoProtectsUntilItIsGone();
    void liveCaptureProtectsAndEndsWithAGracePeriod();
    void aGrantDelaysSleepForTheGracePeriod();
    void popupsProtectTheirOpener();
    void soundProtectsAndQuietPassagesAreBridged();
    void navigationForgetsWhatTheOldPageSaid();
    void returningForgetsWhatThePageSaid();
    void changesWhileThePageIsAskedAreRespected();

    void signedOutAppsAreNotKeptAwake();
    void aSessionRenewalIsNotCutShort();
    void signingInMakesAnAppPinnedAgain();
    void aHalfTypedSignInIsKept();
    void aSignInPageIsNotTheAppsOwnSite();

    void hungPageIsAskedTwiceThenClosed();
    void whatIsHeardBesideAHungFrameCounts();
    void aPageThatRecoversIsNotClosed();
    void whatAPartOfThePageSaidCounts();
    void anAppThatWasGivenAFileStaysAwake();
    void aViewThatNeverCallsBackCannotStay();
    void aPageThatNeverAnswersCannotReloadItselfAwake();

    void sleepNow();
    void sleepNowIsRefusedWhilePopupsAreOpen();
    void sleepNowIsRefusedWhenSomethingWouldBeLost();
    void sleepNowRespectsAnUnloadVeto();
    void sleepNowClosesAHungPage();
    void sleepNowTakesOverAnIdleQuestion();
    void sleepNowFollowsThePageToItsNextDocument();
    void selectingCancelsSleepNow();

    void networkFailuresBackOff();
    void noRetryIsAReload();
    void aProfileInUseIsTriedAgainSoon();
    void otherFailuresAreRetriedEveryTenMinutes();
    void aRefusedBrowserIsSaidOfTheFirstPageAlone();
    void aRefusalIsNotTriedAgainByItself();
    void whoTriesARefusedPageAgainSeesItself();
    void aRefusedAppIsAskedForAtItsAddress_data();
    void aRefusedAppIsAskedForAtItsAddress();
    void aRefusedAppWakesAtItsAddress();
    void anEmptyRefusalIsSaidAtOnce();
    void retryFailedTriesEveryFailedPage();
    void aNetworkThatComesAndGoesDoesNotHurryPages();
    void onlyConnectionProblemsCountAsOffline();
    void reloadWakesNobody();
    void reloadReplacesAPageThatHangs();
    void homeLeavesAPageThatHangs();
    void aFailedPageSleepsAndStopsRetrying();

    void crashesRestartActiveAndPinnedAppsThreeTimes();
    void crashesOutsideTheWindowAreForgotten();
    void backgroundCrashWaitsUntilSelected();
    void anAbandonedCrashRecoveryReleasesTheProfile();

    void goHomeAndAddressChanges();
    void landingUrlIsRecordedOncePerFreshHomeLoad();
    void landingUrlIgnoresUnsafeAndRestoredPages();
    void aReadyMadeAppLandsAtHomeOnly();
    void someAppsWakeAtTheirOwnAddress();
    void anOpenAddressCannotHandOverTheApp();
    void aNewAddressTellsWhereItLeads();
    void theLandingBehindASignInIsFound();
    void anUnfinishedSignInStartsAtHome();
    void zoomIsAppliedToTheSelectedPageOnly();
    void activeViewIsAnnouncedOnlyWhenItChanges();
    void theSelectedAppIsShownBeforeOthersStart();
    void aPageIsBlankUntilItsFirstDocument();
    void syncIsIdempotent();
    void historyReachesTheState();

    void reopeningKeepsEveryPlaceAndHasAMomentWithoutPages();
    void reopeningIsRefusedWhileAPageIsBusy();

    void lockedAppsOpenNothingAndStartAnew();
    void disablingAndRemovingRelease();

    void aCheckChangesNothing();
    void aCheckMayLeaveAMark();
    void whoCanBeChecked();
    void anAppThatCrashedCanBeChecked();
    void openingTheAppTakesItsCheckOver();
    void aCheckThatIsOpenedIsAPageLikeAnyOther();
    void stayAwakeTakesTheCheckOver();
    void whatEndsACheck();
    void aBrokenCheckIsToldOnceAndNotRepeated();
    void aCheckThatIsNotThereYetIsNotTakenOver();
    void aPageThatOpensWhileACheckClosesIsNone();
    void aCheckedAppSleepsEvenWhenIdleAppsDoNot();

    void aFailingFactoryWaitsForTheUser();
    void theStateSaysWhetherAFailedPageIsTriedAgain();
    void anInvalidAddressIsNeverLoaded();

    void aViewSurvivesItsOwnSignals();
    void aClosedViewIsNoLongerHeard();
    void failuresInsideCallsAreSafe();
    void listenersMayChangeEverything();
    void theFactoryMayCallBack();
    void aViewSurvivesANestedEventLoop();
    void otherViewsGoDuringANestedEventLoop();
    void lateAnswersAreIgnored();
    void destroyingTheManagerIsSilentAndComplete();
    void theInternalTimerIsEnough();

    void randomOperationsMatchTheModel_data();
    void randomOperationsMatchTheModel();
    void misbehavingPagesNeverLeak_data();
    void misbehavingPagesNeverLeak();
};

// ---- Idle sleep -----------------------------------------------------------------------------------------------

void LifecycleTest::theOpenAppStartsFirst()
{
    // In the order of the list, which is not that of the names.
    const auto started = [](const QString& open)
    {
        auto h = std::make_unique<Harness>(QList<Service>());
        for (const QString& id : { u"e"_s, u"b"_s, u"c"_s, u"d"_s, u"a"_s })
        {
            h->config.services.append(makeService(id));
            h->config.services.last().keepAlive = true;
        }
        h->config.settings.activeServiceId = open;
        h->manager->syncAtStart(h->config);
        Harness::pump();
        return h;
    };
    {
        const auto h = started(u"c"_s);
        QCOMPARE(h->created, QStringList { u"c"_s });
        QCOMPARE(h->status(u"e"_s), ServiceStatus::Loading); // It is on its way as far as anybody can tell.
        h->sync();                                          // A window that is placed saves the config. That changes nothing.
        h->advance(Second);
        h->sync();
        QCOMPARE(h->created, QStringList { u"c"_s });
        h->view(u"c"_s)->reportCommit(Home);
        Harness::pump();
        QCOMPARE(h->created, (QStringList { u"c"_s, u"e"_s }));
        h->advance(199);
        QCOMPARE(h->created.size(), 2);
        h->advance(1);
        QCOMPARE(h->created, (QStringList { u"c"_s, u"e"_s, u"b"_s }));
        h->select(u"a"_s);                                  // One that is asked for does not wait.
        QCOMPARE(h->created.last(), u"a"_s);
        h->advance(200);
        QCOMPARE(h->created, (QStringList { u"c"_s, u"e"_s, u"b"_s, u"a"_s, u"d"_s }));
        h->advance(Minute);
        QCOMPARE(h->created.size(), 5);
        QCOMPARE(h->views.live, 5);
    }
    {
        // The open app never finishes loading.
        const auto h = started(u"e"_s);
        h->advance(2999);
        QCOMPARE(h->created.size(), 1);
        h->sync();
        h->advance(1);
        QCOMPARE(h->created, (QStringList { u"e"_s, u"b"_s }));
        h->config.services.removeAt(2);                     // c goes before its turn, and d is switched off and on.
        h->config.services[2].enabled = false;
        h->sync();
        h->config.services[2].enabled = true;
        h->sync();
        h->advance(400);
        QCOMPARE(h->created, (QStringList { u"e"_s, u"b"_s, u"d"_s }));
        h->advance(200);
        QCOMPARE(h->created, (QStringList { u"e"_s, u"b"_s, u"d"_s, u"a"_s }));
        QCOMPARE(h->views.live, 4);
    }
    {
        // Nothing is open, so nothing is waited for.
        const auto h = started({});
        QCOMPARE(h->created, QStringList { u"e"_s });
        h->advance(200);
        QCOMPARE(h->created, (QStringList { u"e"_s, u"b"_s }));
    }
    {
        // Some have to wait until their profile is ready, and maybe the open one, too.
        auto h = std::make_unique<Harness>(QList<Service>());
        for (const QString& id : { u"a"_s, u"b"_s, u"c"_s })
        {
            h->config.services.append(makeService(id));
            h->config.services.last().keepAlive = true;
        }
        h->config.settings.activeServiceId = u"a"_s;
        h->manager->syncAtStart(h->config, { u"a"_s, u"c"_s, u"no such"_s });
        h->advance(Minute);
        h->sync();
        h->select(u"c"_s);
        QCOMPARE(h->created, QStringList { u"b"_s });
        h->manager->unlock({ u"a"_s });
        Harness::pump();
        QCOMPARE(h->created, (QStringList { u"b"_s, u"a"_s }));
        h->manager->unlock({ u"c"_s });
        Harness::pump();
        QCOMPARE(h->created, (QStringList { u"b"_s, u"a"_s, u"c"_s }));
    }
    {
        // Nor for one that cannot be loaded.
        Harness h({});
        h.config.services = { makeService(u"a"_s, QUrl(u"file:///etc/passwd"_s)), makeService(u"b"_s) };
        h.config.services.last().keepAlive = true;
        h.config.settings.activeServiceId = u"a"_s;
        h.manager->syncAtStart(h.config);
        Harness::pump();
        QCOMPARE(h.created, QStringList { u"b"_s });
    }
}

void LifecycleTest::sameSiteAppsHaveTheirOwnViews()
{
    Harness h({ makeService(u"personal"_s), makeService(u"work"_s) });
    QCOMPARE(h.manager->loadedIds(), QStringList { u"personal"_s });
    QCOMPARE(h.status(u"work"_s), ServiceStatus::Unloaded);
    h.select(u"work"_s);
    h.select(u"personal"_s);
    QCOMPARE(h.views.live, 2);
    QCOMPARE(h.views.created, 2);
    QCOMPARE(h.manager->serviceIdFor(h.views.at(1)), u"work"_s);
    QCOMPARE(h.manager->serviceIdFor(nullptr), QString());
    FakeWebView stranger(h.views, makeService(u"x"_s));
    QCOMPARE(h.manager->serviceIdFor(&stranger), QString());
    QCOMPARE(h.views.at(0)->loads, QList<QUrl> { Home });
    QVERIFY(!h.manager->view(u"missing"_s));
    QCOMPARE(h.manager->state(u"missing"_s), ServiceState {});
}

void LifecycleTest::duplicateAndEmptyIdsAreIgnored()
{
    Harness h({ makeService(u"a"_s), makeService(u"a"_s, QUrl(u"https://other.example/"_s)), makeService(QString()) });
    h.sync();
    QCOMPARE(h.views.created, 1);
    QCOMPARE(h.views.at(0)->loads, QList<QUrl> { Home });
}

void LifecycleTest::idleAppSleepsOnTimeAndWakesWhereItWas()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    const QUrl deep(u"https://mail.example.com/#thread/42"_s);
    h.view(u"a"_s)->reportCommit(Home);
    h.view(u"a"_s)->reportUrl(deep);
    h.select(u"b"_s);
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Idle);
    h.advance(10 * Minute - 1);
    QVERIFY(h.manager->view(u"a"_s));
    QCOMPARE(h.view(u"a"_s)->questions, 0);

    h.advance(1);
    QVERIFY(h.asleep(u"a"_s));
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.closing, QStringList { u"a"_s });
    QCOMPARE(h.idleProfiles, QStringList { u"a"_s });
    QCOMPARE(h.liveWhenIdle, 1);
    QVERIFY(!h.manager->state(u"a"_s).manuallySlept);

    h.select(u"a"_s);
    QCOMPARE(h.views.created, 3);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { deep });
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Loading);
    h.view(u"a"_s)->reportCommit(deep);
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);
}

void LifecycleTest::everyIdleAppGetsItsFullPeriod()
{
    QList<Service> services;
    for (int i = 0; i < 25; ++i) { services.append(makeService(QString::number(i))); }
    Harness h(services);
    for (int i = 1; i < 25; ++i) { h.select(QString::number(i)); }
    QCOMPARE(h.views.live, 25);
    h.advance(10 * Minute - 1);
    QCOMPARE(h.views.live, 25);
    h.advance(1);
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.manager->loadedIds(), QStringList { u"24"_s });
    QCOMPARE(h.idleProfiles.size(), 24);
}

void LifecycleTest::idlePeriodFollowsTheSetting()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    h.config.settings.sleepAfterMinutes = 5;
    h.select(u"b"_s);
    h.advance(5 * Minute - 1);
    QVERIFY(h.manager->view(u"a"_s));
    h.advance(1);
    QVERIFY(h.asleep(u"a"_s));

    h.select(u"a"_s);
    h.config.settings.sleepAfterMinutes = 30;
    h.select(u"b"_s);
    h.advance(20 * Minute);
    QVERIFY(h.manager->view(u"a"_s));
    h.config.settings.sleepAfterMinutes = 15; // Shortening it applies to the time already spent.
    h.sync();
    h.advance(0);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::pinnedAppsStayAndSaverOffKeepsVisitedOnes()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true), makeService(u"c"_s) });
    QCOMPARE(h.views.live, 2);
    QCOMPARE(h.protection(u"b"_s), Protection::KeepAlive);
    QCOMPARE(h.protection(u"a"_s), Protection::Active);
    h.select(u"c"_s);
    h.config.settings.memorySaver = false;
    h.sync();
    h.advance(60 * Minute);
    QCOMPARE(h.views.live, 3);

    h.config.settings.memorySaver = true;
    h.sync();
    h.advance(0);
    QVERIFY(h.asleep(u"a"_s));
    QVERIFY(h.manager->view(u"b"_s));
    QCOMPARE(h.view(u"b"_s)->questions, 0);

    h.service(u"b"_s).keepAlive = false;
    h.sync();
    h.advance(0);
    QVERIFY(h.asleep(u"b"_s));
    QCOMPARE(h.views.live, 1);
}

void LifecycleTest::busyAppsAreAskedOnlyWhenAboutToSleep()
{
    Background h;
    h.manager->popupOpened(u"a"_s);
    h.advance(30 * Minute);
    QCOMPARE(h.a()->questions, 0);
    QCOMPARE(h.view(u"b"_s)->questions, 0);
}

// ---- Protections ----------------------------------------------------------------------------------------------

void LifecycleTest::onlyWhatFallsAsleepByItselfIsAnnounced()
{
    Background h;
    const auto use = [&h]()
    {
        h.select(u"a"_s);
        h.view(u"a"_s)->reportCommit(Home);
        h.select(u"b"_s);
    };
    QVERIFY(h.manager->sleep(u"a"_s));
    Harness::pump();
    QVERIFY(h.asleep(u"a"_s));
    use();
    // All pages close for a moment, and nobody is to hear of it.
    QVERIFY(h.manager->reopenPages([] {}));
    Harness::pump();
    h.view(u"a"_s)->reportCommit(Home);
    QCOMPARE(h.dozedOff, QStringList());

    h.advance(10 * Minute);
    QCOMPARE(h.dozedOff, QStringList { u"a"_s });
    // Hidden and shown again it is still asleep, but this time by the user's hand.
    for (const bool shown : { false, true })
    {
        h.service(u"a"_s).enabled = shown;
        h.sync();
    }
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Sleeping);
    QCOMPARE(h.dozedOff.size(), 1);

    // For want of memory it goes earlier, and just as much by itself.
    use();
    h.manager->sleepOldest(0);
    Harness::pump();
    QCOMPARE(h.dozedOff, QStringList({ u"a"_s, u"a"_s }));

    // One that is hidden at that very moment does not sleep any more.
    use();
    QObject::connect(h.manager.get(), &ServiceManager::stateChanged, h.manager.get(), [&h](const QString& id)
    {
        if (!h.asleep(id)) { return; }
        h.service(id).enabled = false;
        h.manager->sync(h.config);
    });
    h.manager->sleepOldest(0);
    Harness::pump();
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Disabled);
    QCOMPARE(h.dozedOff.size(), 2);
}

void LifecycleTest::whenMemoryRunsShortTheOldestGoesFirst()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s), makeService(u"c"_s), makeService(u"d"_s) });
    const auto isShort = [&] { h.manager->sleepOldest(Minute); Harness::pump(); };
    for (const QString& id : { u"c"_s, u"b"_s, u"d"_s }) { h.advance(10 * Second); h.select(id); }
    for (const QString& id : h.manager->loadedIds()) { h.view(id)->reportCommit(Home.resolved(QUrl(id))); }

    // Unused for: a 20 s, c 10 s, b no time at all.
    h.advance(39 * Second);
    isShort();
    QCOMPARE(h.views.live, 4);
    h.view(u"a"_s)->reply = FakeWebView::Reply::Later;
    h.advance(20 * Second);
    isShort();
    QCOMPARE(h.view(u"a"_s)->questions, 1);
    isShort();
    QCOMPARE(h.view(u"a"_s)->questions, 1);
    QCOMPARE(h.view(u"c"_s)->questions + h.view(u"b"_s)->questions, 0); // One at a time.
    h.views.unanswered.takeFirst()(GuestState { true, false, 0, false });
    Harness::pump();
    QCOMPARE(h.closing, QStringList { u"a"_s });
    isShort();
    QCOMPARE(h.closing, (QStringList { u"a"_s, u"c"_s }));
    isShort();
    QCOMPARE(h.closing.size(), 2);                          // The last one has been unused for 59 s.
    h.advance(Second);
    isShort();
    QCOMPARE(h.closing, (QStringList { u"a"_s, u"c"_s, u"b"_s }));
    h.advance(5 * Minute);
    isShort();
    QCOMPARE(h.manager->loadedIds(), QStringList { u"d"_s }); // The open one never.

    h.select(u"a"_s);
    QVERIFY(h.manager->state(u"a"_s).woken);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home.resolved(QUrl(u"a"_s)) });
}

void LifecycleTest::aShortageClosesNothingThatIsHeld()
{
    // How many questions it takes, and whether the app is gone after that.
    const auto after = [](const std::function<void(Background&)>& prepare, qint64 unused = 2 * Minute)
    {
        Background h;
        FakeWebView* const page = h.a();
        page->reportCommit(Home);
        h.time += unused;
        prepare(h);
        const int before = page->questions;
        const QPointer<WebView> alive(page);
        h.manager->sleepOldest(Minute);
        const int asked = alive ? page->questions - before : -1;
        Harness::pump();
        return std::pair(asked, !h.manager->view(u"a"_s));
    };
    using Result = std::pair<int, bool>;
    QCOMPARE(after([](Background&) {}), Result(1, true));
    QCOMPARE(after([](Background&) {}, 59 * Second), Result(0, false));
    QCOMPARE(after([](Background& h) { h.config.settings.memorySaver = false; h.sync(); }), Result(0, false));
    QCOMPARE(after([](Background& h) { h.service(u"a"_s).keepAlive = true; h.sync(); }), Result(0, false));
    QCOMPARE(after([](Background& h) { h.manager->popupOpened(u"a"_s); }), Result(0, false));
    QCOMPARE(after([](Background& h) { h.manager->protectCapture(u"a"_s); }), Result(0, false));
    QCOMPARE(after([](Background& h) { h.a()->reportAudible(true); }), Result(0, false));
    QCOMPARE(after([](Background& h) { h.a()->reportAudible(true); h.a()->reportAudible(false); }), Result(0, false)); // A quiet passage.
    QCOMPARE(after([](Background& h) { h.a()->guest.draft = true; }), Result(1, false));
    QCOMPARE(after([](Background& h) { h.a()->guest.captures = 1; }), Result(1, false));
    QCOMPARE(after([](Background& h) { h.a()->guest.vetoesUnload = true; }), Result(1, false));
    QCOMPARE(after([](Background& h) { h.a()->guest = GuestState(); }), Result(1, false)); // It said nothing.
    QCOMPARE(after([](Background& h) { h.a()->reportUrl(QUrl(u"https://accounts.google.com/signin"_s)); }), Result(0, false)); // A session is renewed.

    QCOMPARE(after([](Background& h) { h.a()->guest.watching = true; }), Result(1, false)); // A film without sound.
    QCOMPARE(after([](Background& h) { h.a()->guest.sending = true; }), Result(1, false));

    // A page that objects is left alone for another minute, however short the memory is.
    Background h;
    h.a()->guest.draft = true;
    h.time += Minute;
    for (int i = 0; i < 24; ++i) { h.manager->sleepOldest(Minute); h.time += 5 * Second; }
    QCOMPARE(h.a()->questions, 2);
    h.a()->guest.draft = false;
    h.manager->sleepOldest(Minute);
    Harness::pump();
    QVERIFY(h.asleep(u"a"_s));
}

/** A page may only be slow because the computer is short of memory, and nobody knows what it holds. */
void LifecycleTest::aShortageTakesNoSilenceForConsent()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s), makeService(u"c"_s) });
    h.select(u"b"_s);
    h.select(u"c"_s);
    h.view(u"a"_s)->guest = GuestState();
    h.time += Minute;
    for (int i = 0; i < 9 * 12; ++i)
    {
        h.manager->sleepOldest(Minute);
        Harness::pump();
        h.time += 5 * Second;
    }
    QVERIFY(h.manager->view(u"a"_s));
    QCOMPARE(h.view(u"a"_s)->questions, 9);                 // Once a minute.
    QCOMPARE(h.closing, QStringList { u"b"_s });            // It has not kept the next one from going.

    // The same for one that has something to watch. Its time comes all the same, as if nobody had asked before.
    h.view(u"a"_s)->guest = { .answered = true, .watching = true };
    h.advance(Minute);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::itIsKnownWhetherAShortageCouldCloseAnything()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    QSignalSpy spare(h.manager.get(), &ServiceManager::spareAppsChanged);
    const auto told = [&] { QList<bool> all; for (const auto& one : std::exchange(static_cast<QList<QVariantList>&>(spare), {})) { all.append(one.first().toBool()); } return all; };
    h.sync();
    QCOMPARE(told(), QList<bool>());
    h.select(u"b"_s);
    QCOMPARE(told(), QList<bool> { true });
    h.service(u"a"_s).keepAlive = true;
    h.sync();
    QCOMPARE(told(), QList<bool> { false });
    h.service(u"a"_s).keepAlive = false;
    h.sync();
    QCOMPARE(told(), QList<bool> { true });
    h.view(u"a"_s)->reportAudible(true);
    QCOMPARE(told(), QList<bool> { false });
    h.view(u"a"_s)->reportAudible(false);
    QCOMPARE(told(), QList<bool> { true });
    h.config.settings.memorySaver = false;
    h.sync();
    QCOMPARE(told(), QList<bool> { false });
    h.config.settings.memorySaver = true;
    h.sync();
    QVERIFY(h.manager->sleep(u"a"_s));
    Harness::pump();
    QCOMPARE(told(), (QList<bool> { true, false }));
}

void LifecycleTest::draftProtectsUntilItIsGone()
{
    Background h;
    h.a()->guest.draft = true;
    h.advance(10 * Minute);
    QCOMPARE(h.a()->questions, 1);
    QCOMPARE(h.protection(u"a"_s), Protection::Draft);
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Protected);
    h.advance(10 * Minute - 1);
    QCOMPARE(h.a()->questions, 1); // A confirmed draft gets another whole idle period.
    h.advance(1);
    QCOMPARE(h.a()->questions, 2);
    QVERIFY(h.manager->view(u"a"_s));

    h.a()->guest.draft = false;
    h.advance(10 * Minute);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::unloadVetoProtectsUntilItIsGone()
{
    Background h;
    h.a()->guest.vetoesUnload = true;
    h.advance(10 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::UnloadVeto);
    h.sync();
    h.advance(10 * Minute - 1);
    QCOMPARE(h.a()->questions, 1);
    h.a()->guest.vetoesUnload = false;
    h.advance(1);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::liveCaptureProtectsAndEndsWithAGracePeriod()
{
    Background h;
    h.a()->guest.captures = 2;
    h.advance(10 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::Capture);
    h.a()->guest.captures = 0;
    h.advance(10 * Minute);
    QCOMPARE(h.a()->questions, 2);
    QCOMPARE(h.protection(u"a"_s), Protection::Capture); // The call may be moving to another device.
    h.advance(45 * Second - 1);
    QVERIFY(h.manager->view(u"a"_s));
    h.advance(1);
    QCOMPARE(h.idleProfiles, QStringList { u"a"_s });

    // The same, but the call did go on.
    h.select(u"a"_s);
    h.select(u"b"_s);
    h.a()->guest.captures = 1;
    h.advance(10 * Minute);
    h.a()->guest.captures = 0;
    h.advance(10 * Minute);
    h.a()->guest.captures = 1;
    h.advance(45 * Second);
    QCOMPARE(h.protection(u"a"_s), Protection::Capture);
    QVERIFY(h.manager->view(u"a"_s));

    // Nonsense from the page only ever delays, and never overflows into "no capture".
    h.a()->guest.captures = std::numeric_limits<int>::max();
    h.advance(10 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::Capture);
    h.a()->guest.captures = -5;
    h.advance(10 * Minute);
    h.advance(45 * Second);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::aGrantDelaysSleepForTheGracePeriod()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    h.manager->protectCapture(u"a"_s);
    h.manager->protectCapture(u"b"_s); // Not loaded: nothing to protect.
    h.manager->protectCapture(u"missing"_s);
    QCOMPARE(h.protection(u"b"_s), Protection::None);
    h.select(u"b"_s);
    QCOMPARE(h.protection(u"a"_s), Protection::Capture);

    h.changed.clear();
    h.advance(45 * Second);
    QCOMPARE(h.protection(u"a"_s), Protection::None);
    QCOMPARE(h.changed, QStringList { u"a"_s }); // The end of the grace period is announced on its own.

    h.advance(10 * Minute - 45 * Second - 1);
    QVERIFY(h.manager->view(u"a"_s));
    h.manager->protectCapture(u"a"_s);
    h.advance(1);
    QCOMPARE(h.protection(u"a"_s), Protection::Capture);
    h.advance(45 * Second - 2);
    QVERIFY(h.manager->view(u"a"_s));
    h.advance(1);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::popupsProtectTheirOpener()
{
    Background h;
    h.manager->popupOpened(u"a"_s);
    h.manager->popupOpened(u"a"_s);
    h.manager->popupOpened(u"missing"_s);
    h.advance(10 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::Popup);
    h.manager->popupClosed(u"a"_s);
    h.advance(0);
    QCOMPARE(h.protection(u"a"_s), Protection::Popup);
    h.manager->popupClosed(u"a"_s);
    h.manager->popupClosed(u"missing"_s);
    h.advance(0);
    QVERIFY(h.asleep(u"a"_s));

    // One close too many must not cancel out the next popup.
    h.manager->popupClosed(u"a"_s);
    h.select(u"a"_s);
    h.manager->popupOpened(u"a"_s);
    h.select(u"b"_s);
    h.advance(10 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::Popup);
}

void LifecycleTest::soundProtectsAndQuietPassagesAreBridged()
{
    Background h;
    h.a()->reportAudible(true);
    QCOMPARE(h.protection(u"a"_s), Protection::Media);
    h.advance(20 * Minute);
    QVERIFY(h.manager->view(u"a"_s));
    QCOMPARE(h.a()->questions, 0);

    h.a()->reportAudible(false);
    h.advance(44 * Second);
    QCOMPARE(h.protection(u"a"_s), Protection::Media);
    h.a()->reportAudible(true);
    h.advance(20 * Minute);
    QVERIFY(h.manager->view(u"a"_s));

    h.a()->reportAudible(false);
    h.advance(45 * Second);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::navigationForgetsWhatTheOldPageSaid()
{
    Background h;
    h.a()->guest.draft = true;
    h.advance(10 * Minute);
    h.manager->protectCapture(u"a"_s);
    QCOMPARE(h.protection(u"a"_s), Protection::Capture);
    h.a()->guest.draft = false;
    h.a()->reportCommit(QUrl(u"https://mail.example.com/new"_s));
    QCOMPARE(h.protection(u"a"_s), Protection::None);
    h.advance(0);
    QVERIFY(h.asleep(u"a"_s));

    // An in-page navigation keeps the document and therefore the draft.
    h.select(u"a"_s);
    h.select(u"b"_s);
    h.a()->guest.draft = true;
    h.advance(10 * Minute);
    h.a()->reportUrl(QUrl(u"https://mail.example.com/new#sent"_s));
    QCOMPARE(h.protection(u"a"_s), Protection::Draft);

    // The answer of a document that has gone says nothing about the next one.
    h.a()->reply = FakeWebView::Reply::Later;
    h.advance(10 * Minute);
    QCOMPARE(h.views.unanswered.size(), 1);
    h.a()->reportCommit(QUrl(u"https://mail.example.com/other"_s));
    QCOMPARE(h.views.unanswered.size(), 2);
    h.views.unanswered.takeFirst()(GuestState { true, true, 0, false });
    QCOMPARE(h.protection(u"a"_s), Protection::None);
    QVERIFY(h.manager->view(u"a"_s));
    h.views.unanswered.takeFirst()(GuestState { true, false, 0, false });
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::returningForgetsWhatThePageSaid()
{
    Background h;
    h.a()->guest.draft = true;
    h.advance(10 * Minute);
    h.select(u"a"_s);
    h.a()->guest.draft = false;
    h.select(u"b"_s);
    QCOMPARE(h.protection(u"a"_s), Protection::None);
    h.advance(10 * Minute - 1);
    QCOMPARE(h.a()->questions, 1);
    h.advance(1);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::changesWhileThePageIsAskedAreRespected()
{
    const GuestState clear { true, false, 0, false };
    const QList<std::pair<const char*, std::function<void(Background&)>>> changes {
        { "selected", [](Background& h) { h.select(u"a"_s); } },
        { "pinned", [](Background& h) { h.service(u"a"_s).keepAlive = true; h.sync(); } },
        { "saver off", [](Background& h) { h.config.settings.memorySaver = false; h.sync(); } },
        { "popup", [](Background& h) { h.manager->popupOpened(u"a"_s); } },
        { "sound", [](Background& h) { h.a()->reportAudible(true); } },
        { "sound just ended", [](Background& h) { h.a()->reportAudible(true); h.a()->reportAudible(false); } },
        { "capture granted", [](Background& h) { h.manager->protectCapture(u"a"_s); } },
    };
    for (const auto& [name, change] : changes)
    {
        Background h;
        h.a()->reply = FakeWebView::Reply::Later;
        h.advance(10 * Minute);
        QCOMPARE(h.views.unanswered.size(), 1);
        change(h);
        h.views.unanswered.takeFirst()(clear);
        Harness::pump();
        QVERIFY2(h.manager->view(u"a"_s), name);
        QCOMPARE(h.views.live, 2);
    }
}

// ---- Hung pages -----------------------------------------------------------------------------------------------

/** One of its frames hangs. The others have answered, and what they hold would be lost. */
void LifecycleTest::whatAPartOfThePageSaidCounts()
{
    for (const auto& [guest, why] : { std::pair(GuestState { false, true, 0, false }, Protection::Draft), std::pair(GuestState { false, false, 1, false }, Protection::Capture),
                                      std::pair(GuestState { false, false, 0, true }, Protection::UnloadVeto) })
    {
        Background h;
        h.a()->guest = guest;
        h.time += Minute;
        for (int i = 0; i < 5; ++i) { h.manager->sleepOldest(Minute); h.time += Minute; }
        QVERIFY(h.manager->view(u"a"_s));
        h.advance(60 * Minute);
        h.advance(60 * Minute);
        QVERIFY(h.manager->view(u"a"_s));
        QCOMPARE(h.protection(u"a"_s), why);
        QVERIFY(h.manager->sleep(u"a"_s));
        Harness::pump();
        QCOMPARE(h.refusals, QList<Protection> { why });
        QVERIFY(h.manager->view(u"a"_s));
    }
}

/** The page would take its upload with it. */
void LifecycleTest::anAppThatWasGivenAFileStaysAwake()
{
    Background h;
    h.a()->guest.sending = true;
    for (int i = 0; i < 6; ++i) { h.advance(10 * Minute); }
    QCOMPARE(h.a()->questions, 6);
    QCOMPARE(h.protection(u"a"_s), Protection::None);       // Nothing that the panel would have to explain.
    h.a()->guest.sending = false;
    h.advance(10 * Minute);
    QVERIFY(h.asleep(u"a"_s));

    h.select(u"a"_s);
    h.select(u"b"_s);
    h.a()->guest.sending = true;
    QVERIFY(h.manager->sleep(u"a"_s));                      // Who says "Sleep" means it.
    QVERIFY(h.asleep(u"a"_s));
}

// ---- Signed out -----------------------------------------------------------------------------------------------

const QUrl SignIn(u"https://accounts.google.com/v3/signin?flow=1"_s);

/** "a" is pinned and in the background, as after a start with "b" selected. */
struct Pinned : Harness
{
    Pinned() : Harness({ makeService(u"b"_s), makeService(u"a"_s, Home, true) }) { view(u"b"_s)->reportCommit(Home); }
    FakeWebView* a() const { return view(u"a"_s); }
};

void LifecycleTest::signedOutAppsAreNotKeptAwake()
{
    Pinned h;
    h.a()->reportCommit(Home);
    h.advance(60 * Minute);
    QVERIFY(h.a()); // Signed in: pinned means pinned.
    QVERIFY(!h.manager->state(u"a"_s).signedOut);

    h.a()->reportCommit(SignIn);
    QVERIFY(h.manager->state(u"a"_s).signedOut);
    QCOMPARE(h.protection(u"a"_s), Protection::None);
    h.advance(2 * Minute - 1);
    QVERIFY(h.a());
    h.advance(1);
    QVERIFY(h.asleep(u"a"_s));
    QVERIFY(h.manager->state(u"a"_s).signedOut); // Still says why it is quiet.
    QCOMPARE(h.idleProfiles, QStringList { u"a"_s });

    // Neither time nor a settings change starts it again. Only the user does, at an address that has not expired.
    h.config.settings.notificationsEnabled = false;
    h.sync();
    h.advance(60 * Minute);
    h.manager->retryFailed();
    QVERIFY(h.asleep(u"a"_s));
    h.select(u"a"_s);
    QCOMPARE(h.a()->loads, QList<QUrl> { Home });
}

void LifecycleTest::aSessionRenewalIsNotCutShort()
{
    Pinned h;
    h.a()->reportCommit(Home);
    h.advance(60 * Minute);
    for (int i = 0; i < 5; ++i)
    {
        h.a()->reportCommit(SignIn);
        h.advance(90 * Second);
        QVERIFY(h.a());
        h.a()->reportCommit(Home);
        h.advance(60 * Minute);
        QCOMPARE(h.protection(u"a"_s), Protection::KeepAlive);
    }
    QCOMPARE(h.a()->questions, 0);
    QCOMPARE(h.views.created, 2);
    // Moving between the pages of one sign-in does not buy more time.
    h.a()->reportCommit(SignIn);
    h.advance(90 * Second);
    h.a()->reportCommit(QUrl(u"https://login.live.com/x"_s));
    h.advance(30 * Second);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::signingInMakesAnAppPinnedAgain()
{
    Pinned h;
    h.a()->reportCommit(SignIn);
    h.advance(10 * Minute);
    QVERIFY(h.asleep(u"a"_s));
    h.select(u"a"_s);
    h.a()->reportCommit(SignIn);
    h.advance(60 * Minute);
    QVERIFY(h.a()); // On screen: the user may take as long as they like.
    h.a()->reportCommit(Home);
    h.select(u"b"_s);
    QCOMPARE(h.protection(u"a"_s), Protection::KeepAlive);
    h.advance(60 * Minute);
    QVERIFY(h.a());

    // Another address is another app: what was known about the old one is void.
    h.a()->reportCommit(SignIn);
    h.service(u"a"_s).url = QUrl(u"https://other.example/"_s);
    h.sync();
    QVERIFY(!h.manager->state(u"a"_s).signedOut);
}

void LifecycleTest::aHalfTypedSignInIsKept()
{
    // Someone fetches the code from another app in the middle of signing in.
    Background h;
    h.a()->reportCommit(SignIn);
    h.a()->guest.draft = true;
    h.advance(30 * Minute);
    QVERIFY(h.a());
    QCOMPARE(h.protection(u"a"_s), Protection::Draft);
    h.a()->guest.draft = false;
    h.advance(30 * Minute);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::aSignInPageIsNotTheAppsOwnSite()
{
    Harness h({ makeService(u"a"_s) });
    h.view(u"a"_s)->reportCommit(SignIn); // The server sent the home address there.
    QCOMPARE(h.manager->landingUrl(u"a"_s), QUrl());
}

void LifecycleTest::hungPageIsAskedTwiceThenClosed()
{
    Background h;
    h.a()->guest = GuestState {};
    h.advance(10 * Minute);
    QCOMPARE(h.a()->questions, 1);
    h.advance(10 * Minute - 1);
    QVERIFY(h.manager->view(u"a"_s));
    QCOMPARE(h.a()->questions, 1);
    h.advance(1);
    QVERIFY(h.asleep(u"a"_s));
    QCOMPARE(h.views.live, 1);
}

/** An advertisement hangs, and the frames beside it have answered. */
void LifecycleTest::whatIsHeardBesideAHungFrameCounts()
{
    const std::pair<GuestState, Protection> cases[] {
        { { false, true, 0, false }, Protection::Draft },
        { { false, false, 1, false }, Protection::Capture },
        { { false, false, 0, true }, Protection::UnloadVeto },
    };
    for (const auto& [guest, why] : cases)
    {
        Background h;
        h.a()->guest = guest;
        for (int round = 1; round <= 5; ++round)
        {
            h.advance(10 * Minute);
            QVERIFY(h.a());
            QCOMPARE(h.a()->questions, round);
            QCOMPARE(h.protection(u"a"_s), why);
        }
        QVERIFY(h.manager->sleep(u"a"_s));
        QVERIFY(h.a());
        QCOMPARE(h.refusals, QList<Protection> { why });

        // The frame that holds it hangs as well: what it said last still counts, also for "Sleep now".
        h.a()->guest = GuestState {};
        for (int round = 1; round <= 10; ++round)
        {
            h.advance(10 * Minute);
            QVERIFY(h.a());
            QCOMPARE(h.protection(u"a"_s), why);
        }
        QVERIFY(h.manager->sleep(u"a"_s));
        QVERIFY(h.a());
        QCOMPARE(h.refusals, (QList<Protection> { why, why }));

        // Another document holds nothing yet. It is a hung page like any other: asked twice, then closed.
        h.a()->reportCommit(QUrl(u"https://mail.example.com/next"_s));
        h.advance(10 * Minute);
        h.advance(10 * Minute);
        QVERIFY(h.asleep(u"a"_s));
    }
}

void LifecycleTest::aPageThatRecoversIsNotClosed()
{
    Background h;
    h.a()->guest = GuestState {};
    h.advance(10 * Minute);
    h.a()->guest = GuestState { true, false, 1, false };
    h.advance(10 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::Capture);
    h.a()->guest = GuestState { true, false, 0, false };    // The call is over, and a moment later the page is asked again.
    h.advance(10 * Minute);
    h.a()->guest = GuestState {};
    h.advance(1 * Minute);
    QVERIFY(h.manager->view(u"a"_s)); // Counting starts again after a real answer.
    h.advance(10 * Minute);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::aViewThatNeverCallsBackCannotStay()
{
    Background h;
    h.a()->reply = FakeWebView::Reply::Later;
    h.advance(10 * Minute);
    h.advance(1 * Minute);
    QCOMPARE(h.a()->questions, 1);
    h.advance(10 * Minute);
    QCOMPARE(h.a()->questions, 2);
    h.advance(1 * Minute);
    QVERIFY(h.asleep(u"a"_s));
    QCOMPARE(h.views.live, 1);
    for (const FakeWebViews::Callback& late : h.views.unanswered) { late(GuestState { true, true, 1, true }); }
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::aPageThatNeverAnswersCannotReloadItselfAwake()
{
    Background h;
    h.a()->guest = GuestState {};
    h.advance(10 * Minute);
    for (int minute = 1; minute < 10; ++minute)
    {
        h.advance(1 * Minute);
        h.a()->reportCommit(Home);
    }
    QVERIFY(h.manager->view(u"a"_s));
    h.advance(1 * Minute);
    QVERIFY(h.asleep(u"a"_s));

    // Nor by never standing still long enough to answer.
    h.select(u"a"_s);
    h.select(u"b"_s);
    h.a()->reply = FakeWebView::Reply::Later;
    for (int second = 0; second < 21 * 60 && h.manager->view(u"a"_s); ++second)
    {
        h.a()->reportCommit(Home);
        h.advance(1 * Second);
    }
    QVERIFY(h.asleep(u"a"_s));
}

// ---- Sleep now ------------------------------------------------------------------------------------------------

void LifecycleTest::sleepNow()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true), makeService(u"c"_s) });
    QVERIFY(!h.manager->sleep(u"a"_s)); // The selected app never sleeps, not even when forced.
    QVERIFY(!h.manager->sleep(u"a"_s, true));
    QVERIFY(!h.manager->sleep(u"c"_s));
    QVERIFY(!h.manager->sleep(u"missing"_s));

    QVERIFY(h.manager->sleep(u"b"_s)); // A pinned one may sleep: the user asked.
    Harness::pump();
    QVERIFY(h.asleep(u"b"_s));
    QVERIFY(h.manager->state(u"b"_s).manuallySlept);
    QCOMPARE(h.idleProfiles, QStringList { u"b"_s });

    // A pinned app stays asleep until it is selected.
    h.sync();
    h.config.settings.memorySaver = false;
    h.sync();
    h.manager->retryFailed();
    QCOMPARE(h.views.created, 2);
    h.select(u"b"_s);
    QCOMPARE(h.views.created, 3);
    QVERIFY(!h.manager->state(u"b"_s).manuallySlept);
}

void LifecycleTest::sleepNowIsRefusedWhilePopupsAreOpen()
{
    Background h;
    h.manager->popupOpened(u"a"_s);
    QVERIFY(!h.manager->sleep(u"a"_s));
    QCOMPARE(h.a()->questions, 0);
    QVERIFY(!h.manager->state(u"a"_s).manuallySlept);
    h.manager->popupClosed(u"a"_s);
    QVERIFY(h.manager->sleep(u"a"_s));
    QVERIFY(h.asleep(u"a"_s));

    h.select(u"a"_s);
    h.select(u"b"_s);
    h.manager->popupOpened(u"a"_s);
    QVERIFY(h.manager->sleep(u"a"_s, true));
    QVERIFY(h.asleep(u"a"_s));
    h.manager->popupClosed(u"a"_s);

    // A popup that opens while the page is being asked counts as well.
    h.select(u"a"_s);
    h.select(u"b"_s);
    h.a()->reply = FakeWebView::Reply::Later;
    QVERIFY(h.manager->sleep(u"a"_s));
    h.manager->popupOpened(u"a"_s);
    h.views.unanswered.takeFirst()(GuestState { true, false, 0, false });
    QVERIFY(h.manager->view(u"a"_s));
    QCOMPARE(h.protection(u"a"_s), Protection::Popup);
    QCOMPARE(h.refusals, QList<Protection> { Protection::Popup });
}

void LifecycleTest::sleepNowIsRefusedWhenSomethingWouldBeLost()
{
    const std::pair<GuestState, Protection> cases[] {
        { { true, false, 1, false }, Protection::Capture },
        { { true, true, 0, false }, Protection::Draft },
        { { true, true, 2, true }, Protection::Capture }, // The first reason, not the last.
    };
    for (const auto& [guest, why] : cases)
    {
        for (const bool pinned : { false, true })
        {
            Background h;
            h.service(u"a"_s).keepAlive = pinned;
            h.sync();
            h.a()->guest = guest;
            QVERIFY(h.manager->sleep(u"a"_s));
            QVERIFY(h.manager->view(u"a"_s));
            QCOMPARE(h.refusals, QList<Protection> { why });
            QCOMPARE(h.protection(u"a"_s), why); // Also for a pinned one: this is why there is no "Sleep".
            QVERIFY(!h.manager->state(u"a"_s).manuallySlept);
            QVERIFY(h.manager->sleep(u"a"_s));
            QCOMPARE(h.refusals.size(), 2); // Every try is answered, not only the first.

            // Nothing is asked for in the meantime, and what is shown does not outlive its reason.
            h.a()->guest = GuestState { true, false, 0, false };
            QCOMPARE(h.a()->questions, 2);
            if (pinned)
            {
                h.advance(10 * Minute);
                QCOMPARE(h.a()->questions, 3);
                QCOMPARE(h.protection(u"a"_s), Protection::KeepAlive);
                h.advance(60 * Minute);
                QCOMPARE(h.a()->questions, 3);
            }
            QVERIFY(h.manager->sleep(u"a"_s));
            QVERIFY(h.asleep(u"a"_s));
            QCOMPARE(h.refusals.size(), 2);
        }
    }

    // The microphone was granted a moment ago, and the page has nothing to show for it yet.
    Background h;
    h.manager->protectCapture(u"a"_s);
    QVERIFY(h.manager->sleep(u"a"_s));
    QCOMPARE(h.refusals, QList<Protection> { Protection::Capture });
    h.advance(45 * Second);
    QVERIFY(h.manager->sleep(u"a"_s));
    QVERIFY(h.asleep(u"a"_s));

    // Without the memory saver nothing sleeps by itself, but the reason is looked at again all the same.
    h.select(u"a"_s);
    h.select(u"b"_s);
    h.config.settings.memorySaver = false;
    h.sync();
    h.a()->guest.captures = 1;
    QVERIFY(h.manager->sleep(u"a"_s));
    h.a()->guest = GuestState {}; // Too busy to answer: that proves nothing.
    h.advance(10 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::Capture);
    h.a()->guest = GuestState { true, false, 0, false };
    h.advance(10 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::None);
    QVERIFY(h.manager->view(u"a"_s));
}

void LifecycleTest::sleepNowRespectsAnUnloadVeto()
{
    Background h;
    h.a()->guest.vetoesUnload = true;
    QVERIFY(h.manager->sleep(u"a"_s));
    QVERIFY(h.manager->view(u"a"_s));
    QCOMPARE(h.protection(u"a"_s), Protection::UnloadVeto);
    QVERIFY(!h.manager->state(u"a"_s).manuallySlept);
    h.a()->guest.vetoesUnload = false;
    QVERIFY(h.manager->sleep(u"a"_s));
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::sleepNowClosesAHungPage()
{
    Background h;
    h.a()->guest = GuestState {};
    QVERIFY(h.manager->sleep(u"a"_s));
    Harness::pump();
    QVERIFY(h.asleep(u"a"_s));
    QCOMPARE(h.views.live, 1);

    // Even when the view itself never calls back.
    h.select(u"a"_s);
    h.select(u"b"_s);
    h.a()->reply = FakeWebView::Reply::Later;
    QVERIFY(h.manager->sleep(u"a"_s));
    QVERIFY(h.manager->view(u"a"_s));
    h.advance(5 * Second);
    QVERIFY(h.asleep(u"a"_s));
    QVERIFY(h.manager->state(u"a"_s).manuallySlept);
}

void LifecycleTest::sleepNowTakesOverAnIdleQuestion()
{
    Background h;
    h.a()->reply = FakeWebView::Reply::Later;
    h.advance(10 * Minute);
    QVERIFY(h.manager->sleep(u"a"_s));
    QVERIFY(h.manager->sleep(u"a"_s));
    QCOMPARE(h.a()->questions, 1);
    h.views.unanswered.takeFirst()(GuestState { true, true, 0, false });
    QCOMPARE(h.refusals, QList<Protection> { Protection::Draft }); // Idle would have said nothing.
    QVERIFY(h.manager->sleep(u"a"_s));
    h.views.unanswered.takeFirst()(GuestState { true, false, 0, false });
    QVERIFY(h.asleep(u"a"_s));
    QVERIFY(h.manager->state(u"a"_s).manuallySlept);
}

void LifecycleTest::sleepNowFollowsThePageToItsNextDocument()
{
    Background h;
    h.a()->reply = FakeWebView::Reply::Later;
    QVERIFY(h.manager->sleep(u"a"_s));
    h.a()->reportCommit(QUrl(u"https://mail.example.com/next"_s));
    QCOMPARE(h.a()->questions, 2);
    h.views.unanswered.takeFirst()(GuestState { true, false, 0, false });
    QVERIFY(h.manager->view(u"a"_s));
    // Moving on does not buy more time either.
    h.advance(4 * Second);
    h.a()->reportCommit(QUrl(u"https://mail.example.com/again"_s));
    h.advance(1 * Second);
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::selectingCancelsSleepNow()
{
    Background h;
    h.a()->reply = FakeWebView::Reply::Later;
    QVERIFY(h.manager->sleep(u"a"_s));
    h.select(u"a"_s);
    h.views.unanswered.takeFirst()(GuestState { true, false, 0, false });
    h.advance(1 * Minute);
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);
    QCOMPARE(h.manager->activeView(), h.views.at(0));
}

// ---- Failures -------------------------------------------------------------------------------------------------

void LifecycleTest::networkFailuresBackOff()
{
    Harness h({ makeService(u"a"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    page->reportCommit(Home);
    int loads = 1;
    for (const qint64 delay : { 5, 15, 30, 60, 120, 300, 600, 600 })
    {
        page->reportFailure(LoadFailure::Network, u"No connection"_s);
        QCOMPARE(h.status(u"a"_s), ServiceStatus::Error);
        QCOMPARE(h.manager->state(u"a"_s).error, u"No connection"_s);
        h.advance(delay * Second - 1);
        QCOMPARE(page->loads.size(), loads);
        h.advance(1);
        QCOMPARE(page->loads.size(), ++loads);
        QVERIFY(h.manager->state(u"a"_s).error.isEmpty());
    }
    page->reportCommit(Home); // A page that loads starts the waiting over.
    h.advance(60 * Minute);
    QCOMPARE(page->loads.size(), loads);
    page->reportFailure(LoadFailure::Network, QString());
    QVERIFY(!h.manager->state(u"a"_s).error.isEmpty());
    h.advance(5 * Second);
    QCOMPARE(page->loads.size(), loads + 1);
    QCOMPARE(h.views.created, 1);
}

void LifecycleTest::noRetryIsAReload()
{
    // A reload sends the form again that led to the page, such as an order. Only the user may do that.
    const QUrl order(u"https://mail.example.com/order"_s);
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    page->reportFailure(LoadFailure::Network, u"No connection"_s);
    page->reportCommit(QUrl(u"about:blank"_s)); // The engine's own error page is not a recovery.
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Error);
    h.advance(5 * Second);
    QCOMPARE(page->loads, (QList<QUrl> { Home, Home }));

    // Whichever way it is tried again: after a while, because the network is back, or because somebody comes to look.
    const auto fail = [&] { page->reportCommit(order); page->reportFailure(LoadFailure::Other, u"Error 500"_s); };
    fail();
    h.advance(10 * Minute);
    QCOMPARE(page->loads, (QList<QUrl> { Home, Home, order }));
    fail();
    h.manager->retryFailed();
    QCOMPARE(page->loads, (QList<QUrl> { Home, Home, order, order }));
    fail();
    h.select(u"b"_s);
    h.select(u"a"_s);
    QCOMPARE(page->loads, (QList<QUrl> { Home, Home, order, order, order }));
    QCOMPARE(page->reloads + page->hardReloads, 0);
}

void LifecycleTest::aProfileInUseIsTriedAgainSoon()
{
    // A backup or a virus scanner is done with it after a moment. It is not the network that is missing.
    Harness h({ makeService(u"a"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    int loads = 1;
    for (const qint64 delay : { 5, 15, 30 })
    {
        page->reportFailure(LoadFailure::InUse, u"In use"_s);
        QCOMPARE(h.manager->state(u"a"_s).error, u"In use"_s);
        QVERIFY(!h.manager->state(u"a"_s).offline);
        h.advance(delay * Second - 1);
        QCOMPARE(page->loads.size(), loads);
        h.advance(1);
        QCOMPARE(page->loads.size(), ++loads);
    }
}

void LifecycleTest::otherFailuresAreRetriedEveryTenMinutes()
{
    Harness h({ makeService(u"a"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    page->reportCommit(Home);
    for (const LoadFailure kind : { LoadFailure::Certificate, LoadFailure::Redirects, LoadFailure::Other })
    {
        page->reloads = 0;
        page->loads.clear();
        page->reportFailure(LoadFailure::Network, u"First"_s);
        page->reportFailure(kind, u"Then this"_s); // Replaces the retry of the first failure.
        QCOMPARE(h.manager->state(u"a"_s).reason, kind);
        QVERIFY(!h.manager->state(u"a"_s).offline);
        h.advance(10 * Minute - 1000);
        QCOMPARE(page->loads.size(), 0);
        QCOMPARE(h.status(u"a"_s), ServiceStatus::Error);
        h.advance(1000);
        QCOMPARE(page->loads.size(), 1);
        page->reportFailure(kind, u"Still"_s); // As patient the second time.
        h.advance(10 * Minute - 1000);
        QCOMPARE(page->loads.size(), 1);
        h.advance(1000);
        QCOMPARE(page->loads.size(), 2);
        QVERIFY(h.manager->state(u"a"_s).error.isEmpty());
        page->reportCommit(Home);
        h.advance(60 * Minute);
        QCOMPARE(page->loads.size(), 2); // It is there now.
        QCOMPARE(page->reloads, 0);

        page->reportFailure(kind, u"Again"_s);
        h.manager->reloadActive(false); // The user does not have to wait.
        QCOMPARE(page->reloads, 1);
        page->reportCommit(Home);
    }
    page->reportFailure(LoadFailure::Certificate, u"Bad certificate"_s);
    h.manager->reloadActive(true);
    QCOMPARE(page->hardReloads, 1);
}

void LifecycleTest::aRefusedBrowserIsSaidOfTheFirstPageAlone()
{
    const auto isRefused = [](const Harness& h, const QString& id = u"a"_s)
    {
        const ServiceState state = h.manager->state(id);
        return state.status == ServiceStatus::Error && state.reason == LoadFailure::Refused && !state.offline;
    };
    {
        Harness h({ makeService(u"a"_s) });
        h.view(u"a"_s)->reportCommit(Home);
        QVERIFY(h.manager->activeView());
        h.view(u"a"_s)->reportRefusal();
        QVERIFY(isRefused(h));
        QCOMPARE(h.manager->state(u"a"_s).error, u"The site answered with error 403."_s);
        QVERIFY(!h.manager->activeView());                  // So that it is read.
        // The check has passed after all.
        h.view(u"a"_s)->reportLoading(true);
        h.view(u"a"_s)->reportCommit(Home);
        QVERIFY(h.manager->activeView());
        QCOMPARE(h.manager->state(u"a"_s).error, QString());
        h.view(u"a"_s)->reportRefusal();                    // That one is no longer the first.
        QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);
    }
    {
        Harness h({ makeService(u"a"_s) });
        h.view(u"a"_s)->reportCommit(QUrl(u"https://mail.example.com/login"_s)); // Where the site has sent it.
        h.view(u"a"_s)->reportRefusal();
        QVERIFY(isRefused(h));
    }
    {
        Harness h({ makeService(u"a"_s) });
        h.view(u"a"_s)->reportCommit(SignIn);               // Another site's.
        h.view(u"a"_s)->reportRefusal();
        QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);
    }
    {
        Harness h({ makeService(u"a"_s) });
        h.view(u"a"_s)->reportCommit(Home);
        h.view(u"a"_s)->reportLoading(true);
        h.view(u"a"_s)->reportCommit(QUrl(u"https://mail.example.com/admin"_s));
        h.view(u"a"_s)->reportRefusal();
        QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);
    }
    {
        // The same before the first page has loaded to its end: an engine can take both for one load.
        Harness h({ makeService(u"a"_s) });
        h.view(u"a"_s)->reportLoading(true);
        h.view(u"a"_s)->reportCommit(Home);
        h.view(u"a"_s)->reportNavigating(QUrl(u"https://mail.example.com/admin"_s));
        h.view(u"a"_s)->reportLoading(false);
        h.view(u"a"_s)->reportRefusal();
        QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);
    }
    {
        // Nor the page at which an app wakes up, if that is another one.
        Background h;
        h.a()->reportUrl(QUrl(u"https://mail.example.com/deep"_s));
        h.advance(10 * Minute);
        QVERIFY(h.asleep(u"a"_s));
        h.select(u"a"_s);
        h.a()->reportCommit(QUrl(u"https://mail.example.com/deep"_s));
        h.a()->reportRefusal();
        QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);
    }
    {
        Harness h({ makeService(u"a"_s) });
        h.view(u"a"_s)->reportFailure(LoadFailure::Network, u"No connection"_s); // And nothing has come yet.
        h.advance(Minute);
        h.view(u"a"_s)->reportCommit(Home);
        h.view(u"a"_s)->reportRefusal();
        QVERIFY(isRefused(h));
    }
}

void LifecycleTest::aRefusalIsNotTriedAgainByItself()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    const auto refuse = [&]
    {
        page->reportLoading(true);
        page->reportCommit(Home);
        page->reportRefusal();
        return h.manager->state(u"a"_s).reason == LoadFailure::Refused;
    };
    QVERIFY(refuse());
    QVERIFY(h.manager->state(u"a"_s).givenUp);
    h.advance(60 * Minute);
    QCOMPARE(page->loads.size(), 1);
    QCOMPARE(page->reloads, 0);

    // But when the computer has just woken, and when the app is opened again. Never with load(): with a part after '#' that is a jump within the page.
    h.manager->retryFailed();
    QCOMPARE(page->reloads, 1);
    QCOMPARE(h.manager->state(u"a"_s).reason, LoadFailure::Other);
    QVERIFY(refuse());                                      // It is its first page still.
    h.select(u"b"_s);
    h.select(u"a"_s);
    QCOMPARE(page->reloads, 2);
    QVERIFY(refuse());
    QCOMPARE(page->loads.size(), 1);
}

/** It may have a link that helps, or the words of a company's filter. */
void LifecycleTest::whoTriesARefusedPageAgainSeesItself()
{
    for (const bool isHome : { true, false })
    {
        Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
        const auto refuse = [&]
        {
            h.view(u"a"_s)->reportLoading(true);
            h.view(u"a"_s)->reportCommit(Home);
            h.view(u"a"_s)->reportRefusal();
            return h.manager->state(u"a"_s).reason == LoadFailure::Refused;
        };
        QVERIFY(refuse());
        if (isHome) { h.manager->goHome(); }
        else { h.manager->reloadActive(false); }
        QCOMPARE(h.view(u"a"_s)->reloads, 1);
        QCOMPARE(h.view(u"a"_s)->loads.size(), 1);
        QVERIFY(!refuse());
        QVERIFY(h.manager->activeView());
        h.manager->reloadActive(false);
        QVERIFY(!refuse());

        // After a sleep nobody remembers.
        h.select(u"b"_s);
        h.advance(10 * Minute);
        QVERIFY(!h.manager->view(u"a"_s));
        h.select(u"a"_s);
        QVERIFY(refuse());
    }
}

void LifecycleTest::aRefusedAppIsAskedForAtItsAddress_data()
{
    QTest::addColumn<std::function<void(ServiceManager&)>>("again");
    const auto row = [](const char* name, std::function<void(ServiceManager&)> again) { QTest::newRow(name) << std::move(again); };
    row("try again", [](ServiceManager& manager) { manager.reloadActive(false); });
    row("home", [](ServiceManager& manager) { manager.goHome(); });
    row("the network is back", [](ServiceManager& manager) { manager.retryFailed(); });
}
/** The address has led to a page that refuses everybody. */
void LifecycleTest::aRefusedAppIsAskedForAtItsAddress()
{
    QFETCH(const std::function<void(ServiceManager&)>, again);
    Harness h({ makeService(u"a"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    page->reportCommit(QUrl(u"https://mail.example.com/blocked"_s));
    page->reportRefusal();
    QCOMPARE(h.manager->state(u"a"_s).reason, LoadFailure::Refused);
    again(*h.manager);
    QCOMPARE(page->loads, QList<QUrl>({ Home, Home }));
    QCOMPARE(page->reloads, 0);
}

void LifecycleTest::aRefusedAppWakesAtItsAddress()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    h.view(u"a"_s)->reportCommit(QUrl(u"https://mail.example.com/start"_s));
    h.view(u"a"_s)->reportRefusal();
    h.select(u"b"_s);
    h.advance(10 * Minute);
    QVERIFY(!h.manager->view(u"a"_s));
    h.select(u"a"_s);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });
    h.view(u"a"_s)->reportCommit(QUrl(u"https://mail.example.com/start"_s));
    h.view(u"a"_s)->reportRefusal();
    QCOMPARE(h.manager->state(u"a"_s).reason, LoadFailure::Refused);
}

/** One engine has a document for it, and the other none. */
void LifecycleTest::anEmptyRefusalIsSaidAtOnce()
{
    const QString words = u"The site answered with error 403 and nothing else."_s;
    for (const bool hasDocument : { true, false })
    {
        Harness h({ makeService(u"a"_s) });
        FakeWebView* const page = h.view(u"a"_s);
        if (hasDocument) { page->reportCommit(Home); }
        page->reportFailure(LoadFailure::Refused, words);
        QCOMPARE(h.manager->state(u"a"_s).reason, LoadFailure::Refused);
        QCOMPARE(h.manager->state(u"a"_s).error, words);

        // Deeper it is a page that did not load, like any other.
        h.manager->reloadActive(false);
        page->reportCommit(Home);
        page->reportLoading(true);
        if (hasDocument) { page->reportCommit(QUrl(u"https://mail.example.com/admin"_s)); }
        page->reportFailure(LoadFailure::Refused, words);
        QCOMPARE(h.manager->state(u"a"_s).reason, LoadFailure::Other);
        QCOMPARE(h.manager->state(u"a"_s).error, words);
        QVERIFY(!h.manager->state(u"a"_s).givenUp);
    }
}

void LifecycleTest::retryFailedTriesEveryFailedPage()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true), makeService(u"c"_s, Home, true) });
    const auto tried = [&](const QString& id) { return h.view(id)->loads.size() - 1; };
    for (const auto& page : h.views.all) { page->reportCommit(Home); }
    h.view(u"a"_s)->reportFailure(LoadFailure::Certificate, u"Bad certificate"_s);
    h.view(u"b"_s)->reportFailure(LoadFailure::Network, u"No connection"_s);
    h.manager->retryFailed();
    QCOMPARE(tried(u"a"_s), 1);
    QCOMPARE(tried(u"b"_s), 1);
    QCOMPARE(tried(u"c"_s), 0);
    h.advance(60 * Minute);
    QCOMPARE(tried(u"a"_s), 1); // The pending retries were used up.
    QCOMPARE(tried(u"b"_s), 1);

    // Somebody who comes to look at it does not wait either.
    h.select(u"b"_s);
    h.view(u"a"_s)->reportFailure(LoadFailure::Certificate, u"Bad certificate"_s);
    h.select(u"a"_s);
    QCOMPARE(tried(u"a"_s), 2);
}

void LifecycleTest::aNetworkThatComesAndGoesDoesNotHurryPages()
{
    Harness h({ makeService(u"a"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    page->reportCommit(Home);
    page->loads.clear();
    const auto comeAndGo = [&](int seconds, LoadFailure kind)
    {
        for (int second = 0; second < seconds; ++second)
        {
            if (h.manager->state(u"a"_s).error.isEmpty()) { page->reportFailure(kind, u"Error"_s); }
            h.manager->retryFailed();
            h.advance(1 * Second);
        }
    };
    page->reportFailure(LoadFailure::Other, u"Error 503"_s);
    h.manager->retryFailed();
    QCOMPARE(page->loads.size(), 1); // The first time it is worth it at once.
    comeAndGo(300, LoadFailure::Other);
    QVERIFY2(page->loads.size() >= 10 && page->loads.size() <= 11, qPrintable(QString::number(page->loads.size())));

    // The last time it came back is not forgotten, only put off.
    h.advance(30 * Second);
    page->reportFailure(LoadFailure::Other, u"Error 503"_s);
    h.advance(30 * Second);
    h.manager->retryFailed();
    page->reportFailure(LoadFailure::Other, u"Error 503"_s);
    h.advance(1 * Second);
    page->loads.clear();
    h.manager->retryFailed();
    h.advance(28 * Second);
    QCOMPARE(page->loads.size(), 0);
    h.advance(1 * Second);
    QCOMPARE(page->loads.size(), 1);

    // Nor does it start the growing delays of a lost connection over each time.
    h.advance(60 * Minute);
    page->loads.clear();
    comeAndGo(300, LoadFailure::Network);
    QVERIFY2(page->loads.size() <= 14, qPrintable(QString::number(page->loads.size())));
}

void LifecycleTest::onlyConnectionProblemsCountAsOffline()
{
    Harness h({ makeService(u"a"_s) });
    h.view(u"a"_s)->reportFailure(LoadFailure::Network, u"No connection"_s);
    QVERIFY(h.manager->state(u"a"_s).offline);
    h.view(u"a"_s)->reportCommit(Home);
    QVERIFY(!h.manager->state(u"a"_s).offline);
    h.view(u"a"_s)->reportFailure(LoadFailure::Certificate, u"Bad certificate"_s);
    QCOMPARE(h.manager->state(u"a"_s).status, ServiceStatus::Error);
    QVERIFY(!h.manager->state(u"a"_s).offline);
}

void LifecycleTest::reloadReplacesAPageThatHangs()
{
    const GuestState silence;
    const GuestState well { true, false, 0, false };
    const QUrl deep(u"https://mail.example.com/inbox"_s);
    Harness h({ makeService(u"a"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    page->reportCommit(deep);
    page->reply = FakeWebView::Reply::Later;

    // One that is well answers while its server is slow, and is only reloaded.
    h.manager->reloadActive(false);
    QCOMPARE(page->reloads, 1);
    QCOMPARE(h.views.unanswered.size(), 1);
    h.views.unanswered.takeFirst()(well);
    Harness::pump();
    QCOMPARE(h.views.created, 1);

    // So is one whose new document was faster than the answer.
    h.manager->reloadActive(true);
    QCOMPARE(page->hardReloads, 1);
    page->reportCommit(deep);
    h.advance(2 * Second);
    h.views.unanswered.takeFirst()(silence);
    Harness::pump();
    QCOMPARE(h.views.created, 1);

    // Having nothing to say is no hang: a PDF is shown without the script that would answer.
    h.manager->reloadActive(false);
    h.views.unanswered.takeFirst()(silence);
    Harness::pump();
    QCOMPARE(h.views.created, 1);

    // Nor is waiting for the user, who may be reading "Leave this page?": another page would lose what was typed into this one.
    h.manager->reloadActive(false);
    h.advance(2 * Second);
    GuestState held = silence;
    held.heldByBox = true;
    h.views.unanswered.takeFirst()(held);
    Harness::pump();
    QCOMPARE(h.views.created, 1);

    // Two presses ask once: the second does not buy it more time.
    h.manager->reloadActive(false);
    h.advance(1 * Second);
    h.manager->reloadActive(false);
    QCOMPARE(h.views.unanswered.size(), 1);
    h.advance(1 * Second);
    h.views.unanswered.takeFirst()(silence);
    Harness::pump();
    QCOMPARE(h.views.created, 2);
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.closing, QStringList { u"a"_s });
    QCOMPARE(h.views.last()->loads, QList<QUrl> { deep });
    QCOMPARE(h.manager->activeView(), h.views.last());
    QVERIFY(!h.manager->state(u"a"_s).woken);

    // An answer about a page that is gone says nothing about the next one.
    h.view(u"a"_s)->reportCommit(deep);
    h.view(u"a"_s)->reply = FakeWebView::Reply::Later;
    h.manager->reloadActive(false);
    h.config.services[0].enabled = false;
    h.sync();
    h.config.services[0].enabled = true;
    h.sync();
    QCOMPARE(h.views.created, 3);
    h.advance(2 * Second);
    h.views.unanswered.takeFirst()(silence);
    Harness::pump();
    QCOMPARE(h.views.created, 3);
}

void LifecycleTest::reloadWakesNobody()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true), makeService(u"c"_s) });
    for (const auto& page : h.views.all) { page->reportCommit(Home); }
    h.manager->reload(u"b"_s, false);
    QCOMPARE(h.view(u"b"_s)->reloads, 1);
    QCOMPARE(h.view(u"a"_s)->reloads, 0);
    h.manager->reload(u"c"_s, false); // Never opened.
    h.manager->reload(u"nobody"_s, true);
    QCOMPARE(h.views.created, 2);
}

void LifecycleTest::aFailedPageSleepsAndStopsRetrying()
{
    Background h;
    h.a()->reportCommit(Home);
    h.a()->reportFailure(LoadFailure::Network, u"No connection"_s);
    h.time += 10 * Minute - 5 * Second;
    h.manager->tick();
    h.a()->reportFailure(LoadFailure::Network, u"No connection"_s);
    h.advance(5 * Second);
    QVERIFY(h.asleep(u"a"_s));
    QCOMPARE(h.idleProfiles, QStringList { u"a"_s });
    h.advance(60 * Minute);
    h.manager->retryFailed();
    QCOMPARE(h.views.created, 2);
    h.select(u"a"_s);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });
}

void LifecycleTest::crashesRestartActiveAndPinnedAppsThreeTimes()
{
    for (const bool active : { true, false })
    {
        Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true) });
        const QString id = active ? u"a"_s : u"b"_s;
        const QUrl deep(u"https://mail.example.com/deep"_s);
        h.view(id)->reportUrl(deep);
        for (const qint64 delay : { 2, 15, 60 })
        {
            h.view(id)->reportCrash(u"oom"_s);
            QVERIFY(!h.manager->view(id));
            Harness::pump();
            QCOMPARE(h.views.live, 1);
            QCOMPARE(h.status(id), ServiceStatus::Error);
            QVERIFY(h.manager->state(id).error.contains(u"oom"_s));
            QVERIFY(h.idleProfiles.isEmpty()); // It is coming back, so its profile stays.
            const int before = h.views.created;
            h.advance(delay * Second - 1);
            h.sync();
            QCOMPARE(h.views.created, before);
            h.advance(1);
            QCOMPARE(h.views.created, before + 1);
            QCOMPARE(h.view(id)->loads, QList<QUrl> { deep });
            QCOMPARE(h.status(id), ServiceStatus::Loading);
        }
        h.view(id)->reportCrash(u"oom"_s);
        const int before = h.views.created;
        h.advance(60 * Minute);
        h.manager->retryFailed();
        h.sync();
        QCOMPARE(h.views.created, before);
        QCOMPARE(h.idleProfiles, QStringList { id });

        if (active) { h.manager->reloadActive(false); }
        else { h.select(id); }
        QCOMPARE(h.views.created, before + 1);
        h.view(id)->reportCrash(QString());
        h.advance(2 * Second);
        QCOMPARE(h.views.created, before + 2); // Asking for it by hand starts the count over.
    }
}

void LifecycleTest::crashesOutsideTheWindowAreForgotten()
{
    Harness h({ makeService(u"a"_s) });
    for (int round = 0; round < 6; ++round)
    {
        h.view(u"a"_s)->reportCrash(u"crashed"_s);
        h.advance(2 * Second);
        QVERIFY(h.manager->view(u"a"_s));
        h.advance(30 * Minute);
    }
}

void LifecycleTest::backgroundCrashWaitsUntilSelected()
{
    Background h;
    h.a()->reportCrash(u"killed"_s);
    h.config.settings.memorySaver = false;
    h.sync();
    h.advance(60 * Minute);
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Error);
    QCOMPARE(h.idleProfiles, QStringList { u"a"_s });
    h.select(u"a"_s);
    QCOMPARE(h.views.live, 2);
    QVERIFY(h.manager->state(u"a"_s).error.isEmpty());
}

void LifecycleTest::anAbandonedCrashRecoveryReleasesTheProfile()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    h.view(u"a"_s)->reportCrash(u"crashed"_s);
    h.select(u"b"_s);
    QVERIFY(h.idleProfiles.isEmpty());
    h.advance(2 * Second);
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Error);
    QCOMPARE(h.idleProfiles, QStringList { u"a"_s });
}

// ---- Addresses, zoom and what is shown ------------------------------------------------------------------------

/** On Windows, an advert that hangs can keep the page from being left for as long as it hangs. */
void LifecycleTest::homeLeavesAPageThatHangs()
{
    const QUrl deep(u"https://mail.example.com/inbox"_s);
    Harness h({ makeService(u"a"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    page->reportCommit(deep);
    page->reply = FakeWebView::Reply::Later;

    h.manager->goHome();
    QCOMPARE(page->loads, (QList<QUrl> { Home, Home }));
    page->reportCommit(Home);                               // It went.
    h.advance(2 * Second);
    QCOMPARE(h.views.unanswered.size(), 1);
    h.views.unanswered.takeFirst()(GuestState {});
    Harness::pump();
    QCOMPARE(h.views.created, 1);

    page->reportCommit(deep);
    h.manager->goHome();
    h.advance(1 * Second);
    h.manager->goHome();                                    // Asked once.
    QCOMPARE(h.views.unanswered.size(), 1);
    h.advance(1 * Second);
    h.views.unanswered.takeFirst()(GuestState {});
    Harness::pump();
    QCOMPARE(h.views.created, 2);
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.views.last()->loads, QList<QUrl> { Home }); // And not where the old one was.

    // Nothing hangs in a page that has not been anywhere yet.
    h.views.last()->reply = FakeWebView::Reply::Later;
    h.manager->goHome();
    QCOMPARE(h.views.unanswered.size(), 0);
}

void LifecycleTest::goHomeAndAddressChanges()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    page->reportCommit(QUrl(u"https://mail.example.com/deep"_s));
    h.manager->goHome();
    QCOMPARE(page->loads, (QList<QUrl> { Home, Home }));

    // A new address is loaded once, and is what a later wake restores.
    const QUrl moved(u"https://chat.example.org/"_s);
    h.service(u"a"_s).url = moved;
    h.sync();
    h.sync();
    // Once, in a page of its own: only there does its first document tell where the server sends the address.
    QCOMPARE(h.views.created, 2);
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { moved });
    h.select(u"b"_s);
    h.advance(10 * Minute);
    QVERIFY(h.asleep(u"a"_s));
    const QUrl movedAsleep(u"https://chat.example.net/"_s);
    h.service(u"a"_s).url = movedAsleep;
    h.sync();
    QCOMPARE(h.views.live, 1); // A sleeping app is not woken by it.
    h.select(u"a"_s);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { movedAsleep });

    // It also clears a failure that needed the user.
    h.view(u"a"_s)->reportFailure(LoadFailure::Other, u"Not found"_s);
    h.service(u"a"_s).url = Home;
    h.sync();
    QVERIFY(h.manager->state(u"a"_s).error.isEmpty());
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });

    // Home also wakes a page that crashed, and does nothing without a selected app.
    h.view(u"a"_s)->reportCrash(u"crashed"_s);
    h.manager->goHome();
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });
    h.select(u"missing"_s);
    h.manager->goHome();
    h.manager->reloadActive(false);
    QCOMPARE(h.manager->activeView(), nullptr);
}

void LifecycleTest::landingUrlIsRecordedOncePerFreshHomeLoad()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    const QUrl landing(u"https://teams.example.net/v2/"_s);
    QVERIFY(h.manager->landingUrl(u"a"_s).isEmpty());
    h.view(u"a"_s)->reportCommit(QUrl(u"about:blank"_s)); // The empty page of a new view is not a landing.
    h.view(u"a"_s)->reportCommit(landing);
    QCOMPARE(h.manager->landingUrl(u"a"_s), landing);

    // Nothing the page does later extends it, not even while the home address is loading.
    h.view(u"a"_s)->reportCommit(QUrl(u"https://unrelated.example/"_s));
    h.manager->goHome();
    h.view(u"a"_s)->reportCommit(QUrl(u"https://unrelated.example/next"_s));
    QCOMPARE(h.manager->landingUrl(u"a"_s), landing);

    // It survives sleep, belongs to the address, and is gone with it.
    h.select(u"b"_s);
    h.advance(10 * Minute);
    QCOMPARE(h.manager->landingUrl(u"a"_s), landing);
    h.service(u"a"_s).url = QUrl(u"https://chat.example.org/"_s);
    h.sync();
    QVERIFY(h.manager->landingUrl(u"a"_s).isEmpty());
    QVERIFY(h.manager->landingUrl(u"missing"_s).isEmpty());
}

void LifecycleTest::aReadyMadeAppLandsAtHomeOnly()
{
    const QUrl work(u"https://outlook.office.com/mail/"_s);
    const QUrl moved(u"https://outlook.cloud.microsoft/mail/"_s);
    const QUrl company(u"https://login.company.example/adfs/ls/"_s);
    Harness direct({ makeService(u"a"_s, work) });
    direct.view(u"a"_s)->reportCommit(moved);
    QCOMPARE(direct.manager->landingUrl(u"a"_s), moved);

    // By way of the company's sign-in page, which gets nothing for being there first.
    Harness h({ makeService(u"a"_s, work) });
    h.view(u"a"_s)->reportCommit(company);
    QCOMPARE(h.manager->landingUrl(u"a"_s), QUrl());

    // An app nobody knows about has only its landing to go by.
    Harness stranger({ makeService(u"a"_s) });
    stranger.view(u"a"_s)->reportCommit(company);
    QCOMPARE(stranger.manager->landingUrl(u"a"_s), company);
}

/** GMX and WEB.DE: the mailbox's address holds the number of a session that may be over. */
void LifecycleTest::someAppsWakeAtTheirOwnAddress()
{
    const QUrl gmx(u"https://www.gmx.net/"_s);
    const QUrl inner(u"https://3c.gmx.net/mail/client/start?sid=1"_s);
    for (const bool wakesAtHome : { true, false })
    {
        const QUrl home = wakesAtHome ? gmx : QUrl(u"https://mail.proton.me/"_s);
        const QUrl deep = wakesAtHome ? inner : QUrl(u"https://mail.proton.me/u/0/inbox/1"_s);
        Harness h({ makeService(u"a"_s, home), makeService(u"b"_s) });
        h.view(u"a"_s)->reportCommit(deep);
        h.select(u"b"_s);
        h.advance(10 * Minute);
        QVERIFY(h.asleep(u"a"_s));
        h.select(u"a"_s);
        QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { wakesAtHome ? home : deep });
    }

    // One that somebody saved with the number of a session in it. The settings keep it.
    for (const QString& saved : { u"https://navigator.gmx.net/mail?sid=old"_s, u"https://bap.navigator.gmx.net/mail?sid=old"_s })
    {
        Harness h({ makeService(u"a"_s, QUrl(saved)), makeService(u"b"_s) });
        QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { gmx });
        h.view(u"a"_s)->reportCommit(gmx);
        QCOMPARE(h.manager->landingUrl(u"a"_s), gmx);
        h.manager->goHome();
        QCOMPARE(h.view(u"a"_s)->loads.last(), gmx);
        h.select(u"b"_s);
        h.advance(10 * Minute);
        h.select(u"a"_s);
        QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { gmx });
    }
}

void LifecycleTest::landingUrlIgnoresUnsafeAndRestoredPages()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    h.view(u"a"_s)->reportCommit(QUrl(u"http://mail.example.com/"_s)); // A step down from https proves nothing.
    QVERIFY(h.manager->landingUrl(u"a"_s).isEmpty());

    // An app that shows another site wakes at its own address once, in case the server leads there.
    const QUrl elsewhere(u"https://unrelated.example/"_s);
    h.view(u"a"_s)->reportCommit(elsewhere);
    h.select(u"b"_s);
    h.advance(10 * Minute);
    h.select(u"a"_s);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });
    h.view(u"a"_s)->reportCommit(QUrl(u"http://mail.example.com/"_s));
    QVERIFY(h.manager->landingUrl(u"a"_s).isEmpty());

    // A page restored after sleep did not start at the home address.
    h.view(u"a"_s)->reportCommit(elsewhere);
    h.select(u"b"_s);
    h.advance(10 * Minute);
    h.select(u"a"_s);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { elsewhere });
    h.view(u"a"_s)->reportCommit(elsewhere);
    QVERIFY(h.manager->landingUrl(u"a"_s).isEmpty());

    // The page of the old address may still commit after the address was changed.
    Harness moving({ makeService(u"a"_s) });
    FakeWebView* const old = moving.view(u"a"_s);
    moving.service(u"a"_s).url = QUrl(u"https://chat.example.org/"_s);
    moving.manager->sync(moving.config);
    old->reportCommit(Home);
    QVERIFY(moving.manager->landingUrl(u"a"_s).isEmpty());
}

/** Where nothing is encrypted, anybody on the network can answer in the server's place and lead on to a site of his own. */
void LifecycleTest::anOpenAddressCannotHandOverTheApp()
{
    const QUrl open(u"http://chat.example.org/"_s);
    const QUrl stranger(u"https://unrelated.example/"_s);
    const QUrl same(u"https://chat.example.org/app"_s);
    Harness h({ makeService(u"a"_s, open), makeService(u"b"_s) });
    h.view(u"a"_s)->reportNavigating(open);
    h.view(u"a"_s)->reportNavigating(stranger);
    h.view(u"a"_s)->reportCommit(stranger);
    QCOMPARE(h.manager->landingUrl(u"a"_s), QUrl());

    // It wakes at its own address, and again nobody else is taken for it. Its own server may lead from http to https.
    h.select(u"b"_s);
    h.advance(10 * Minute);
    h.select(u"a"_s);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { open });
    h.view(u"a"_s)->reportNavigating(open);
    h.view(u"a"_s)->reportNavigating(same);
    h.view(u"a"_s)->reportCommit(same);
    QCOMPARE(h.manager->landingUrl(u"a"_s), same);

    // One open step on the way from an encrypted address is enough, wherever in the chain it is.
    const QUrl step(u"http://mail.example.com/"_s);
    const QUrl elsewhere(u"https://app.other.example/"_s);
    struct Way { QList<QUrl> steps; QUrl end; bool taken; };
    const Way ways[] {
        { { Home, stranger }, stranger, true }, // All encrypted: the app's own server says so.
        { { Home, step, stranger }, stranger, false },
        { { Home, step, elsewhere, stranger }, stranger, false },
        { { Home, step, QUrl(u"http://unrelated.example/"_s), stranger }, stranger, false },
        { { Home, step, QUrl(u"https://mail.example.com/"_s) }, QUrl(u"https://mail.example.com/"_s), true },
        { { Home, elsewhere, QUrl(u"http://app.other.example/"_s), elsewhere }, elsewhere, true },
    };
    for (const Way& way : ways)
    {
        Harness one({ makeService(u"a"_s) });
        for (const QUrl& address : way.steps) { one.view(u"a"_s)->reportNavigating(address); }
        // A second attempt does not make the first one unseen.
        one.view(u"a"_s)->reportFailure(LoadFailure::Network, u"offline"_s);
        one.manager->retryFailed();
        one.view(u"a"_s)->reportCommit(way.end);
        QVERIFY2(one.manager->landingUrl(u"a"_s) == (way.taken ? way.end : QUrl()), qPrintable(way.steps.at(1).toString()));
    }
}

void LifecycleTest::aNewAddressTellsWhereItLeads()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    h.view(u"a"_s)->reportCommit(Home);
    const QUrl landing(u"https://app.other.example/home"_s);
    h.service(u"a"_s).url = QUrl(u"https://new.example.org/"_s);
    h.sync();
    h.view(u"a"_s)->reportCommit(landing);
    QCOMPARE(h.manager->landingUrl(u"a"_s), landing);

    // An app in the background that was loaded stays loaded, so its messages still arrive.
    h.select(u"b"_s);
    const QUrl next(u"https://chat.example.org/"_s);
    h.service(u"a"_s).url = next;
    h.sync();
    QVERIFY(h.view(u"a"_s));
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { next });
    QCOMPARE(h.idleProfiles, QStringList()); // The session was in use all the time.
    QCOMPARE(h.views.live, 2);
}

void LifecycleTest::theLandingBehindASignInIsFound()
{
    // The first page of a new app is a sign-in provider, and the app itself lives on a third site.
    const QUrl landing(u"https://app.other.example/home"_s);
    const auto signIn = [&](Harness& h)
    {
        h.view(u"a"_s)->reportCommit(SignIn);
        h.view(u"a"_s)->reportCommit(landing);
        // The provider's page had run by then. And right after a sign-in is no time to load anything else.
        QVERIFY(h.manager->landingUrl(u"a"_s).isEmpty());
        QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });
    };

    Harness asleep({ makeService(u"a"_s), makeService(u"b"_s) });
    signIn(asleep);
    asleep.select(u"b"_s);
    asleep.advance(10 * Minute);
    asleep.select(u"a"_s);
    QCOMPARE(asleep.view(u"a"_s)->loads, QList<QUrl> { Home });
    asleep.view(u"a"_s)->reportCommit(landing);
    QCOMPARE(asleep.manager->landingUrl(u"a"_s), landing);
    // Known now: from here on it wakes where it was.
    asleep.select(u"b"_s);
    asleep.advance(10 * Minute);
    asleep.select(u"a"_s);
    QCOMPARE(asleep.view(u"a"_s)->loads, QList<QUrl> { landing });

    // An app that never sleeps starts over once, when it is quiet.
    for (const bool pinned : { true, false })
    {
        Harness awake({ makeService(u"a"_s, Home, pinned), makeService(u"b"_s) });
        awake.config.settings.memorySaver = pinned;
        awake.sync();
        signIn(awake);
        awake.select(u"b"_s);
        awake.view(u"a"_s)->guest.draft = true;
        awake.advance(10 * Minute);
        QCOMPARE(awake.views.created, 2); // Not while something is typed in it.
        awake.view(u"a"_s)->guest.draft = false;
        awake.advance(10 * Minute);
        QCOMPARE(awake.views.created, 3);
        QCOMPARE(awake.views.live, 2);
        QCOMPARE(awake.view(u"a"_s)->loads, QList<QUrl> { Home });
        QCOMPARE(awake.idleProfiles, QStringList());
        QCOMPARE(awake.dozedOff, QStringList());
        // The server led to the provider again: that is tried once, not for ever.
        awake.view(u"a"_s)->reportCommit(SignIn);
        awake.view(u"a"_s)->reportCommit(landing);
        awake.advance(60 * Minute);
        awake.advance(60 * Minute);
        QCOMPARE(awake.views.created, 3);
        QVERIFY(awake.manager->landingUrl(u"a"_s).isEmpty());
        QVERIFY(awake.protection(u"a"_s) == (pinned ? Protection::KeepAlive : Protection::None));
    }
}

void LifecycleTest::anUnfinishedSignInStartsAtHome()
{
    // The sign-in page of a company is not known as one, and its address expires.
    const QUrl company(u"https://sso.company.example/login?flow=7"_s);
    const QUrl inside(u"https://mail.example.com/inbox"_s);
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    const auto sleepAndWake = [&h]()
    {
        h.select(u"b"_s);
        h.advance(20 * Minute);
        QVERIFY(h.asleep(u"a"_s));
        h.select(u"a"_s);
    };
    h.view(u"a"_s)->reportCommit(Home);
    h.view(u"a"_s)->reportCommit(SignIn);
    h.view(u"a"_s)->reportCommit(company);
    sleepAndWake();
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });

    // Once it is over, the place counts again. So does another site that no sign-in led to.
    for (const QUrl& place : { inside, QUrl(u"https://another.example/page"_s) })
    {
        h.view(u"a"_s)->reportCommit(SignIn);
        h.view(u"a"_s)->reportCommit(company);
        h.view(u"a"_s)->reportCommit(inside);
        h.view(u"a"_s)->reportCommit(place);
        sleepAndWake();
        QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { place });
    }
}

void LifecycleTest::zoomIsAppliedToTheSelectedPageOnly()
{
    Service a = makeService(u"a"_s);
    a.zoom = 4.0;
    Service b = makeService(u"b"_s, Home, true);
    b.zoom = 0.1;
    Harness h({ a, b });
    QCOMPARE(h.view(u"a"_s)->zooms, QList<double> { 2.0 });
    QVERIFY(h.view(u"b"_s)->zooms.isEmpty());
    h.view(u"a"_s)->reportCommit(Home);
    QVERIFY(h.view(u"a"_s)->zooms.size() > 1);

    h.view(u"b"_s)->reportCommit(Home);
    QVERIFY(h.view(u"b"_s)->zooms.isEmpty());
    h.select(u"b"_s);
    QCOMPARE(h.view(u"b"_s)->zooms, QList<double> { 0.5 });
    const auto count = h.view(u"a"_s)->zooms.size();
    h.view(u"a"_s)->reportCommit(Home);
    QCOMPARE(h.view(u"a"_s)->zooms.size(), count);

    h.service(u"b"_s).zoom = 1.25;
    h.sync();
    h.sync();
    QCOMPARE(h.view(u"b"_s)->zooms, (QList<double> { 0.5, 1.25 }));
    h.service(u"b"_s).zoom = std::numeric_limits<double>::infinity();
    h.sync();
    QCOMPARE(h.view(u"b"_s)->zooms.last(), 1.0);
}

void LifecycleTest::activeViewIsAnnouncedOnlyWhenItChanges()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    using Shown = QList<QPointer<WebView>>;
    WebView* const a = h.manager->view(u"a"_s);
    QCOMPARE(h.shown, Shown { a });
    h.sync();
    h.view(u"a"_s)->reportCommit(Home);
    h.manager->reloadActive(false);
    QCOMPARE(h.shown.size(), 1);

    h.select(u"b"_s);
    WebView* const b = h.manager->view(u"b"_s);
    QCOMPARE(h.shown, (Shown { a, b }));
    h.advance(10 * Minute); // Another app going to sleep does not change what is shown.
    QCOMPARE(h.shown.size(), 2);

    // A failed page makes room for the explanation, and comes back with the retry.
    h.view(u"b"_s)->reportFailure(LoadFailure::Network, u"No connection"_s);
    QCOMPARE(h.shown.size(), 3);
    QVERIFY(!h.shown.last());
    QCOMPARE(h.manager->activeView(), nullptr);
    QCOMPARE(h.manager->view(u"b"_s), b);
    h.view(u"b"_s)->reportFailure(LoadFailure::Network, u"Still none"_s);
    QCOMPARE(h.shown.size(), 3);
    h.advance(1 * Minute);
    QCOMPARE(h.shown.size(), 4);
    QCOMPARE(h.shown.last(), b);

    h.view(u"b"_s)->reportCrash(u"crashed"_s);
    QCOMPARE(h.shown.size(), 5);
    QCOMPARE(h.manager->activeView(), nullptr);
    h.advance(2 * Second);
    QCOMPARE(h.shown.size(), 6);
    QCOMPARE(h.shown.last(), h.manager->activeView());

    h.service(u"b"_s).enabled = false;
    h.sync();
    QCOMPARE(h.shown.size(), 7);
    QCOMPARE(h.manager->activeView(), nullptr);
    h.sync();
    QCOMPARE(h.shown.size(), 7);
}

void LifecycleTest::theSelectedAppIsShownBeforeOthersStart()
{
    Harness h({});
    QCOMPARE(h.shown.size(), 0);
    QStringList createdWhenShown;
    connect(h.manager.get(), &ServiceManager::activeViewChanged, h.manager.get(), [&] { createdWhenShown = h.created; });
    h.config.services = { makeService(u"a"_s, Home, true), makeService(u"b"_s, Home, true), makeService(u"c"_s) };
    h.select(u"c"_s);
    QCOMPARE(createdWhenShown, QStringList { u"c"_s });
    QCOMPARE(h.created, (QStringList { u"c"_s, u"a"_s, u"b"_s }));
}

void LifecycleTest::aPageIsBlankUntilItsFirstDocument()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
    const auto blank = [&] { return h.manager->state(u"a"_s).blank; };
    QVERIFY(blank());
    QVERIFY(!h.manager->state(u"a"_s).woken);
    h.view(u"a"_s)->reportLoading(true);
    QVERIFY(blank());
    h.view(u"a"_s)->reportCommit(Home);
    QVERIFY(!blank());
    h.view(u"a"_s)->reportLoading(true); // On the way to another document.
    QVERIFY(!blank());

    // A page that could not be loaded is nothing to look at, also not while it is tried again.
    h.view(u"a"_s)->reportLoading(false);
    h.view(u"a"_s)->reportFailure(LoadFailure::Network, u"net::ERR_FAILED"_s);
    Harness::pump();
    QVERIFY(blank());
    h.manager->retryFailed();
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);
    QVERIFY(blank());
    h.view(u"a"_s)->reportCommit(Home);
    QVERIFY(!blank());

    h.select(u"b"_s);
    h.advance(10 * Minute);
    QVERIFY(h.asleep(u"a"_s));
    QVERIFY(!blank());
    h.select(u"a"_s);
    QVERIFY(blank());
    QVERIFY(h.manager->state(u"a"_s).woken);

    // The end of loading may be all there is: an address that starts a download. But not while an error can still follow.
    h.view(u"a"_s)->reportLoading(false);
    QVERIFY(blank());
    Harness::pump();
    QVERIFY(!blank());
}

void LifecycleTest::syncIsIdempotent()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true), makeService(u"c"_s) });
    for (const auto& page : h.views.all) { page->reportCommit(Home); }
    h.changed.clear();
    const auto zooms = h.view(u"a"_s)->zooms.size();
    for (int round = 0; round < 5; ++round) { h.sync(); }
    QVERIFY(h.changed.isEmpty());
    QCOMPARE(h.created.size(), 2);
    QCOMPARE(h.shown.size(), 1);
    QCOMPARE(h.view(u"a"_s)->loads.size(), 1);
    QCOMPARE(h.view(u"a"_s)->zooms.size(), zooms);

    // Nor does it push the deadline of an idle app back.
    h.select(u"c"_s);
    for (int minute = 0; minute < 10; ++minute)
    {
        QVERIFY(h.manager->view(u"a"_s));
        h.advance(1 * Minute);
        h.sync();
    }
    QVERIFY(h.asleep(u"a"_s));
}

void LifecycleTest::historyReachesTheState()
{
    Harness h({ makeService(u"a"_s) });
    h.changed.clear();
    h.view(u"a"_s)->reportHistory(true, false);
    QVERIFY(h.manager->state(u"a"_s).canGoBack);
    QVERIFY(!h.manager->state(u"a"_s).canGoForward);
    h.view(u"a"_s)->reportHistory(true, false);
    QCOMPARE(h.changed, QStringList { u"a"_s });
}

// ---- Releasing ------------------------------------------------------------------------------------------------

void LifecycleTest::reopeningKeepsEveryPlaceAndHasAMomentWithoutPages()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true), makeService(u"c"_s), makeService(u"d"_s) });
    h.select(u"c"_s);
    h.advance(20 * Minute); // "a" sleeps now, "b" is pinned, "d" was never opened.
    h.view(u"c"_s)->reportCommit(Home);
    h.view(u"c"_s)->reportCrash(u"crashed"_s); // Has no page now, only a retry on its way.
    h.advance(2 * Second);
    QCOMPARE(h.manager->loadedIds(), (QStringList { u"b"_s, u"c"_s }));
    h.view(u"c"_s)->reportCommit(QUrl(u"https://accounts.google.com/v3/signin"_s));
    QVERIFY(h.manager->state(u"c"_s).signedOut);
    // Even on a site that is not known as the app's own: starting over there can wait until the app is idle.
    const QUrl deep(u"https://app.other.example/#thread/42"_s);
    h.view(u"b"_s)->reportCommit(SignIn);
    h.view(u"b"_s)->reportCommit(deep);

    QStringList between { u"not called"_s };
    QVERIFY(h.manager->reopenPages([&]() { between = h.manager->loadedIds(); }));
    QCOMPARE(between, QStringList());
    Harness::pump();
    QCOMPARE(h.views.live, 2);
    QCOMPARE(h.manager->loadedIds(), (QStringList { u"b"_s, u"c"_s }));
    QCOMPARE(h.view(u"b"_s)->loads, QList<QUrl> { deep });
    QCOMPARE(h.view(u"c"_s)->loads, QList<QUrl> { Home }); // Addresses of sign-in pages expire.
    QCOMPARE(h.manager->activeView(), h.manager->view(u"c"_s));
    QCOMPARE(h.shown.last(), h.manager->view(u"c"_s));
    QVERIFY(h.asleep(u"a"_s));
    QCOMPARE(h.status(u"d"_s), ServiceStatus::Unloaded);
    QCOMPARE(h.idleProfiles.count(u"b"_s), 0);
}

void LifecycleTest::reopeningIsRefusedWhileAPageIsBusy()
{
    Background h;
    const auto refused = [&h]()
    {
        bool called = false;
        const QPointer<FakeWebView> a = h.a();
        const bool done = h.manager->reopenPages([&]() { called = true; });
        Harness::pump();
        return !done && !called && a && a == h.a();
    };
    h.manager->popupOpened(u"a"_s);
    QVERIFY(refused());
    h.manager->popupClosed(u"a"_s);
    h.a()->reportAudible(true);
    QVERIFY(refused());
    h.a()->reportAudible(false);
    QVERIFY(refused()); // Between two songs.
    h.advance(Minute);
    h.manager->protectCapture(u"b"_s);
    QVERIFY(refused());
    h.advance(Minute);
    h.a()->reply = FakeWebView::Reply::Later;
    QVERIFY(h.manager->sleep(u"a"_s));
    QVERIFY(refused());
    h.views.unanswered.takeFirst()(GuestState { true, false, 0, false });
    Harness::pump();
    QVERIFY(h.asleep(u"a"_s));
    QVERIFY(h.manager->reopenPages([]() {}));
    Harness::pump();
    QCOMPARE(h.manager->loadedIds(), QStringList { u"b"_s });
}

void LifecycleTest::lockedAppsOpenNothingAndStartAnew()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true), makeService(u"c"_s), makeService(u"d"_s) });
    h.select(u"c"_s);
    h.select(u"a"_s);
    h.view(u"a"_s)->reportCommit(QUrl(u"https://mail.example.com/thread/42"_s));
    h.view(u"b"_s)->reportCrash(u"crashed"_s); // Its retry is on the way.
    const QStringList ids { u"a"_s, u"b"_s, u"c"_s, u"gone"_s };
    h.manager->lock(ids);
    Harness::pump();
    QCOMPARE(h.views.live, 0);
    QCOMPARE(h.idleProfiles.size(), 3); // Nothing holds their profiles any more.

    h.select(u"b"_s);
    h.select(u"d"_s);
    h.select(u"a"_s);
    h.manager->reload(u"b"_s, false);
    h.manager->reloadActive(true);
    h.manager->goHome();
    h.manager->retryFailed();
    h.advance(20 * Minute);
    QVERIFY(h.manager->reopenPages([] {}));
    Harness::pump();
    QCOMPARE(h.manager->loadedIds(), QStringList()); // "d" was not locked, and sleeps by now.
    QCOMPARE(h.created.size(), 4);
    QCOMPARE(h.status(u"c"_s), ServiceStatus::Unloaded);

    h.manager->unlock(ids);
    Harness::pump();
    QCOMPARE(h.manager->loadedIds(), (QStringList { u"a"_s, u"b"_s }));
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });
    QCOMPARE(h.manager->activeView(), h.manager->view(u"a"_s));
}

void LifecycleTest::disablingAndRemovingRelease()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true), makeService(u"c"_s, Home, true) });
    // Neither a draft, a veto, a popup nor a hung page keeps an app the user took away.
    h.view(u"b"_s)->guest = GuestState { true, true, 1, true };
    h.view(u"c"_s)->guest = GuestState {};
    h.manager->popupOpened(u"b"_s);
    h.config.services.removeIf([](const Service& service) { return service.id == u"b"_s; });
    h.service(u"c"_s).enabled = false;
    h.sync();
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.closing, (QStringList { u"b"_s, u"c"_s }));
    QCOMPARE(h.idleProfiles, (QStringList { u"b"_s, u"c"_s }));
    QCOMPARE(h.status(u"c"_s), ServiceStatus::Disabled);
    QCOMPARE(h.manager->state(u"b"_s), ServiceState {});

    // Disabling the selected app leaves nothing to show; a late popup close is harmless.
    h.manager->popupClosed(u"b"_s);
    h.service(u"a"_s).enabled = false;
    h.sync();
    QCOMPARE(h.views.live, 0);
    QCOMPARE(h.manager->activeView(), nullptr);
    QCOMPARE(h.manager->loadedIds(), QStringList());
    h.advance(60 * Minute);
    QCOMPARE(h.views.created, 3);

    h.service(u"a"_s).enabled = true;
    h.sync();
    QCOMPARE(h.views.live, 1);
}

void LifecycleTest::aFailingFactoryWaitsForTheUser()
{
    Harness h({ makeService(u"b"_s), makeService(u"a"_s) });
    h.factoryFailures = 1;
    h.select(u"a"_s);
    QCOMPARE(h.factoryCalls, 2);
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Error);
    QVERIFY(!h.manager->state(u"a"_s).error.isEmpty());
    QCOMPARE(h.created, QStringList { u"b"_s });
    h.sync();
    h.advance(60 * Minute);
    h.manager->retryFailed();
    QCOMPARE(h.factoryCalls, 2);
    h.manager->reloadActive(false);
    QCOMPARE(h.factoryCalls, 3);
    QVERIFY(h.manager->activeView());
}

void LifecycleTest::theStateSaysWhetherAFailedPageIsTriedAgain()
{
    Harness h({ makeService(u"b"_s), makeService(u"a"_s, Home, true) });
    QVERIFY(!h.manager->state(u"a"_s).givenUp);
    h.view(u"a"_s)->reportFailure(LoadFailure::Network, u"offline"_s);
    QVERIFY(!h.manager->state(u"a"_s).givenUp);
    h.advance(5 * Second);
    for (int crash = 1; crash <= 4; ++crash)
    {
        h.view(u"a"_s)->reportCommit(Home);
        h.view(u"a"_s)->reportCrash(u"crashed"_s);
        QCOMPARE(h.manager->state(u"a"_s).givenUp, crash == 4);
        h.advance(1 * Minute);
    }
    h.select(u"a"_s);
    QVERIFY(!h.manager->state(u"a"_s).givenUp);
}

void LifecycleTest::anInvalidAddressIsNeverLoaded()
{
    for (const QString& address : { u"file:///etc/passwd"_s, u"javascript:alert(1)"_s, u"invalid"_s, QString() })
    {
        Harness h({ makeService(u"a"_s, QUrl(address)) });
        QCOMPARE(h.factoryCalls, 0);
        QCOMPARE(h.status(u"a"_s), ServiceStatus::Error);
        h.manager->goHome();
        h.service(u"a"_s).url = Home;
        h.sync();
        QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });
        h.service(u"a"_s).url = QUrl(address);
        h.sync();
        QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { Home });
        // Nor is a page restored that is not on the web.
        h.view(u"a"_s)->reportUrl(QUrl(u"file:///etc/passwd"_s));
        h.view(u"a"_s)->reportCrash(u"crashed"_s);
        h.advance(2 * Second);
        QVERIFY(!h.manager->view(u"a"_s));
    }
}

// ---- Awkward moments ------------------------------------------------------------------------------------------

void LifecycleTest::aViewSurvivesItsOwnSignals()
{
    const QUrl next(u"https://mail.example.com/next"_s);
    const QList<std::function<void(FakeWebView&)>> reports {
        [&](FakeWebView& page) { page.reportUrl(next); },
        [&](FakeWebView& page) { page.reportCommit(next); },
        [](FakeWebView& page) { page.reportLoading(false); },
        [](FakeWebView& page) { page.reportFailure(LoadFailure::Network, u"No connection"_s); },
        [](FakeWebView& page) { page.reportCrash(u"crashed"_s); },
        [](FakeWebView& page) { page.reportAudible(true); },
        [](FakeWebView& page) { page.reportHistory(true, true); },
        [](FakeWebView& page) { page.reportTitle(u"Inbox (3)"_s); },
    };
    for (const auto& report : reports)
    {
        // Whatever the page reports, a listener reacts by removing the app.
        Harness h({ makeService(u"a"_s), makeService(u"b"_s) });
        FakeWebView* const page = h.view(u"a"_s);
        const auto removeIt = [&h]
        {
            h.config.services.removeIf([](const Service& service) { return service.id == u"a"_s; });
            h.manager->sync(h.config);
        };
        QObject::connect(page, &WebView::urlChanged, h.manager.get(), removeIt);
        QObject::connect(page, &WebView::loadingChanged, h.manager.get(), removeIt);
        QObject::connect(page, &WebView::loadFailed, h.manager.get(), removeIt);
        QObject::connect(page, &WebView::rendererGone, h.manager.get(), removeIt);
        QObject::connect(page, &WebView::audibleChanged, h.manager.get(), removeIt);
        QObject::connect(page, &WebView::historyChanged, h.manager.get(), removeIt);
        QObject::connect(page, &WebView::titleChanged, h.manager.get(), removeIt);
        report(*page);
        QCOMPARE(h.views.live, 1); // Taken out of use, but not destroyed under its own feet.
        QVERIFY(!h.manager->view(u"a"_s));
        page->reportCommit(Home); // It may still talk; nobody listens.
        Harness::pump();
        QCOMPARE(h.views.live, 0);
        QCOMPARE(h.views.destroyedWhileBusy, 0);
        QCOMPARE(h.closing, QStringList { u"a"_s });
    }
}

void LifecycleTest::aClosedViewIsNoLongerHeard()
{
    // Until the event loop deletes it, the old view exists next to the one that replaced it.
    Harness h({ makeService(u"a"_s) });
    FakeWebView* const old = h.view(u"a"_s);
    old->reportCrash(u"crashed"_s);
    h.manager->reloadActive(false);
    QCOMPARE(h.views.live, 2);
    WebView* const current = h.manager->activeView();
    QVERIFY(current && current != old);
    const ServiceState before = h.manager->state(u"a"_s);
    old->reportCommit(QUrl(u"https://unrelated.example/"_s));
    old->reportHistory(true, true);
    old->reportFailure(LoadFailure::Network, u"No connection"_s);
    old->reportCrash(u"crashed again"_s);
    QCOMPARE(h.manager->activeView(), current);
    QCOMPARE(h.manager->state(u"a"_s), before);
    QVERIFY(h.manager->landingUrl(u"a"_s).isEmpty());
    Harness::pump();
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.manager->activeView(), current);
}

void LifecycleTest::failuresInsideCallsAreSafe()
{
    // A view that dies, or whose app is removed, inside the very call the manager makes.
    Harness h({ makeService(u"a"_s), makeService(u"b"_s), makeService(u"c"_s) });
    FakeWebView* const a = h.view(u"a"_s);
    a->reportCommit(Home);
    a->onLoad = [a] { a->reportCrash(u"crashed"_s); };
    h.manager->goHome();
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Error);
    Harness::pump();
    QCOMPARE(h.views.live, 0);

    h.select(u"b"_s);
    h.select(u"c"_s);
    FakeWebView* const b = h.view(u"b"_s);
    b->onQuestion = [&h]
    {
        h.config.services.removeIf([](const Service& service) { return service.id == u"b"_s; });
        h.manager->sync(h.config);
    };
    h.advance(10 * Minute); // The answer still arrives, for an app that no longer exists.
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.manager->state(u"b"_s), ServiceState {});

    FakeWebView* const c = h.view(u"c"_s);
    c->onLoad = [c] { c->reportFailure(LoadFailure::Network, u"No connection"_s); };
    h.manager->goHome();
    QCOMPARE(h.status(u"c"_s), ServiceStatus::Error);
    QCOMPARE(h.views.destroyedWhileBusy, 0);
}

void LifecycleTest::listenersMayChangeEverything()
{
    // From inside each signal of the manager, take away the app the signal is about, then bring it back.
    enum Signal { Created, Closing, Shown, Changed, Idle };
    for (const Signal which : { Created, Closing, Shown, Changed, Idle })
    {
        Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true) });
        const Service saved = h.service(u"a"_s);
        int runs = 0;
        bool busy = false;
        const auto shake = [&h, &runs, &busy, saved]
        {
            if (busy || runs >= 3) { return; }
            busy = true;
            ++runs;
            h.config.services.removeIf([](const Service& service) { return service.id == u"a"_s; });
            h.manager->sync(h.config);
            QVERIFY(!h.manager->view(u"a"_s));
            h.config.services.prepend(saved);
            h.manager->sync(h.config);
            QVERIFY(h.manager->view(u"a"_s));
            h.manager->reloadActive(true);
            h.manager->tick();
            busy = false;
        };
        ServiceManager* const manager = h.manager.get();
        switch (which)
        {
        case Created: QObject::connect(manager, &ServiceManager::viewCreated, manager, shake); break;
        case Closing: QObject::connect(manager, &ServiceManager::viewClosing, manager, shake); break;
        case Shown: QObject::connect(manager, &ServiceManager::activeViewChanged, manager, shake); break;
        case Changed: QObject::connect(manager, &ServiceManager::stateChanged, manager, shake); break;
        case Idle: QObject::connect(manager, &ServiceManager::profileIdle, manager, shake); break;
        }
        h.view(u"a"_s)->reportCrash(u"crashed"_s);
        h.advance(2 * Second);
        h.manager->sleep(u"b"_s);
        Harness::pump();
        QVERIFY(runs > 0);
        QVERIFY(h.manager->view(u"a"_s));
        QCOMPARE(h.views.live, h.manager->loadedIds().size());
        QCOMPARE(h.created.size() - h.closing.size(), h.views.live);
        QCOMPARE(h.shown.last(), h.manager->activeView());
        QCOMPARE(h.views.destroyedWhileBusy, 0);
    }
}

void LifecycleTest::theFactoryMayCallBack()
{
    FakeWebViews views;
    qint64 time = 0;
    HubConfig config;
    config.services = { makeService(u"a"_s) };
    config.settings.activeServiceId = u"a"_s;
    std::unique_ptr<ServiceManager> manager;
    int calls = 0;
    manager = std::make_unique<ServiceManager>(
        [&](const Service& service) -> std::unique_ptr<WebView>
        {
            auto view = std::make_unique<FakeWebView>(views, service);
            if (++calls == 1)
            {
                // Removing and re-adding the app makes the view under construction obsolete.
                manager->sync(HubConfig {});
                manager->sync(config);
            }
            return view;
        },
        [&] { return time; });
    manager->sync(config);
    QCOMPARE(calls, 2);
    QCOMPARE(views.live, 1);
    QCOMPARE(manager->activeView(), views.at(1));
    QCOMPARE(views.at(1)->loads, QList<QUrl> { Home });
}

void LifecycleTest::aViewSurvivesANestedEventLoop()
{
    // The page asks where to save a file; the dialog runs its own event loop inside that callback. Meanwhile the
    // renderer dies. The view must still be there when the dialog closes.
    Harness h({ makeService(u"a"_s) });
    FakeWebView* const page = h.view(u"a"_s);
    bool survived = false;
    QEventLoop application;
    QTimer::singleShot(0, &application, [&]
    {
        page->during([&]
        {
            QEventLoop dialog;
            QTimer::singleShot(0, &dialog, [&]
            {
                page->reportCrash(u"crashed"_s);
                h.config.settings.activeServiceId.clear(); // Nothing will bring it back.
                h.manager->sync(h.config);
                h.time += 2 * Second;
                h.manager->tick();
            });
            QTimer::singleShot(600, &dialog, &QEventLoop::quit);
            dialog.exec();
            survived = h.views.live == 1;
        });
    });
    QObject::connect(h.manager.get(), &ServiceManager::profileIdle, &application, &QEventLoop::quit);
    QTimer::singleShot(5'000, &application, &QEventLoop::quit);
    application.exec();
    QVERIFY(survived);
    QCOMPARE(h.views.destroyedWhileBusy, 0);
    QCOMPARE(h.views.live, 0);
    QCOMPARE(h.idleProfiles, QStringList { u"a"_s });
}

void LifecycleTest::otherViewsGoDuringANestedEventLoop()
{
    // A box that the page in front opened stays open over the weekend.
    Harness h({ makeService(u"a"_s), makeService(u"b"_s), makeService(u"c"_s) });
    h.select(u"b"_s);
    h.select(u"c"_s);
    FakeWebView* const box = h.view(u"b"_s);
    const QPointer<FakeWebView> idle = h.view(u"a"_s);
    bool idleWent = false;
    bool boxStayed = false;
    QEventLoop application;
    QTimer::singleShot(0, &application, [&]
    {
        box->during([&]
        {
            QEventLoop dialog;
            QTimer::singleShot(0, &dialog, [&] { h.advance(10 * Minute); });
            QTimer::singleShot(600, &dialog, &QEventLoop::quit);
            dialog.exec();
            idleWent = !idle;
            boxStayed = h.views.live == 2 && !h.manager->view(u"b"_s);
        });
    });
    QTimer::singleShot(1'500, &application, &QEventLoop::quit);
    application.exec();
    QVERIFY(idleWent);
    QVERIFY(boxStayed);
    QCOMPARE(h.views.destroyedWhileBusy, 0);
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.idleProfiles, (QStringList { u"a"_s, u"b"_s }));
}

void LifecycleTest::lateAnswersAreIgnored()
{
    FakeWebViews::Callback late;
    FakeWebViews::Callback later;
    {
        Background h;
        h.a()->reply = FakeWebView::Reply::Later;
        QVERIFY(h.manager->sleep(u"a"_s));
        h.advance(5 * Second);
        QVERIFY(h.asleep(u"a"_s));
        late = h.views.unanswered.takeFirst();

        // The app has a new view by the time the old one's answer turns up, with a question of its own.
        h.select(u"a"_s);
        h.select(u"b"_s);
        h.a()->reply = FakeWebView::Reply::Later;
        QVERIFY(h.manager->sleep(u"a"_s));
        late(GuestState { true, false, 0, false });
        Harness::pump();
        QVERIFY(h.manager->view(u"a"_s));
        QCOMPARE(h.views.live, 2);

        // Only one answer counts.
        later = h.views.unanswered.takeFirst();
        later(GuestState { true, false, 0, true });
        later(GuestState { true, false, 0, false });
        QVERIFY(h.manager->view(u"a"_s));
    }
    late(GuestState { true, true, 1, true });
    later(GuestState { true, false, 0, false });
}

void LifecycleTest::destroyingTheManagerIsSilentAndComplete()
{
    Harness h({ makeService(u"a"_s), makeService(u"b"_s, Home, true), makeService(u"c"_s, Home, true),
        makeService(u"d"_s, Home, true) });
    // One view in every stage: selected, being asked, about to restart, and closed but not yet deleted.
    h.view(u"b"_s)->reply = FakeWebView::Reply::Later;
    QVERIFY(h.manager->sleep(u"b"_s));
    h.view(u"c"_s)->reportCrash(u"crashed"_s);
    QVERIFY(h.manager->sleep(u"d"_s));
    QCOMPARE(h.views.live, 4);
    const auto signalsSeen = [&h] { return h.closing.size() + h.changed.size() + h.idleProfiles.size() + h.shown.size(); };
    const auto before = signalsSeen();
    // A view that calls out while it dies finds a manager that no longer does anything.
    ServiceManager* const dying = h.manager.get();
    int calls = 0;
    for (const auto& page : h.views.all)
    {
        page->onDestroy = [dying, &h, &calls]
        {
            ++calls;
            QVERIFY(dying->loadedIds().isEmpty());
            dying->retryFailed();
            dying->tick();
            for (const FakeWebViews::Callback& late : h.views.unanswered) { late(GuestState { true, false, 0, false }); }
        };
    }
    h.manager.reset();
    QCOMPARE(h.views.live, 0);
    QCOMPARE(calls, 4);
    QCOMPARE(signalsSeen(), before);
    Harness::pump();
    QCOMPARE(signalsSeen(), before);
    QCOMPARE(h.views.created, 4);
}

void LifecycleTest::theInternalTimerIsEnough()
{
    // No tick() here: only real time and the event loop, on a clock that was moved close to each deadline.
    FakeWebViews views;
    QElapsedTimer real;
    real.start();
    qint64 offset = 0;
    ServiceManager manager([&](const Service& service) { return std::make_unique<FakeWebView>(views, service); },
        [&] { return offset + real.elapsed(); });
    HubConfig config;
    config.services = { makeService(u"a"_s), makeService(u"b"_s) };
    config.settings.activeServiceId = u"a"_s;
    manager.sync(config);
    config.settings.activeServiceId = u"b"_s;
    manager.sync(config);

    offset += 10 * Minute - 300;
    manager.sync(config);
    QTest::qWait(20);
    QCOMPARE(views.live, 2);
    QTRY_COMPARE_WITH_TIMEOUT(views.live, 1, 3'000);

    views.last()->reportCrash(u"crashed"_s);
    offset += 2 * Second - 100;
    manager.sync(config);
    QTRY_COMPARE_WITH_TIMEOUT(views.created, 3, 3'000);
    QTRY_COMPARE_WITH_TIMEOUT(views.live, 1, 3'000);
}

// ---- Short checks ---------------------------------------------------------------------------------------------

void LifecycleTest::aCheckChangesNothing()
{
    Checked h;
    QVERIFY(h.asleep(u"a"_s));
    const ServiceState before = h.manager->state(u"a"_s);
    QList<bool> mutedAtLoad;
    connect(h.manager.get(), &ServiceManager::viewCreated, h.manager.get(), [&](const QString&, WebView* made)
    {
        auto* const page = static_cast<FakeWebView*>(made);
        page->onLoad = [page, &mutedAtLoad] { mutedAtLoad = page->mutes; };
    });
    FakeWebView* const page = h.look();
    QVERIFY(page && h.manager->isLooking(u"a"_s));
    QCOMPARE(h.views.live, 2);
    QCOMPARE(h.created, QStringList { u"a"_s });
    QCOMPARE(h.manager->serviceIdFor(page), u"a"_s);
    QCOMPARE(page->loads, QList<QUrl> { Mail });            // At home, not where the user was.
    QCOMPARE(mutedAtLoad, QList<bool> { true });

    const auto isAsBefore = [&]
    {
        Harness::pump();
        return h.manager->state(u"a"_s) == before && !h.manager->view(u"a"_s) && h.changed.isEmpty()
            && h.manager->loadedIds() == QStringList { u"b"_s };
    };
    QVERIFY(isAsBefore());
    const QList<std::function<void()>> events {
        [&] { page->reportCommit(SignIn); }, [&] { page->reportCommit(Inbox); },
        [&] { page->reportUrl(QUrl(u"https://mail.google.com/mail/u/0/#spam"_s)); },
        [&] { page->reportTitle(u"Inbox (3)"_s); }, [&] { page->reportLoading(true); }, [&] { page->reportLoading(false); },
        [&] { page->reportHistory(true, true); }, [&] { page->reportAudible(true); }, [&] { page->reportAudible(false); },
        // Whoever means the app finds it asleep.
        [&] { QVERIFY(!h.manager->sleep(u"a"_s, true)); }, [&] { h.manager->reload(u"a"_s, false); }, [&] { h.manager->retryFailed(); },
        [&] { h.manager->protectCapture(u"a"_s); }, [&] { h.manager->sleepOldest(0); }, [&] { h.sync(); }, [&] { h.advance(60 * Minute); },
    };
    for (qsizetype i = 0; i < events.size(); ++i) { events.at(i)(); QVERIFY2(isAsBefore(), qPrintable(QString::number(i))); }
    QCOMPARE(h.manager->landingUrl(u"a"_s), Inbox);
    QCOMPARE(page->questions + page->reloads, 0);
    QCOMPARE(page->loads.size(), 1);
    QVERIFY(h.manager->isLooking(u"a"_s) && h.idleProfiles.isEmpty() && h.closing.isEmpty());

    h.manager->endLook(u"a"_s);
    QVERIFY(!h.manager->isLooking(u"a"_s));
    QVERIFY(isAsBefore());
    QCOMPARE(h.views.live, 1);
    QCOMPARE(h.closing, QStringList { u"a"_s });
    QCOMPARE(h.looksClosed, QStringList { u"a"_s });
    QCOMPARE(h.idleProfiles, QStringList { u"a"_s });       // Its sign-in can be encrypted again.
    QCOMPARE(h.dozedOff, QStringList());
    QVERIFY(h.looksBroken.isEmpty());
    h.manager->endLook(u"a"_s);
    h.manager->endLook(u"nobody"_s);
    QCOMPARE(h.opensAt(), Checked::Deep);
    QVERIFY(h.manager->state(u"a"_s).woken);
    QCOMPARE(h.view(u"a"_s)->mutes, QList<bool>());

    // One that nobody has opened yet. What its page asks for is judged by where that page is at home.
    Harness unopened({ makeService(u"b"_s), makeChecked(u"a"_s) });
    QVERIFY(unopened.manager->look(u"a"_s));
    unopened.views.last()->reportCommit(Inbox);
    QCOMPARE(unopened.manager->landingUrl(u"a"_s), Inbox);
    unopened.manager->endLook(u"a"_s);
    QVERIFY(unopened.manager->landingUrl(u"a"_s).isEmpty());
    unopened.select(u"a"_s);
    QVERIFY(!unopened.manager->state(u"a"_s).woken);
}

void LifecycleTest::aCheckMayLeaveAMark()
{
    {
        // There is something new, so the app opens where that is.
        Checked h;
        h.look()->reportCommit(Inbox);
        h.manager->endLook(u"a"_s, LookEnd::ToHome);
        Harness::pump();
        QVERIFY(h.changed.isEmpty());
        QCOMPARE(h.opensAt(), Mail);
    }
    {
        Checked h;
        h.look()->reportCommit(SignIn);
        h.manager->endLook(u"a"_s);                         // Nobody has said that it is signed out.
        Harness::pump();
        QVERIFY(!h.manager->state(u"a"_s).signedOut && h.changed.isEmpty());

        h.look()->reportCommit(SignIn);
        h.manager->endLook(u"a"_s, LookEnd::SignedOut);
        Harness::pump();
        QVERIFY(h.manager->state(u"a"_s).signedOut && h.asleep(u"a"_s));
        QCOMPARE(h.changed, QStringList { u"a"_s });
        QVERIFY(!h.look());                                 // Until somebody has signed in again.
        QCOMPARE(h.opensAt(), Checked::Deep);
        h.view(u"a"_s)->reportCommit(SignIn);
        QVERIFY(h.manager->state(u"a"_s).signedOut);
        h.view(u"a"_s)->reportCommit(Inbox);
        h.select(u"b"_s);
        h.advance(10 * Minute);
        QVERIFY(h.asleep(u"a"_s) && !h.manager->state(u"a"_s).signedOut);
        QVERIFY(h.look());
    }
}

void LifecycleTest::whoCanBeChecked()
{
    // Whether it can, and whether that is so again after the second step.
    const auto can = [](const std::function<void(Checked&)>& prepare, const std::function<void(Checked&)>& undo = {})
    {
        Checked h;
        prepare(h);
        const int views = h.views.created;
        const bool isPossible = h.manager->canLook(u"a"_s);
        const bool first = h.look();
        if (first != isPossible || first != (h.views.created == views + 1) || first != h.manager->isLooking(u"a"_s)) { return u"it lies"_s; }
        if (!undo) { return first ? u"yes"_s : u"no"_s; }
        undo(h);
        return (first ? u"yes, "_s : u"no, "_s) + (h.look() ? u"yes"_s : u"no"_s);
    };
    QCOMPARE(can([](Checked&) {}), u"yes"_s);
    QCOMPARE(can([](Checked& h) { h.select(u"a"_s); }, [](Checked& h) { h.select(u"b"_s); }), u"no, no"_s);     // Open, and then only idle.
    QCOMPARE(can([](Checked& h) { h.select({}); }), u"yes"_s);
    QCOMPARE(can([](Checked& h) { h.service(u"a"_s).enabled = false; h.sync(); },
                 [](Checked& h) { h.service(u"a"_s).enabled = true; h.sync(); }), u"no, yes"_s);
    QCOMPARE(can([](Checked& h) { h.manager->lock({ u"a"_s }); }, [](Checked& h) { h.manager->unlock({ u"a"_s }); Harness::pump(); }), u"no, yes"_s);
    QCOMPARE(can([](Checked& h) { h.service(u"a"_s).shortChecks = false; h.sync(); }), u"no"_s);
    QCOMPARE(can([](Checked& h) { h.service(u"a"_s).keepAlive = true; h.sync(); }), u"no"_s);
    QCOMPARE(can([](Checked& h) { h.service(u"a"_s).url = Home; h.sync(); }), u"no"_s);                          // Not one of those apps.
    QCOMPARE(can([](Checked& h) { h.manager->popupOpened(u"a"_s); }, [](Checked& h) { h.manager->popupClosed(u"a"_s); }), u"no, yes"_s);

    Checked h;
    QVERIFY(!h.manager->look(u"nobody"_s) && !h.manager->look(u"b"_s) && !h.manager->look({}));
    QVERIFY(h.look());
    QVERIFY(!h.look());                                     // One is enough.
    // Nor while the last page is still about to go.
    int tries = 0;
    connect(h.manager.get(), &ServiceManager::viewClosing, h.manager.get(), [&](const QString& id) { ++tries; QVERIFY(!h.manager->look(id)); });
    h.manager->endLook(u"a"_s);
    QCOMPARE(tries, 1);
    QVERIFY(!h.manager->look(u"a"_s));
    Harness::pump();
    QVERIFY(h.look());
}

void LifecycleTest::anAppThatCrashedCanBeChecked()
{
    Checked h;
    h.select(u"a"_s);
    h.view(u"a"_s)->reportCommit(Inbox);
    h.select(u"b"_s);
    h.view(u"a"_s)->reportCrash(u"crashed"_s);
    Harness::pump();
    const ServiceState before = h.manager->state(u"a"_s);
    QCOMPARE(before.status, ServiceStatus::Error);
    FakeWebView* const page = h.look();
    QVERIFY(page);
    page->reportCommit(Inbox);
    QCOMPARE(h.manager->state(u"a"_s), before);
    h.manager->endLook(u"a"_s);
    QCOMPARE(h.manager->state(u"a"_s), before);
    Harness::pump();
    h.look()->reportCommit(Inbox);
    h.select(u"a"_s);
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);      // The page of the check is well.
}

void LifecycleTest::openingTheAppTakesItsCheckOver()
{
    const QUrl folder(u"https://mail.google.com/mail/u/0/#spam"_s);
    for (int stage = 0; stage < 4; ++stage)
    {
        Checked h;
        FakeWebView* const page = h.look();
        if (stage > 0) { page->reportCommit(stage == 1 ? SignIn : Inbox); }
        if (stage == 3) { page->reportUrl(folder); page->reportAudible(true); }
        h.changed.clear();
        h.select(u"a"_s);
        QVERIFY(!h.manager->isLooking(u"a"_s));
        QCOMPARE(h.created, QStringList { u"a"_s });        // No second page, and this one where it was.
        QVERIFY(h.closing.isEmpty());
        QCOMPARE(h.views.live, 2);
        QCOMPARE(h.view(u"a"_s), page);
        QCOMPARE(h.manager->activeView(), page);
        QCOMPARE(h.shown.last(), page);
        QCOMPARE(page->loads, QList<QUrl> { Mail });
        QCOMPARE(page->mutes, (QList<bool> { true, false }));
        QCOMPARE(page->zooms.size(), 1);
        QVERIFY(h.changed.contains(u"a"_s));
        const ServiceState state = h.manager->state(u"a"_s);
        QCOMPARE(state.status, stage == 0 ? ServiceStatus::Loading : ServiceStatus::Active);
        QCOMPARE(state.blank, stage == 0);
        QCOMPARE(state.signedOut, stage == 1);
        QVERIFY(state.woken && state.hasView && !state.manuallySlept);
        h.manager->endLook(u"a"_s, LookEnd::SignedOut);     // Too late.
        QCOMPARE(h.manager->state(u"a"_s), state);

        page->reportCommit(Inbox);
        page->reportAudible(false);
        QCOMPARE(h.status(u"a"_s), ServiceStatus::Active);
        QCOMPARE(h.manager->landingUrl(u"a"_s), Inbox);
        page->reportUrl(folder);
        h.select(u"b"_s);
        h.advance(10 * Minute);
        QVERIFY(h.asleep(u"a"_s) && h.looksClosed.isEmpty());
        QCOMPARE(h.opensAt(), folder);
    }
}

void LifecycleTest::aCheckThatIsOpenedIsAPageLikeAnyOther()
{
    Checked h;
    FakeWebView* const page = h.look();
    h.manager->popupOpened(u"a"_s);                         // A file is being saved, say. It counts on.
    h.select(u"a"_s);
    page->reportFailure(LoadFailure::Network, u"net::ERR_FAILED"_s);
    Harness::pump();
    QVERIFY(h.looksBroken.isEmpty());
    QCOMPARE(h.status(u"a"_s), ServiceStatus::Error);
    h.advance(5 * Second);
    QCOMPARE(page->loads, (QList<QUrl> { Mail, Mail }));
    page->reportCommit(Inbox);
    h.select(u"b"_s);
    h.advance(60 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::Popup);
    h.manager->popupClosed(u"a"_s);
    h.advance(0);
    QVERIFY(h.asleep(u"a"_s));

    // One that ends without a document, such as an address that only starts a download, is over when it is over.
    FakeWebView* const second = h.look();
    second->reportLoading(false);
    Harness::pump();
    h.select(u"a"_s);
    QVERIFY(!h.manager->state(u"a"_s).blank);
}

void LifecycleTest::stayAwakeTakesTheCheckOver()
{
    for (const bool isSignedOut : { false, true })
    {
        Checked h;
        h.select(u"a"_s);
        h.select(u"b"_s);
        QVERIFY(h.manager->sleep(u"a"_s));                  // By hand, and it can be checked all the same.
        Harness::pump();
        h.created.clear();
        h.closing.clear();
        FakeWebView* const page = h.look();
        page->reportCommit(isSignedOut ? SignIn : Inbox);
        h.service(u"a"_s).keepAlive = true;
        h.sync();
        QVERIFY(!h.manager->isLooking(u"a"_s));
        QCOMPARE(h.created, QStringList { u"a"_s });
        QCOMPARE(h.view(u"a"_s), page);
        QCOMPARE(page->mutes, (QList<bool> { true, false }));
        QCOMPARE(h.protection(u"a"_s), isSignedOut ? Protection::None : Protection::KeepAlive);
        h.advance(60 * Minute);
        QCOMPARE(h.asleep(u"a"_s), isSignedOut);
        QCOMPARE(h.manager->state(u"a"_s).signedOut, isSignedOut);
    }
}

void LifecycleTest::whatEndsACheck()
{
    const auto afterwards = [](const std::function<void(Checked&)>& end, bool isCommitted)
    {
        Checked h;
        FakeWebView* const page = h.look();
        if (isCommitted) { page->reportCommit(SignIn); }
        end(h);
        Harness::pump();
        QStringList said;
        if (h.manager->isLooking(u"a"_s) || h.views.live != h.manager->loadedIds().size()) { said.append(u"still there"_s); }
        if (h.manager->view(u"a"_s)) { said.append(u"an ordinary page"_s); }
        if (h.looksClosed != QStringList { u"a"_s } || !h.looksBroken.isEmpty()) { said.append(u"told wrongly"_s); }
        if (h.manager->state(u"a"_s).signedOut) { said.append(u"signed out"_s); }
        if (!h.idleProfiles.contains(u"a"_s)) { said.append(u"the profile is held"_s); }
        h.advance(60 * Minute);
        if (h.manager->view(u"a"_s) || h.views.live != 1) { said.append(u"came back"_s); }
        return said.join(u", "_s);
    };
    for (const bool isCommitted : { false, true })
    {
        QCOMPARE(afterwards([](Checked& h) { h.manager->endLook(u"a"_s); }, isCommitted), QString());
        QCOMPARE(afterwards([](Checked& h) { h.service(u"a"_s).enabled = false; h.sync(); }, isCommitted), QString());
        QCOMPARE(afterwards([](Checked& h) { h.config.services.removeFirst(); h.sync(); }, isCommitted), QString());
        QCOMPARE(afterwards([](Checked& h) { h.service(u"a"_s).shortChecks = false; h.sync(); }, isCommitted), QString());
        QCOMPARE(afterwards([](Checked& h) { h.service(u"a"_s).url = Inbox; h.sync(); }, isCommitted), QString());
        QCOMPARE(afterwards([](Checked& h) { h.manager->lock({ u"a"_s }); }, isCommitted), QString());
        QCOMPARE(afterwards([](Checked& h) { h.manager->lock({ u"a"_s }); h.manager->unlock({ u"a"_s }); }, isCommitted), QString());
        QCOMPARE(afterwards([](Checked& h)
        {
            QStringList closed { u"not called"_s };
            QVERIFY(h.manager->reopenPages([&] { closed = h.closing; }));
            QCOMPARE(closed, (QStringList { u"a"_s, u"b"_s }));
        }, isCommitted), QString());
    }

    // An engine that can't start again now leaves the check alone, too.
    Checked h;
    QVERIFY(h.look());
    h.view(u"b"_s)->reportAudible(true);
    QVERIFY(!h.manager->reopenPages([] {}));
    QVERIFY(h.manager->isLooking(u"a"_s));
    // And nobody hears of the end of the program.
    h.manager.reset();
    QCOMPARE(h.views.live, 0);
    QVERIFY(h.closing.isEmpty() && h.looksBroken.isEmpty());
}

void LifecycleTest::aBrokenCheckIsToldOnceAndNotRepeated()
{
    const QList<std::function<void(FakeWebView&)>> faults {
        [](FakeWebView& page) { page.reportFailure(LoadFailure::Network, u"net::ERR_FAILED"_s); },
        [](FakeWebView& page) { page.reportFailure(LoadFailure::InUse, QString()); },
        [](FakeWebView& page) { page.reportCommit(SignIn); page.reportCrash(u"crashed"_s); },
        [](FakeWebView& page) { page.reportCrash(u"crashed"_s); page.reportFailure(LoadFailure::Other, QString()); },
        [](FakeWebView& page) { page.reportCommit(Inbox); page.reportRefusal(); },
    };
    for (const bool atOnce : { false, true })
    {
        for (const auto& fault : faults)
        {
            Checked h;
            const ServiceState before = h.manager->state(u"a"_s);
            const auto made = connect(h.manager.get(), &ServiceManager::viewCreated, h.manager.get(), [&fault, atOnce](const QString&, WebView* view)
            {
                auto* const page = static_cast<FakeWebView*>(view);
                if (atOnce) { page->onLoad = [page, &fault] { fault(*page); }; }
            });
            connect(h.manager.get(), &ServiceManager::lookBroke, h.manager.get(), [&h]
            {
                // Whoever counts checks hears that it broke before he hears that it is over.
                QVERIFY(h.looksClosed.isEmpty());
            });
            QVERIFY(h.manager->look(u"a"_s));
            disconnect(made);
            if (!atOnce) { fault(*h.views.last()); }
            QCOMPARE(h.looksBroken, QStringList { u"a"_s });
            QCOMPARE(h.looksClosed, QStringList { u"a"_s });
            Harness::pump();
            QVERIFY(!h.manager->isLooking(u"a"_s));
            QCOMPARE(h.manager->state(u"a"_s), before);
            QVERIFY(h.changed.isEmpty());
            QCOMPARE(h.views.destroyedWhileBusy, 0);
            h.advance(60 * Minute);
            h.manager->retryFailed();
            Harness::pump();
            QCOMPARE(h.created.size(), 1);
            QCOMPARE(h.looksBroken.size(), 1);
            QCOMPARE(h.idleProfiles, QStringList { u"a"_s });
            QCOMPARE(h.opensAt(), Checked::Deep);
        }
    }

    Checked h;
    h.factoryFailures = 1;
    QVERIFY(h.manager->look(u"a"_s));
    QCOMPARE(h.looksBroken, QStringList { u"a"_s });
    QVERIFY(h.closing.isEmpty() && h.changed.isEmpty() && !h.manager->isLooking(u"a"_s));
    QVERIFY(h.look());
}

void LifecycleTest::aCheckThatIsNotThereYetIsNotTakenOver()
{
    FakeWebViews views;
    HubConfig config;
    config.services = { makeChecked(u"a"_s), makeService(u"b"_s) };
    config.settings.activeServiceId = u"b"_s;
    std::unique_ptr<ServiceManager> manager;
    manager = std::make_unique<ServiceManager>(
        [&](const Service& service) -> std::unique_ptr<WebView>
        {
            auto view = std::make_unique<FakeWebView>(views, service);
            // Opened while the engine is still making the page of the check.
            if (manager->isLooking(u"a"_s)) { config.settings.activeServiceId = u"a"_s; manager->sync(config); }
            return view;
        },
        [] { return qint64(0); });
    manager->sync(config);
    QVERIFY(manager->look(u"a"_s));
    Harness::pump();
    QVERIFY(!manager->isLooking(u"a"_s));
    QCOMPARE(views.live, 2);
    QCOMPARE(views.created, 3);
    const auto* const page = static_cast<FakeWebView*>(manager->activeView());
    QVERIFY(page && page->mutes.isEmpty());
    QCOMPARE(page->loads, QList<QUrl> { Mail });
}

void LifecycleTest::aPageThatOpensWhileACheckClosesIsNone()
{
    Checked h;
    const WebView* const page = h.look();
    QList<bool> isLook;
    connect(h.manager.get(), &ServiceManager::viewCreated, h.manager.get(), [&](const QString&, WebView* made)
    {
        isLook.append(h.manager->isLook(made));
    });
    connect(h.manager.get(), &ServiceManager::viewClosing, h.manager.get(), [&]
    {
        h.select(u"a"_s);
        QVERIFY(h.manager->isLook(page));                   // Whoever hears of its end after this one still knows.
    });
    h.manager->endLook(u"a"_s);
    QVERIFY(!h.manager->isLook(page));                      // The next page may get the same address in memory.
    Harness::pump();
    QCOMPARE(isLook, QList<bool> { false });
    QCOMPARE(h.view(u"a"_s)->mutes, QList<bool>());
    QVERIFY(!h.manager->isLook(h.view(u"a"_s)) && !h.manager->isLook(nullptr));
}

void LifecycleTest::aCheckedAppSleepsEvenWhenIdleAppsDoNot()
{
    Harness h({ makeChecked(u"a"_s), makeService(u"b"_s), makeChecked(u"c"_s), makeService(u"d"_s) });
    QSignalSpy spare(h.manager.get(), &ServiceManager::spareAppsChanged);
    h.config.settings.memorySaver = false;
    h.service(u"c"_s).keepAlive = true;                     // That wins.
    for (const QString& id : { u"b"_s, u"c"_s, u"d"_s }) { h.select(id); }
    QCOMPARE(spare.size(), 1);                              // A computer that is short of memory can have it earlier.
    h.view(u"a"_s)->guest.draft = true;
    h.advance(10 * Minute);
    QCOMPARE(h.protection(u"a"_s), Protection::Draft);      // What holds any app holds this one.
    h.view(u"a"_s)->guest.draft = false;
    h.advance(10 * Minute);
    QVERIFY(h.asleep(u"a"_s));
    QCOMPARE(h.manager->loadedIds(), (QStringList { u"b"_s, u"c"_s, u"d"_s }));

    // It is not opened again for that.
    h.manager->lock({ u"a"_s });
    h.manager->unlock({ u"a"_s });
    h.advance(60 * Minute);
    QCOMPARE(h.manager->loadedIds(), (QStringList { u"b"_s, u"c"_s, u"d"_s }));

    // Nor when it starts over, which happens once, also if a check comes between.
    const QUrl company(u"https://portal.example.org/"_s);
    for (const bool isCheck : { false, true })
    {
        h.views.all.clear();
        if (isCheck) { QVERIFY(h.manager->look(u"a"_s)); } else { h.select(u"a"_s); }
        h.views.last()->reportCommit(SignIn);
        h.views.last()->reportCommit(company);
        h.select(u"a"_s);
        h.select(u"d"_s);
        h.advance(10 * Minute);
        QCOMPARE(h.manager->loadedIds(), (QStringList { u"b"_s, u"c"_s, u"d"_s }));
    }
    h.select(u"a"_s);
    QCOMPARE(h.view(u"a"_s)->loads, QList<QUrl> { company });

    // Without the checks it is like the others.
    h.service(u"a"_s).shortChecks = false;
    h.select(u"a"_s);
    h.select(u"d"_s);
    h.advance(60 * Minute);
    QCOMPARE(h.views.live, 4);
}

// ---- Random operations ----------------------------------------------------------------------------------------

namespace
{

void addSeeds()
{
    QTest::addColumn<quint32>("seed");
    for (quint32 seed = 1; seed <= 8; ++seed) { QTest::addRow("seed %u", seed) << seed; }
}

const QStringList RandomIds { u"a"_s, u"b"_s, u"c"_s, u"d"_s, u"e"_s, u"f"_s };

/** Every second one is an app that can be checked. */
Service makeRandom(const QString& id, bool keepAlive, bool isChecked)
{
    Service service = isChecked ? makeChecked(id) : makeService(id);
    service.keepAlive = keepAlive;
    return service;
}

/** The rules in their simplest form, for pages that answer at once and have nothing to protect. */
struct Model
{
    struct App
    {
        bool enabled = true;
        bool keepAlive = false;
        bool isGmail = false;
        bool shortChecks = false;     ///< And it can be checked.
        bool looking = false;         ///< The page of a check is there. Then there is no other one.
        bool loaded = false;
        bool manual = false;
        int popups = 0;
        qint64 since = 0;
    };

    std::map<QString, App> apps;
    QString active;
    bool saver = true;

    void apply(qint64 now)
    {
        for (auto& [id, app] : apps)
        {
            const bool selected = id == active;
            if (selected) { app.manual = false; }
            if (!app.enabled) { app.loaded = app.looking = false; continue; }
            if (app.looking && (selected || app.keepAlive))
            {
                app.looking = false;
                app.loaded = true;                          // Since the check began.
                app.manual = false;
            }
            if (!app.shortChecks) { app.looking = false; }
            if (!app.loaded && (selected || (app.keepAlive && !app.manual)))
            {
                app.loaded = true;
                app.manual = false;
                app.since = now;
            }
            const bool held = selected || app.keepAlive || app.popups > 0 || (!saver && !app.shortChecks);
            if (app.loaded && !held && now - app.since >= 10 * Minute) { app.loaded = false; }
        }
    }

    QStringList loaded() const
    {
        QStringList ids;
        for (const auto& [id, app] : apps) { if (app.loaded) { ids.append(id); } }
        return ids;
    }

    int checks() const
    {
        return static_cast<int>(std::ranges::count_if(apps, [](const auto& item) { return item.second.looking; }));
    }
};

} // namespace

void LifecycleTest::randomOperationsMatchTheModel_data() { addSeeds(); }

void LifecycleTest::randomOperationsMatchTheModel()
{
    QFETCH(quint32, seed);
    QRandomGenerator random(seed);
    Harness h({});
    Model model;
    int checks = 0;
    int takenOver = 0;

    for (int operation = 0; operation < 1'000; ++operation)
    {
        const QString id = RandomIds.at(random.bounded(RandomIds.size()));
        const auto known = model.apps.find(id);
        const bool exists = known != model.apps.end();
        const QString previous = model.active;
        switch (random.bounded(15))
        {
        case 12:
        case 13:
        {
            QVERIFY(exists || !h.manager->look(id));
            for (auto& [name, app] : model.apps)
            {
                const bool expected = app.enabled && app.shortChecks && !app.keepAlive && !app.loaded && !app.looking && app.popups == 0;
                QCOMPARE(h.manager->look(name), expected);
                if (expected) { app.looking = true; app.since = h.time; ++checks; }
            }
            break;
        }
        case 14:
            if (exists) { known->second.looking = false; }
            h.manager->endLook(id, random.bounded(2) == 0 ? LookEnd::Plain : LookEnd::ToHome);
            break;
        case 0:
        case 1:
        case 2:
        case 3:
            h.config.settings.activeServiceId = id;
            break;
        case 4:
        case 5:
            if (exists)
            {
                const bool expected = known->second.loaded && id != model.active && known->second.popups == 0;
                QCOMPARE(h.manager->sleep(id), expected);
                if (expected) { known->second.loaded = false; known->second.manual = true; }
            }
            else
            {
                QVERIFY(!h.manager->sleep(id));
            }
            break;
        case 6:
        case 7:
            h.time += random.bounded(12 * int(Minute));
            break;
        case 8:
            if (!exists) { break; }
            h.service(id).enabled = !h.service(id).enabled || random.bounded(3) != 0;
            known->second.enabled = h.service(id).enabled;
            break;
        case 9:
            if (!exists) { break; }
            h.service(id).keepAlive = !h.service(id).keepAlive && random.bounded(2) == 0;
            known->second.keepAlive = h.service(id).keepAlive;
            h.service(id).shortChecks = random.bounded(4) != 0;
            known->second.shortChecks = known->second.isGmail && h.service(id).shortChecks;
            break;
        case 10:
            if (exists && random.bounded(3) != 0) { break; }
            if (exists)
            {
                h.config.services.removeIf([&id](const Service& service) { return service.id == id; });
                model.apps.erase(known);
            }
            else
            {
                const bool keepAlive = random.bounded(4) == 0;
                const bool isChecked = random.bounded(2) == 0;
                h.config.services.append(makeRandom(id, keepAlive, isChecked));
                Model::App app;
                app.keepAlive = keepAlive;
                app.isGmail = app.shortChecks = isChecked;
                app.since = h.time;
                model.apps.emplace(id, app);
            }
            break;
        case 11:
            if (random.bounded(4) == 0)
            {
                h.config.settings.memorySaver = !h.config.settings.memorySaver || random.bounded(2) == 0;
                model.saver = h.config.settings.memorySaver;
            }
            else if (exists && known->second.popups > 0) { h.manager->popupClosed(id); --known->second.popups; }
            else if (exists) { h.manager->popupOpened(id); ++known->second.popups; }
            break;
        }

        const auto selected = model.apps.find(h.config.settings.activeServiceId);
        model.active = selected != model.apps.end() && selected->second.enabled ? selected->first : QString();
        if (const auto left = model.apps.find(previous); previous != model.active && left != model.apps.end())
        {
            left->second.since = h.time;
        }
        const auto closed = h.looksClosed.size();
        const int before = model.checks();
        h.manager->sync(h.config);
        h.manager->tick();
        Harness::pump();
        model.apply(h.time);
        takenOver += before - model.checks() - static_cast<int>(h.looksClosed.size() - closed);

        QCOMPARE(h.manager->loadedIds(), model.loaded());
        QCOMPARE(h.views.live, model.loaded().size() + model.checks());
        QCOMPARE(h.created.size() - h.closing.size(), h.views.live);
        QCOMPARE(h.manager->activeView(), model.active.isEmpty() ? nullptr : h.manager->view(model.active));
        for (const auto& [name, app] : model.apps)
        {
            QCOMPARE(h.manager->state(name).manuallySlept, app.manual);
            QCOMPARE(h.manager->isLooking(name), app.looking);
        }
    }
    QVERIFY(h.views.created > 50); // The sequence really did load and release a lot.
    QVERIFY(checks > 5 && takenOver > 0 && !h.looksClosed.isEmpty());
    h.manager.reset();
    QCOMPARE(h.views.live, 0);
}

void LifecycleTest::misbehavingPagesNeverLeak_data() { addSeeds(); }

void LifecycleTest::misbehavingPagesNeverLeak()
{
    QFETCH(quint32, seed);
    QRandomGenerator random(seed);
    Harness h({});
    std::map<QString, ServiceState> announced;
    int depth = 0;

    std::function<void()> operate;
    const std::function<void()> interfereNow = [&] { if (depth < 4) { operate(); } };
    const auto script = [&random](FakeWebView& page)
    {
        page.reply = random.bounded(3) == 0 ? FakeWebView::Reply::Later : FakeWebView::Reply::AtOnce;
        page.guest = GuestState { random.bounded(4) != 0, random.bounded(4) == 0, random.bounded(6) == 0 ? 1 : 0, random.bounded(4) == 0 };
        FakeWebView* const self = &page;
        const int mood = random.bounded(8);
        page.onLoad = nullptr;
        if (mood == 0) { page.onLoad = [self] { self->reportCrash(u"crashed"_s); }; }
        if (mood == 1) { page.onLoad = [self] { self->reportFailure(LoadFailure::Network, u"No connection"_s); }; }
        if (mood == 2) { page.onLoad = [self] { self->reportCommit(Home); }; }
    };
    operate = [&]
    {
        ++depth;
        const QString id = RandomIds.at(random.bounded(RandomIds.size()));
        const auto known = std::find_if(h.config.services.begin(), h.config.services.end(), [&id](const Service& service) { return service.id == id; });
        const bool exists = known != h.config.services.end();
        // Any page may speak, also one that was closed and waits to be deleted.
        h.views.all.removeAll(nullptr);
        FakeWebView* const page = h.views.all.isEmpty() ? nullptr : h.views.at(random.bounded(h.views.all.size()));
        switch (random.bounded(24))
        {
        case 20:
        case 21: h.manager->look(id); break;
        case 22: h.manager->endLook(id, LookEnd(random.bounded(3))); break;
        case 23: if (random.bounded(8) == 0) { h.manager->reopenPages(interfereNow); } break;
        case 0:
        case 1:
        case 2: h.config.settings.activeServiceId = id; h.manager->sync(h.config); break;
        case 3: h.manager->sleep(id, random.bounded(2) == 0); break;
        case 4: h.time += random.bounded(15 * int(Minute)); h.manager->tick(); break;
        case 5: h.time += random.bounded(20 * int(Second)); h.manager->tick(); break;
        case 6: if (exists) { known->enabled = !known->enabled || random.bounded(3) != 0; h.manager->sync(h.config); } break;
        case 7: if (exists) { known->keepAlive = !known->keepAlive; h.manager->sync(h.config); } break;
        case 8:
            if (exists && random.bounded(3) != 0) { break; }
            if (exists) { h.config.services.erase(known); announced.erase(id); }
            else { h.config.services.append(makeRandom(id, random.bounded(2) == 0, random.bounded(2) == 0)); }
            h.manager->sync(h.config);
            break;
        case 9: h.manager->reloadActive(random.bounded(2) == 0); break;
        case 10: h.manager->goHome(); break;
        case 11: h.manager->retryFailed(); break;
        case 12: if (random.bounded(3) == 0) { h.manager->popupOpened(id); } break;
        case 13: h.manager->popupClosed(id); break;
        case 14: h.manager->protectCapture(id); break;
        case 15: if (page) { if (random.bounded(3) == 0) { page->reportRefusal(); } else { page->reportCrash(u"crashed"_s); } } break;
        case 16: if (page) { page->reportCommit(QUrl(u"https://mail.example.com/%1"_s.arg(random.bounded(100)))); } break;
        case 17: if (page) { page->reportAudible(random.bounded(3) == 0); } break;
        case 18: h.factoryFailures = random.bounded(3); break;
        case 19:
            if (!h.views.unanswered.isEmpty())
            {
                h.views.unanswered.takeAt(random.bounded(h.views.unanswered.size()))(GuestState { true, false, 0, false });
            }
            break;
        }
        --depth;
    };
    const auto interfere = [&] { if (depth < 4 && random.bounded(4) == 0) { operate(); } };
    ServiceManager* const manager = h.manager.get();
    QObject::connect(manager, &ServiceManager::viewCreated, manager, [&](const QString&, WebView* view)
    {
        script(*static_cast<FakeWebView*>(view));
        interfere();
    });
    QObject::connect(manager, &ServiceManager::viewClosing, manager, interfere);
    QObject::connect(manager, &ServiceManager::activeViewChanged, manager, interfere);
    QObject::connect(manager, &ServiceManager::profileIdle, manager, interfere);
    QObject::connect(manager, &ServiceManager::lookBroke, manager, interfere);
    QObject::connect(manager, &ServiceManager::stateChanged, manager, [&](const QString& id)
    {
        announced[id] = manager->state(id);
        interfere();
    });

    for (int operation = 0; operation < 1'000; ++operation)
    {
        operate();
        Harness::pump();
        QCOMPARE(depth, 0);
        const auto checks = std::ranges::count_if(h.config.services, [&](const Service& service) { return h.manager->isLooking(service.id); });
        QCOMPARE(h.views.live, h.manager->loadedIds().size() + checks);
        QCOMPARE(h.created.size() - h.closing.size(), h.views.live);
        QCOMPARE(h.views.destroyedWhileBusy, 0);
        QCOMPARE(h.shown.isEmpty() ? nullptr : h.shown.last().data(), h.manager->activeView());
        for (const Service& service : h.config.services)
        {
            const ServiceState state = h.manager->state(service.id);
            QCOMPARE(state, announced[service.id]);
            QVERIFY(service.enabled || !h.manager->view(service.id));
        }
    }

    // However badly the pages behaved, without anything to protect them every idle app is gone in the end.
    disconnect(manager, nullptr, manager, nullptr);
    h.config.settings.activeServiceId.clear();
    for (Service& service : h.config.services) { service.keepAlive = service.shortChecks = false; } // And no check is left.
    h.config.settings.memorySaver = true;
    h.sync();
    for (const QString& id : RandomIds)
    {
        for (int i = 0; i < 500; ++i) { h.manager->popupClosed(id); }
    }
    for (const auto& page : h.views.all)
    {
        if (!page) { continue; }
        page->reportAudible(false);
        page->guest = GuestState {};
        page->reply = FakeWebView::Reply::Later;
        page->reportCommit(Home);                           // Nothing it said before counts any more.
    }
    for (int minute = 0; minute < 40; ++minute) { h.advance(1 * Minute); }
    QCOMPARE(h.views.live, 0);

    h.manager.reset();
    QCOMPARE(h.views.live, 0);
    QVERIFY(h.views.created > 20);
    for (const FakeWebViews::Callback& late : h.views.unanswered) { late(GuestState { true, true, 1, true }); }
}

QTEST_GUILESS_MAIN(LifecycleTest)

#include "tst_core_lifecycle.moc"
