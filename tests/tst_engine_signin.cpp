/**
 * @file tst_engine_signin.cpp
 * @brief Whether sign-ins survive the closing and opening of pages, with an Edge that behaves as the real one was measured to.
 */
#include "engine/common/BrowserLife.h"
#include "engine/common/LastOpened.h"
#include "engine/common/ProfileKeeper.h"
#include "engine/common/ProfilesToDelete.h"
#include "engine/common/SessionCookies.h"
#include "engine/common/SignInWatch.h"

#include "RandomSignIns.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <vector>

using namespace Qt::StringLiterals;
using namespace hub;

namespace
{

using Text = std::u16string_view;
using Purpose = ProfileKeeper::Purpose;
using End = ProfileKeeper::End;

QString toQt(Text text) { return QString::fromUtf16(text.data(), static_cast<qsizetype>(text.size())); }
SecretText toSecret(const QString& text) { return SecretText(reinterpret_cast<const char16_t*>(text.utf16()), static_cast<std::size_t>(text.size())); }

/** A cookie as Edge writes one, with what differs from an ordinary one instead. Undefined leaves a part out. */
QJsonObject cookie(const QString& name, const QJsonObject& other = {})
{
    QJsonObject made { { u"name"_s, name }, { u"value"_s, u"v-"_s + name }, { u"domain"_s, u"mail.example.com"_s }, { u"path"_s, u"/"_s },
                       { u"expires"_s, -1 }, { u"size"_s, 12 }, { u"httpOnly"_s, true }, { u"secure"_s, true }, { u"session"_s, true },
                       { u"priority"_s, u"Medium"_s }, { u"sourceScheme"_s, u"Secure"_s }, { u"sourcePort"_s, 443 } };
    for (auto part = other.begin(); part != other.end(); ++part) { made.insert(part.key(), part.value()); }
    return made;
}

/** The session cookie of ProfileKeeper. */
const QString OurAddress = u"https://here.comms-hub.invalid/"_s;
const QJsonObject Ours = cookie(u"here"_s, { { u"domain"_s, u"here.comms-hub.invalid"_s } });

QString answerWith(const QJsonArray& cookies)
{
    return QString::fromUtf8(QJsonDocument(QJsonObject { { u"cookies"_s, cookies } }).toJson(QJsonDocument::Compact));
}

bool isSame(const QJsonObject& one, const QJsonObject& other, const QStringList& keys)
{
    return std::ranges::all_of(keys, [&](const QString& key) { return one.value(key) == other.value(key); });
}

struct Edge;

struct FakePage final : KeptPage, std::enable_shared_from_this<FakePage>
{
    FakePage(Edge& world, QString name, int serial) : edge(world), profile(std::move(name)), number(serial) {}

    void findMark(std::function<void(std::optional<bool>)> answer) override;
    void setMark() override;
    void devTools(const char16_t* method, const SecretText& parameters, Answer answer) override;
    void refuseAll() override { refuses = true; }
    void close() override;

    Edge& edge;
    const QString profile;
    const int number;
    bool refuses = false;
    bool isClosed = false;
};

/** Edge, the disk and the clock. */
struct Edge
{
    struct Store
    {
        bool hasFile = false;
        qint64 heldUntil = 0;                               ///< By the page that was closed last, or by a virus scanner.
        QJsonArray lasting;                                 ///< On disk.
        bool isMarked = false;                              ///< So is our cookie.
        bool isOpen = false;                                ///< Whether the living pages have the file.
        QJsonArray session;                                 ///< In the memory of the living pages.
        bool hasOurs = false;                               ///< The session cookie of ProfileKeeper.
        std::set<FakePage*> pages;
        int onTheirWay = 0;
    };

    qint64 now = 0;
    qint64 slept = 0;                                       ///< How much of it in standby.
    std::multimap<qint64, std::function<void()>> later;
    std::map<QString, Store> stores;
    QStringList log;                                        ///< What happened, without the looks.
    int looks = 0;
    int badLooks = 0;                                       ///< At a file that Edge was about to open.
    QList<qint64> lookedAt;
    int made = 0;
    int closeMs = 1900;                                     ///< How long Edge keeps the file after its last page.
    int createMs = 120;
    int answerMs = 5;
    bool isMute = false;                                    ///< Answers nothing any more.
    bool neverCreates = false;
    long createResult = 0;
    bool forgetsMarks = false;                              ///< Takes the cookie and does not keep it.
    bool isAlwaysShut = false;                              ///< Never gets at the file.
    std::optional<CookieFile> sees;                         ///< Instead of what is.
    int writes = 0;
    int dropsAfterMs = -1;                                  ///< The session, after a page has closed beside others. -1: as it should be.
    QString refused;                                        ///< The name of a cookie that it won't set.
    QString bent;                                           ///< And of one that it sets differently.
    int reads = 0;
    int looksAtOurs = 0;
    QJsonArray elsewhere;                                   ///< In the default profile, which is nobody's here.
    int marksSet = 0;
    qint64 lastUntil = 0;                                   ///< The browser of the last start is there,
    qint64 listedUntil = 0;                                 ///< and then somebody has the file with its list.
    int looksAtLast = 0;
    QList<qint64> askedAt;                                  ///< For a page.

    ProfileKeeper::World world(const QString& marks)
    {
        return { .now = [this] { return now - slept; },
                 .after = [this](int ms, std::function<void()> then) { later.emplace(now + ms, std::move(then)); },
                 .look = [this](const QString& profile) { return look(profile); },
                 .cipher = { scramble, scramble },
                 .marksFile = marks,
                 .last = [this]
                 {
                     ++looksAtLast;
                     return now < lastUntil ? LastBrowser::There : now < listedUntil ? LastBrowser::Listed : LastBrowser::Gone;
                 } };
    }

    static bool scramble(void* memory, std::size_t bytes)
    {
        if (bytes % SessionVault::BlockBytes != 0) { return false; }
        auto* at = static_cast<unsigned char*>(memory);
        for (std::size_t i = 0; i < bytes; ++i) { at[i] = static_cast<unsigned char>(at[i] ^ 0x5a); }
        return true;
    }

    CookieFile look(const QString& profile)
    {
        const Store& store = stores[profile];
        ++looks;
        lookedAt.append(now);
        if (!store.pages.empty() || store.onTheirWay > 0) { ++badLooks; }
        if (sees) { return *sees; }
        return !store.hasFile ? CookieFile::Missing : now < store.heldUntil ? CookieFile::Held : CookieFile::Free;
    }

    void answer(std::function<void()> then, int ms = -1)
    {
        if (!isMute) { later.emplace(now + (ms < 0 ? answerMs : ms), std::move(then)); }
    }

    void create(const QString& profile, const ProfileKeeper::Created& created)
    {
        Store& store = stores[profile];
        const int number = ++made;
        log.append(u"create %1"_s.arg(number));
        askedAt.append(now);
        if (neverCreates) { return; }
        ++store.onTheirWay;
        later.emplace(now + createMs, [this, profile, created, number]
        {
            Store& known = stores[profile];
            --known.onTheirWay;
            if (createResult < 0) { created(createResult, nullptr); return; }
            const auto page = std::make_shared<FakePage>(*this, profile, number);
            if (known.pages.empty())
            {
                known.isOpen = !isAlwaysShut && now >= known.heldUntil;
                known.hasFile = true;
            }
            known.pages.insert(page.get());
            created(0, page);
        });
    }

    /** The computer sleeps, and Edge with it. The clock goes on. */
    void standby(qint64 ms)
    {
        for (auto& [name, store] : stores) { if (store.heldUntil > now) { store.heldUntil += ms; } }
        now += ms;
        slept += ms;
    }

    /** Lets time pass, one event after the other. */
    void run(qint64 ms)
    {
        const qint64 end = now + ms;
        while (!later.empty() && later.begin()->first <= end)
        {
            const auto next = later.extract(later.begin());
            now = std::max(now, next.key());
            next.mapped()();
        }
        now = end;
    }
};

void FakePage::findMark(std::function<void(std::optional<bool>)> then)
{
    edge.answer([this, self = weak_from_this(), then]
    {
        const auto held = self.lock();
        if (!held || isClosed) { return; }
        const Edge::Store& store = edge.stores[profile];
        then(store.isOpen && store.isMarked);
    });
}

void FakePage::setMark()
{
    ++edge.marksSet;
    Edge::Store& store = edge.stores[profile];
    if (store.isOpen && !edge.forgetsMarks) { store.isMarked = true; }
}

void FakePage::devTools(const char16_t* method, const SecretText& parameters, Answer then)
{
    const QString what = toQt(method);
    const QJsonObject asked = QJsonDocument::fromJson(toQt(parameters).toUtf8()).object();
    edge.answer([this, self = weak_from_this(), what, asked, then]
    {
        const auto held = self.lock();
        if (!held || isClosed) { return; }
        Edge::Store& store = edge.stores[profile];
        // A page's Storage.getCookies and Storage.setCookies mean the default profile, whichever its own is.
        if (what == u"Storage.getCookies"_s)
        {
            const QString answer = answerWith(edge.elsewhere);
            then(true, toSecret(answer));
            return;
        }
        if (what == u"Network.getAllCookies"_s)
        {
            ++edge.reads;
            // Seen on Windows: with the file not opened, every sign-in is gone, and still some cookie is there that lasts.
            QJsonArray all = store.isOpen ? store.lasting : QJsonArray { cookie(u"stray"_s, { { u"session"_s, false }, { u"expires"_s, 1.9e9 } }) };
            for (const QJsonValue& one : std::as_const(store.session)) { all.append(one); }
            if (store.hasOurs) { all.append(Ours); }
            const QString answer = answerWith(all);
            then(true, toSecret(answer));
            return;
        }
        if (what == u"Network.getCookies"_s)
        {
            ++edge.looksAtOurs;
            if (asked.value(u"urls"_s).toArray() != QJsonArray { OurAddress }) { QFAIL("no other cookie is anybody's business here"); }
            const QString answer = answerWith(store.hasOurs ? QJsonArray { Ours } : QJsonArray());
            then(true, toSecret(answer));
            return;
        }
        if (what == u"Storage.clearDataForOrigin"_s)
        {
            ++edge.writes;
            then(true, u"{}");
            return;
        }
        const auto remove = [&store](const QJsonObject& gone)
        {
            for (qsizetype i = store.session.size() - 1; i >= 0; --i)
            {
                if (isSame(store.session.at(i).toObject(), gone, { u"name"_s, u"domain"_s, u"path"_s, u"partitionKey"_s })) { store.session.removeAt(i); }
            }
        };
        if (what == u"Network.deleteCookies"_s)
        {
            remove(asked);
            then(true, u"{}");
            return;
        }
        const QJsonArray cookies = asked.value(u"cookies"_s).toArray();
        if (what == u"Storage.setCookies"_s)
        {
            for (const QJsonValue& one : cookies) { edge.elsewhere.append(one); }
            then(true, u"{}");
            return;
        }
        if (what != u"Network.setCookies"_s) { QFAIL(qPrintable(u"Edge knows no "_s + what)); }
        const bool isFine = std::ranges::none_of(cookies, [this](const QJsonValue& one) { return one.toObject().value(u"name"_s) == edge.refused; });
        for (const QJsonValue& one : cookies)
        {
            if (!isFine) { break; }
            QJsonObject set = one.toObject();
            if (set.value(u"url"_s) == OurAddress)
            {
                store.hasOurs = true;
                continue;
            }
            if (set.contains(u"url"_s))
            {
                if (set.contains(u"domain"_s)) { QFAIL("either an address or a domain"); }
                set.insert(u"domain"_s, QUrl(set.take(u"url"_s).toString()).host());
            }
            set.insert(u"expires"_s, -1);
            set.insert(u"size"_s, 12);
            set.insert(u"session"_s, true);
            if (set.value(u"name"_s) == edge.bent) { set.insert(u"sameSite"_s, u"Lax"_s); }
            remove(set);
            store.session.append(set);
        }
        then(isFine, isFine ? u"{}" : u"");
    });
}

void FakePage::close()
{
    if (std::exchange(isClosed, true)) { return; }
    Edge::Store& store = edge.stores[profile];
    store.pages.erase(this);
    edge.log.append(u"close %1"_s.arg(number));
    if (!store.pages.empty())
    {
        if (edge.dropsAfterMs < 0) { return; }
        const auto drop = [&store] { store.session = {}; store.hasOurs = false; };
        if (edge.dropsAfterMs == 0) { drop(); }
        else { edge.later.emplace(edge.now + edge.dropsAfterMs, drop); }
        return;
    }
    store.session = {};
    store.hasOurs = false;
    store.isOpen = false;
    store.heldUntil = std::max(store.heldUntil, edge.now + edge.closeMs);
}

/** The keeper on such an Edge, with one profile that was signed in before. */
struct Fixture
{
    Fixture()
    {
        Edge::Store& store = edge.stores[Name];
        store.hasFile = true;
        store.lasting = { cookie(u"sid"_s, { { u"session"_s, false }, { u"expires"_s, 1.9e9 } }) };
        restart();
    }

    /** A new start of Comms Hub, on the same files. */
    void restart()
    {
        keeper.reset();
        keeper = std::make_unique<ProfileKeeper>(edge.world(folder.filePath(u"marks.txt"_s)));
    }

    quint64 open(const QString& name = Name, const void* browser = &First, Purpose purpose = Purpose::Page)
    {
        const auto number = std::make_shared<quint64>(0);
        *number = keeper->open({ .profile = name, .browser = browser, .purpose = purpose,
                                 .create = [this, name](const ProfileKeeper::Created& created) { edge.create(name, created); },
                                 .opened = [this, number](long result, KeptPage* page)
                                 {
                                     edge.log.append(result == ProfileKeeper::InUse ? u"in use"_s
                                                     : result == ProfileKeeper::LastThere ? u"last there"_s
                                                     : result < 0 ? u"failed"_s : u"opened %1"_s.arg(static_cast<FakePage*>(page)->number));
                                     if (page) { pages[*number] = static_cast<FakePage*>(page); }
                                 } });
        return *number;
    }

    /** One that is open and signed in, as after a normal start. */
    quint64 awake(const QString& name = Name)
    {
        const quint64 id = open(name);
        edge.run(15'000);
        edge.log.clear();
        edge.looks = 0;
        edge.lookedAt.clear();
        return id;
    }

    bool isSignedIn(const QString& name = Name) { return edge.stores[name].isOpen; }
    QStringList session(const QString& name = Name)
    {
        QStringList names;
        for (const QJsonValue& one : std::as_const(edge.stores[name].session)) { names.append(one.toObject().value(u"name"_s).toString()); }
        return names;
    }

    static inline const QString Name = u"mail"_s;
    static inline int First = 0;
    static inline int Second = 0;

    QTemporaryDir folder;
    Edge edge;
    std::map<quint64, FakePage*> pages;
    std::unique_ptr<ProfileKeeper> keeper;
};

/** Puts a profile away unless somebody else has it. */
struct SimpleStore final : ProfileStore
{
    explicit SimpleStore(Edge& world) : edge(world) {}
    void run(Task task, const QString&, Answer answer) override
    {
        StoreResult result { task == Task::PutAway ? (isHeld ? StoreResult::Outcome::NotNow : putAwayIs)
                             : task == Task::GetBack ? getBackIs : StoreResult::Outcome::Done };
        result.isRestLeft = task == Task::PutAway && isRestHeld;
        result.hasWritten = task == Task::PutAway && hasWritten;
        result.hasOurs = task == Task::GetBack && hasOurs;
        wentBack += task == Task::GoBack ? 1 : 0;
        if (task == Task::PutAway) { triedAt.append(edge.now); isAway = result.outcome == StoreResult::Outcome::Done && !isRestHeld; }
        settled += task == Task::Settle ? 1 : 0;
        edge.later.emplace(edge.now + 5, [answer = std::move(answer), result] { answer(result); });
    }
    void stop(const QString&) override {}
    bool canGoBack(const QString&) const override { return hasOurs; }
    void proved(const QString&) override { ++foundAgain; }
    QStringList inTheClear() const override { return {}; }
    void found(const QString&, const QString&) override {}
    int putAwayAfterMs() const override { return 600'000; }
    int settleAfterMs() const override { return 300'000; }

    Edge& edge;
    bool isHeld = false;
    bool isRestHeld = false;                                ///< What it was made of, once it is encrypted.
    bool isAway = false;
    bool hasWritten = false;
    bool hasOurs = false;                                   ///< Our cookie was in the file when that came back, and there is one before it.
    int wentBack = 0;
    StoreResult::Outcome putAwayIs = StoreResult::Outcome::Done;
    StoreResult::Outcome getBackIs = StoreResult::Outcome::Done;
    int settled = 0;
    int foundAgain = 0;                                     ///< Our cookie.
    QList<qint64> triedAt;
};

} // namespace

class TestSignIn : public QObject
{
    Q_OBJECT

private slots:
    void waitsUntilNobodyHasTheFile();
    void doesNotWaitWithoutReason_data();
    void doesNotWaitWithoutReason();
    void looksMoreSeldomAndNotForEver();
    void waitsOnWhenTheComputerHasSlept_data();
    void waitsOnWhenTheComputerHasSlept();
    void neverLooksWhileEdgeMayOpenTheFile();
    void twoWishesForOneProfileShareIt();
    void whoeverCancelsGetsNothing();
    void aPageNobodyWantsAnyMoreGoesToTheNext();
    void aPageThatNeverComesHoldsNobodyUp();
    void aPageThatComesLateIsTaken();
    void aFailureIsReported();
    void aFailureIsOnlyForWhoeverAskedForThePage_data();
    void aFailureIsOnlyForWhoeverAskedForThePage();
    void anotherBrowserProcessWaitsForThePagesOfTheOld();
    void knowsWhetherABrowserIsRunning();
    void theFirstPageWaitsForTheLastBrowser_data();
    void theFirstPageWaitsForTheLastBrowser();
    void noPageComesWhileTheLastBrowserStays();

    void aProfileFromBeforeIsMarkedWithoutARetry();
    void aStoreThatWasNotOpenedIsOpenedAgain();
    void givesUpAfterThreeMoreTries();
    void nobodyGetsAProfileThatSomebodyElseHas();
    void aHeldProfileIsNeverOpenedWithoutAWord_data();
    void aHeldProfileIsNeverOpenedWithoutAWord();
    void aLateAnswerStillCounts();
    void aMissingMarkCostsTimeOnlyOnce();
    void anEdgeThatTakesNoMarksCostsTimeOnlyOnce();
    void aMarkThatWasNotKeptIsNotExpected();
    void marksGoWithTheData();
    void anEdgeThatDoesNotAnswerStillOpens();

    void theNewPageComesBeforeTheOldOneGoes();
    void aCrashedPageWaitsForItsSuccessorButNotForEver();
    void aWindowOfAnAppIsReadBeforeItGoes();
    void aLostBrowserLeavesNothingBehind();
    void sessionsOutlastALostBrowser_data();
    void sessionsOutlastALostBrowser();
    void sessionsOutlastABrowserThatIsLostSoonAfterTheSleep();
    void sessionsOutlastABrowserThatIsLostAsAPageCloses();

    void sessionCookiesOutlastTheSleep();
    void sessionCookiesComeBackExactlyOrNotAtAll();
    void oneRefusedCookieCostsNoOtherOne();
    void forgottenSessionsStayForgotten();
    void aPageThatDoesNotAnswerCanSleep();
    void whoComesBackWhileItIsReadLosesNothing();
    void onlyTheLastReadingCounts_data();
    void onlyTheLastReadingCounts();
    void anErasingPageIsAlone();
    void aProfileThatSomebodyHasIsPutAwaySoonAfter_data();
    void aProfileThatSomebodyHasIsPutAwaySoonAfter();
    void whatCannotBePutAwayIsTriedAgainInAWhile_data();
    void whatCannotBePutAwayIsTriedAgainInAWhile();
    void whatDidNotComeBackIsClearedAway();
    void settlesOnlyWhatIsStillGood();
    void asksForOurCookieIfTheStoreHasSeenIt();

    void aDroppedSessionComesBack_data();
    void aDroppedSessionComesBack();
    void whatASiteHasDeletedStaysDeleted();
    void whatWasForgottenIsNotPutBack();
    void knowsWhatIsMissing();

    void writesTakeASecondAtMost();
    void aSignInIsWrittenSoonAndOnce();
    void knowsWhenASignInPageWasLeft();

    void readsOnlyWhatCanComeBack();
    void setsACookieOfOneHostByItsAddress();
    void keepsNoMoreThanItsBounds();
    void readsNonsense_data();
    void readsNonsense();
    void theVaultHoldsNothingReadable();
    void secretsAreOverwritten();

    void theNextEdgeOpensNothingByItself_data();
    void theNextEdgeOpensNothingByItself();
    void theNextEdgeForgetsBoth();
    void whatIsNotUnderstoodStaysAsItIs_data();
    void whatIsNotUnderstoodStaysAsItIs();
    void whatCannotBeReadIsNotForgotten();

    void whoSignsInAnewIsNotDeleted_data();
    void whoSignsInAnewIsNotDeleted();

    void holdsWhateverHappens();
    void holdsInTheseCasesToo_data();
    void holdsInTheseCasesToo();
};

// ------------------------------------------------------------------------------------------------------------------ the gate

void TestSignIn::waitsUntilNobodyHasTheFile()
{
    Fixture test;
    const quint64 first = test.awake();
    test.keeper->close(first, End::Closed);
    test.edge.run(200);
    QCOMPARE(test.edge.log, QStringList { u"close 1"_s });

    test.open();
    test.edge.run(1000);
    QVERIFY2(!test.edge.log.contains(u"create 2"_s), "Edge would get the profile without its cookies");
    test.edge.run(2000);
    QCOMPARE(test.edge.log, (QStringList { u"close 1"_s, u"create 2"_s, u"opened 2"_s }));
    QVERIFY(test.isSignedIn());
    QCOMPARE(test.edge.badLooks, 0);
}

void TestSignIn::doesNotWaitWithoutReason_data()
{
    QTest::addColumn<CookieFile>("sees");
    QTest::newRow("free") << CookieFile::Free;
    QTest::newRow("a new profile") << CookieFile::Missing;
    QTest::newRow("no rights to the file") << CookieFile::Unknown;
}

void TestSignIn::doesNotWaitWithoutReason()
{
    QFETCH(CookieFile, sees);
    Fixture test;
    test.edge.sees = sees;
    test.open();
    QCOMPARE(test.edge.log, QStringList()); // Never from inside the call.
    test.edge.run(0);
    QCOMPARE(test.edge.log, QStringList { u"create 1"_s });
    test.edge.run(150);
    QCOMPARE(test.edge.log, (QStringList { u"create 1"_s, u"opened 1"_s }));
    QCOMPARE(test.edge.looks, 1);
}

void TestSignIn::looksMoreSeldomAndNotForEver()
{
    Fixture test;
    test.keeper->close(test.awake(), End::Closed);
    test.edge.run(5000);
    test.edge.log.clear();
    test.edge.sees = CookieFile::Held; // A backup reads the file, say, and lets Edge read it too.
    test.open();
    test.edge.run(ProfileKeeper::GateMs - 1);
    QCOMPARE(test.edge.log, QStringList());
    QVERIFY(test.edge.looks < 100);
    QCOMPARE(test.edge.lookedAt.at(1) - test.edge.lookedAt.at(0), 30);
    QVERIFY(test.edge.lookedAt.constLast() - test.edge.lookedAt.at(test.edge.lookedAt.size() - 2) >= 200);
    test.edge.run(200);
    QCOMPARE(test.edge.log, (QStringList { u"create 2"_s, u"opened 2"_s }));
}

void TestSignIn::waitsOnWhenTheComputerHasSlept_data()
{
    QTest::addColumn<qint64>("ms");
    QTest::newRow("a moment") << qint64(5'000);
    QTest::newRow("longer than the gate") << qint64(15'000);
    QTest::newRow("longer than all tries") << qint64(25'000);
    QTest::newRow("overnight") << qint64(36'000'000);
}

void TestSignIn::waitsOnWhenTheComputerHasSlept()
{
    QFETCH(qint64, ms);
    Fixture test;
    const quint64 first = test.awake();
    test.keeper->close(first, End::Closed);
    test.edge.run(200);
    test.open();
    test.edge.run(300);
    test.edge.standby(ms);
    test.edge.run(5000);
    QCOMPARE(test.edge.log, (QStringList { u"close 1"_s, u"create 2"_s, u"opened 2"_s }));
    QVERIFY(test.isSignedIn());
}

void TestSignIn::neverLooksWhileEdgeMayOpenTheFile()
{
    Fixture test;
    test.edge.createMs = 3000;
    const quint64 first = test.open();
    test.edge.run(100);
    const int looks = test.edge.looks;
    test.open(); // While the first page is on its way.
    test.edge.run(6000);
    test.open(); // While both live.
    test.edge.run(6000);
    test.keeper->close(first, End::Closed);
    test.open();
    test.edge.run(6000);
    QCOMPARE(test.edge.looks, looks);
    QCOMPARE(test.edge.badLooks, 0);
}

void TestSignIn::twoWishesForOneProfileShareIt()
{
    Fixture test;
    test.edge.stores[Fixture::Name].heldUntil = 500;
    test.open();
    test.open();
    test.open(u"other"_s);
    test.edge.run(300);
    QCOMPARE(test.edge.log, (QStringList { u"create 1"_s, u"opened 1"_s })); // Another profile waits for nobody.
    test.edge.run(2000);
    QCOMPARE(test.edge.log.mid(2), (QStringList { u"create 2"_s, u"opened 2"_s, u"create 3"_s, u"opened 3"_s }));
    QVERIFY(test.isSignedIn());
    QCOMPARE(test.edge.badLooks, 0);
}

void TestSignIn::whoeverCancelsGetsNothing()
{
    Fixture test;
    test.edge.stores[Fixture::Name].heldUntil = 5000;
    const quint64 waiting = test.open();
    test.edge.run(1000);
    QVERIFY(test.keeper->cancel(waiting));
    const int looks = test.edge.looks;
    test.edge.run(20'000);
    QCOMPARE(test.edge.log, QStringList());
    QCOMPARE(test.edge.looks, looks);

    const quint64 created = test.open();
    test.edge.run(50);
    QCOMPARE(test.edge.log, QStringList { u"create 1"_s });
    QVERIFY(test.keeper->cancel(created));
    test.edge.run(20'000);
    QCOMPARE(test.edge.log, (QStringList { u"create 1"_s, u"close 1"_s }));
    QVERIFY(!test.keeper->cancel(created));

    // Edge may not have opened the file yet when such a page is closed, and must not find us at it.
    const quint64 again = test.open();
    test.edge.run(50);
    test.keeper->cancel(again);
    test.edge.run(150);
    QCOMPARE(test.edge.log.constLast(), u"close 2"_s);
    const int before = test.edge.looks;
    test.open();
    test.edge.run(300);
    QCOMPARE(test.edge.looks, before);
}

void TestSignIn::aPageNobodyWantsAnyMoreGoesToTheNext()
{
    Fixture test;
    const quint64 first = test.open();
    test.edge.run(50);
    test.keeper->cancel(first);
    test.open();
    test.edge.run(5000);
    QCOMPARE(test.edge.log, (QStringList { u"create 1"_s, u"opened 1"_s }));
    QVERIFY(test.isSignedIn());
}

void TestSignIn::aPageThatNeverComesHoldsNobodyUp()
{
    Fixture test;
    test.edge.neverCreates = true;
    const quint64 first = test.open();
    test.edge.run(60'000);
    test.keeper->cancel(first);
    test.edge.neverCreates = false;
    test.open();
    test.edge.run(1000);
    QCOMPARE(test.edge.log, (QStringList { u"create 1"_s, u"create 2"_s, u"opened 2"_s }));
}

void TestSignIn::aPageThatComesLateIsTaken()
{
    Fixture test;
    test.edge.createMs = ProfileKeeper::GiveUpMs + 1000;
    const quint64 first = test.open();
    test.edge.run(100);
    test.keeper->cancel(first);
    test.edge.run(ProfileKeeper::GiveUpMs + 400);
    test.open();
    test.edge.run(30'000);
    QCOMPARE(test.edge.log, (QStringList { u"create 1"_s, u"create 2"_s, u"opened 1"_s, u"close 2"_s }));
    QVERIFY2(test.isSignedIn(), "the second page would have got a store that the first one was giving up");
    QCOMPARE(test.edge.badLooks, 0);
}

void TestSignIn::aFailureIsReported()
{
    Fixture test;
    test.edge.createResult = -5;
    test.open();
    test.edge.run(2000);
    QCOMPARE(test.edge.log, (QStringList { u"create 1"_s, u"failed"_s }));
    test.edge.createResult = 0;
    test.open();
    test.edge.run(2000);
    QCOMPARE(test.edge.log.mid(2), (QStringList { u"create 2"_s, u"opened 2"_s }));
}

void TestSignIn::aFailureIsOnlyForWhoeverAskedForThePage_data()
{
    QTest::addColumn<bool>("isErasing");
    QTest::newRow("another app of the profile") << false;
    QTest::newRow("signing out") << true;
}

void TestSignIn::aFailureIsOnlyForWhoeverAskedForThePage()
{
    QFETCH(bool, isErasing);
    Fixture test;
    test.edge.createResult = -5;
    const quint64 first = test.open();
    test.edge.run(50);
    test.keeper->forget(Fixture::Name);
    test.keeper->cancel(first);
    test.open(Fixture::Name, &Fixture::First, isErasing ? Purpose::Erasing : Purpose::Page);
    test.edge.run(100);
    test.edge.createResult = 0;
    test.edge.run(5000);
    QCOMPARE(test.edge.log, (QStringList { u"create 1"_s, u"create 2"_s, u"opened 2"_s }));
    QCOMPARE(test.edge.badLooks, 0);
}

void TestSignIn::knowsWhetherABrowserIsRunning()
{
    BrowserLife life;
    QVERIFY(!life.isRunning());
    life.asked();
    QVERIFY(life.isRunning());
    life.made(100);
    QVERIFY(life.isRunning());

    // All pages have gone and the process is ending. The next page is made in another one before that is reported.
    life.asked();
    QVERIFY(life.ended(100));
    QVERIFY2(life.isRunning(), "another page is being made");
    life.made(101);
    QVERIFY(life.isRunning());
    QVERIFY(life.ended(101));
    QVERIFY(!life.isRunning());

    life.asked();
    life.made(102);
    life.asked();
    life.made(103);
    QVERIFY2(!life.ended(102), "its pages have not gone with it");
    QVERIFY(life.isRunning());
    life.asked();
    life.failed();
    QVERIFY(life.isRunning());
    QVERIFY(life.ended(103));
    QVERIFY(!life.isRunning());

    life.asked();
    life.failed();
    QVERIFY(!life.isRunning());
}

void TestSignIn::theFirstPageWaitsForTheLastBrowser_data()
{
    QTest::addColumn<bool>("isEncrypted");
    QTest::addColumn<int>("fileMs");
    QTest::addColumn<int>("lastMs");
    QTest::addColumn<int>("listMs");
    QTest::addColumn<int>("expected");
    constexpr int Gate = static_cast<int>(ProfileKeeper::GateMs);
    constexpr int List = static_cast<int>(ProfileKeeper::ListMs);
    QTest::newRow("it has gone") << true << 0 << 0 << 0 << 0;
    QTest::newRow("it still has the file") << true << 400 << 700 << 0 << 700;
    QTest::newRow("it has given the file back") << true << 0 << 700 << 0 << 700;
    QTest::newRow("somebody else has the file") << true << 700 << 0 << 0 << 700;
    QTest::newRow("somebody has its list") << true << 0 << 0 << 700 << 700;
    QTest::newRow("it has gone, and then somebody has its list") << true << 0 << 700 << 1'200 << 1'200;
    QTest::newRow("its list stays") << true << 0 << 700 << 600'000 << 700 + List;
    QTest::newRow("its list stays, and somebody else has the file") << true << List + 900 << 0 << 600'000 << List + 900;
    QTest::newRow("it ends at the last moment, and then somebody has its list") << true << 0 << Gate - 50 << Gate + 1'500 << Gate + 1'500;
    QTest::newRow("nothing is encrypted") << false << 0 << 700 << 1'200 << 0;
}

/** A browser that comes while the last one ends makes an encrypted profile anew, if that was used last. */
void TestSignIn::theFirstPageWaitsForTheLastBrowser()
{
    QFETCH(const bool, isEncrypted);
    QFETCH(const int, fileMs);
    QFETCH(const int, lastMs);
    QFETCH(const int, listMs);
    QFETCH(const int, expected);
    Fixture test;
    SimpleStore store(test.edge);
    if (isEncrypted) { test.keeper->keepWith(store); }
    test.edge.stores[Fixture::Name].heldUntil = fileMs;
    test.edge.lastUntil = lastMs;
    test.edge.listedUntil = listMs;
    const quint64 first = test.open();
    test.edge.run(15'000);
    QCOMPARE(test.edge.askedAt.size(), 1);
    QCOMPARE_GE(test.edge.askedAt.constLast(), expected);
    QCOMPARE_LE(test.edge.askedAt.constLast(), expected + (expected < 1'000 ? 100 : 250));
    QVERIFY(test.isSignedIn());
    test.edge.listedUntil = 0;

    // Now it is our own that is there, and nobody looks. Nor for the second of two that are asked for at once.
    test.edge.lastUntil = test.edge.now + 600'000;
    test.edge.looksAtLast = 0;
    const qint64 before = test.edge.now;
    const quint64 second = test.open(u"chat"_s);
    const quint64 third = test.open(u"calendar"_s);
    test.edge.run(1'000);
    QCOMPARE(test.edge.askedAt.size(), 3);
    QCOMPARE_LE(test.edge.askedAt.constLast() - before, 40);
    QCOMPARE(test.edge.looksAtLast, 0);

    // It ends with its last page, and is a last browser like any other.
    for (const quint64 id : { first, second, third }) { test.keeper->close(id, End::Closed); }
    test.edge.run(1'000);
    test.edge.lastUntil = test.edge.now + 3'000;
    test.open(u"chat"_s);
    test.edge.run(5'000);
    QCOMPARE(test.edge.askedAt.size(), 4);
    QCOMPARE(test.edge.askedAt.constLast() >= test.edge.lastUntil, isEncrypted);
    test.keeper.reset();                                    // Before the store.
}

void TestSignIn::noPageComesWhileTheLastBrowserStays()
{
    Fixture test;
    SimpleStore store(test.edge);
    test.keeper->keepWith(store);
    test.edge.lastUntil = 60'000;
    test.open();
    test.open();
    test.edge.run(ProfileKeeper::GateMs + 100);
    QCOMPARE(test.edge.log, (QStringList { u"last there"_s, u"last there"_s }));
    test.edge.run(60'000);
    QCOMPARE(test.edge.made, 0);
    test.open();
    test.edge.run(1'000);
    QCOMPARE(test.edge.log.last(), u"opened 1"_s);
    QVERIFY(test.isSignedIn());
    test.keeper.reset();                                    // Before the store.
}

void TestSignIn::anotherBrowserProcessWaitsForThePagesOfTheOld()
{
    Fixture test;
    const quint64 old = test.awake();
    test.open(Fixture::Name, &Fixture::Second);
    test.edge.run(2000);
    QCOMPARE(test.edge.log, QStringList());
    QCOMPARE(test.edge.looks, 0);
    test.keeper->close(old, End::Closed);
    test.edge.run(5000);
    QCOMPARE(test.edge.log, (QStringList { u"close 1"_s, u"create 2"_s, u"opened 2"_s }));
    QVERIFY(test.isSignedIn());
}

// ----------------------------------------------------------------------------------------------------------------- the knock

void TestSignIn::aProfileFromBeforeIsMarkedWithoutARetry()
{
    Fixture test;
    const quint64 id = test.awake();
    QCOMPARE(test.edge.made, 1);
    QVERIFY(test.edge.stores[Fixture::Name].isMarked);
    QVERIFY2(test.edge.writes > 0, "expected only once it is on disk");
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);

    test.restart(); // Remembered.
    test.edge.isAlwaysShut = true;
    test.open();
    test.edge.run(1000);
    QVERIFY(!test.edge.log.contains(u"opened 2"_s));
}

void TestSignIn::aStoreThatWasNotOpenedIsOpenedAgain()
{
    Fixture test;
    const quint64 id = test.awake();
    test.keeper->close(id, End::Closed);
    test.edge.run(100);
    test.edge.sees = CookieFile::Free; // The gate is wrong.
    test.open();
    test.edge.run(200);
    QCOMPARE(test.edge.log, (QStringList { u"close 1"_s, u"create 2"_s, u"close 2"_s }));
    test.edge.run(20'000);
    QCOMPARE(test.edge.log.constLast(), u"opened %1"_s.arg(test.edge.made));
    QVERIFY(test.edge.made > 2);
    QVERIFY(test.isSignedIn());
}

void TestSignIn::givesUpAfterThreeMoreTries()
{
    Fixture test;
    const quint64 id = test.awake();
    test.keeper->close(id, End::Closed);
    test.edge.isAlwaysShut = true;
    test.edge.run(5000);
    const int marks = test.edge.marksSet;
    test.edge.log.clear();
    test.open();
    test.edge.run(60'000);
    QCOMPARE(test.edge.log, (QStringList { u"create 2"_s, u"close 2"_s, u"create 3"_s, u"close 3"_s, u"create 4"_s, u"close 4"_s, u"create 5"_s,
                                           u"opened 5"_s }));
    QCOMPARE(test.edge.marksSet, marks + 1); // Anew.
    QCOMPARE(test.edge.badLooks, 0);
}

void TestSignIn::nobodyGetsAProfileThatSomebodyElseHas()
{
    Fixture test;
    const quint64 id = test.awake();
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);
    test.edge.log.clear();
    // A backup, say. Whoever got a page now would sign in to it for nothing.
    test.edge.stores[Fixture::Name].heldUntil = test.edge.now + 60'000;
    test.open();
    test.open();
    test.edge.run(ProfileKeeper::RetryUntilMs + 5'000);
    QCOMPARE(test.edge.log.mid(test.edge.log.size() - 3).sliced(1), (QStringList { u"in use"_s, u"in use"_s }));
    QCOMPARE(test.edge.log.count(u"in use"_s), 2);
    QVERIFY(test.edge.stores[Fixture::Name].pages.empty());

    // Nothing is lost, and it still knows how to tell.
    test.edge.run(60'000);
    test.edge.log.clear();
    test.edge.isAlwaysShut = true;
    test.open();
    test.edge.run(300);
    test.edge.isAlwaysShut = false;
    test.edge.run(5000);
    QCOMPARE(test.edge.log.size(), 4);
    QVERIFY(test.edge.log.constLast().startsWith(u"opened"_s));
    QVERIFY(test.isSignedIn());
}

void TestSignIn::aHeldProfileIsNeverOpenedWithoutAWord_data()
{
    QTest::addColumn<bool>("isMarked");
    QTest::addColumn<bool>("isMute");
    QTest::newRow("Edge does not answer") << true << true;
    QTest::newRow("its mark was never noted") << false << false;
    QTest::newRow("neither") << false << true;
}

/** Seen once on a slow computer: the app was open and signed out, and nobody was told that somebody had the file. */
void TestSignIn::aHeldProfileIsNeverOpenedWithoutAWord()
{
    QFETCH(bool, isMarked);
    QFETCH(bool, isMute);
    Fixture test;
    if (isMarked)
    {
        test.keeper->close(test.awake(), End::Closed);
        test.edge.run(5000);
        test.edge.log.clear();
    }
    test.edge.stores[Fixture::Name].heldUntil = test.edge.now + 60'000;
    test.edge.isMute = isMute;
    test.open();
    test.edge.run(ProfileKeeper::RetryUntilMs + ProfileKeeper::KnockMs);
    QCOMPARE(test.edge.log.constLast(), u"in use"_s);
    QVERIFY(test.edge.log.filter(u"opened"_s).isEmpty());
    QVERIFY(test.edge.stores[Fixture::Name].pages.empty());

    test.edge.isMute = false;
    test.edge.run(60'000);
    test.edge.log.clear();
    test.open();
    test.edge.run(5000);
    QCOMPARE(test.edge.log.size(), 2);
    QVERIFY(test.edge.log.constLast().startsWith(u"opened"_s));
    QVERIFY(test.isSignedIn());
}

void TestSignIn::aLateAnswerStillCounts()
{
    Fixture test;
    const quint64 id = test.awake();
    test.edge.stores[Fixture::Name].session = { cookie(u"host"_s) };
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);
    test.edge.log.clear();
    // The question is given up, but nobody has the page yet: it still gets its session cookies back.
    test.edge.answerMs = ProfileKeeper::KnockMs + 500;
    test.edge.isAlwaysShut = true;
    test.open();
    test.edge.run(ProfileKeeper::KnockMs + 400);
    QCOMPARE(test.edge.log, QStringList { u"create 2"_s });
    test.edge.answerMs = 5;
    test.edge.isAlwaysShut = false;
    test.edge.run(10'000);
    QCOMPARE(test.edge.log, (QStringList { u"create 2"_s, u"close 2"_s, u"create 3"_s, u"opened 3"_s }));
    QVERIFY(test.isSignedIn());
    QCOMPARE(test.session(), QStringList { u"host"_s });
}

void TestSignIn::aMissingMarkCostsTimeOnlyOnce()
{
    Fixture test;
    const quint64 id = test.awake();
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);
    test.edge.stores[Fixture::Name].isMarked = false;
    test.edge.log.clear();
    // It could as well be a file that was not opened.
    const quint64 next = test.open();
    test.edge.run(20'000);
    QCOMPARE(test.edge.log.constLast(), u"opened 5"_s);
    QVERIFY(test.isSignedIn());
    QVERIFY(test.edge.stores[Fixture::Name].isMarked);
    test.keeper->close(next, End::Closed);
    test.edge.run(5000);
    test.edge.log.clear();
    test.open();
    test.edge.run(500);
    QCOMPARE(test.edge.log, (QStringList { u"create 6"_s, u"opened 6"_s }));
}

void TestSignIn::anEdgeThatTakesNoMarksCostsTimeOnlyOnce()
{
    Fixture test;
    const quint64 id = test.awake();
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);
    test.edge.forgetsMarks = true; // Such as by a rule of the company from now on.
    test.edge.stores[Fixture::Name].isMarked = false;
    const quint64 next = test.open();
    test.edge.run(20'000);
    QCOMPARE(test.edge.log.constLast(), u"opened 5"_s);
    test.keeper->close(next, End::Closed);
    test.edge.run(5000);
    test.edge.log.clear();
    test.open();
    test.edge.run(500);
    QCOMPARE(test.edge.log, (QStringList { u"create 6"_s, u"opened 6"_s }));
}

void TestSignIn::aMarkThatWasNotKeptIsNotExpected()
{
    Fixture test;
    test.edge.forgetsMarks = true;
    test.edge.stores[Fixture::Name].lasting = {};
    for (int start = 0; start < 3; ++start)
    {
        const quint64 id = test.awake();
        QCOMPARE(test.edge.made, start + 1);
        test.keeper->close(id, End::Closed);
        test.edge.run(5000);
        test.restart();
    }
}

void TestSignIn::marksGoWithTheData()
{
    Fixture test;
    const quint64 id = test.awake();
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);
    Edge::Store& store = test.edge.stores[Fixture::Name];
    store.lasting = {};
    store.isMarked = false;
    test.keeper->emptied(Fixture::Name);
    test.edge.log.clear();
    test.open();
    test.edge.run(500);
    QCOMPARE(test.edge.log, (QStringList { u"create 2"_s, u"opened 2"_s }));
}

void TestSignIn::anEdgeThatDoesNotAnswerStillOpens()
{
    Fixture test;
    test.edge.isMute = true;
    test.open();
    test.edge.run(ProfileKeeper::KnockMs + 200);
    QCOMPARE(test.edge.log, (QStringList { u"create 1"_s, u"opened 1"_s }));
}

// ----------------------------------------------------------------------------------------------------------- new before old

void TestSignIn::theNewPageComesBeforeTheOldOneGoes()
{
    for (const bool oldGoesFirst : { true, false })
    {
        Fixture test;
        const quint64 old = test.awake();
        test.edge.stores[Fixture::Name].session = { cookie(u"key"_s) };
        if (oldGoesFirst) { test.keeper->close(old, End::Closed); }
        test.open();
        test.edge.run(0);
        if (!oldGoesFirst) { test.keeper->close(old, End::Closed); }
        test.edge.run(1000);
        QCOMPARE(test.edge.log, (QStringList { u"create 2"_s, u"close 1"_s, u"opened 2"_s }));
        QVERIFY(test.isSignedIn());
        QCOMPARE(test.session(), QStringList { u"key"_s });
        QCOMPARE(test.edge.looks, 0);
    }
}

void TestSignIn::aCrashedPageWaitsForItsSuccessorButNotForEver()
{
    Fixture test;
    const quint64 old = test.awake();
    test.edge.stores[Fixture::Name].session = { cookie(u"key"_s) };
    test.keeper->close(old, End::Crashed);
    QVERIFY(test.pages.at(old)->refuses);
    test.edge.run(60'000);
    QCOMPARE(test.edge.log, QStringList());
    const quint64 next = test.open();
    test.edge.run(1000);
    QCOMPARE(test.edge.log, (QStringList { u"create 2"_s, u"close 1"_s, u"opened 2"_s }));
    QCOMPARE(test.session(), QStringList { u"key"_s });

    test.keeper->close(next, End::Crashed);
    test.edge.run(ProfileKeeper::CrashedMs + 100);
    QCOMPARE(test.edge.log.constLast(), u"close 2"_s);

    const quint64 last = test.open();
    test.edge.run(5000);
    QCOMPARE(test.session(), QStringList { u"key"_s });
    test.keeper->close(last, End::Crashed);
    test.keeper->letCrashedGo(); // Its browser process has to end.
    test.edge.run(100);
    QCOMPARE(test.edge.log.constLast(), u"close 3"_s);
}

void TestSignIn::aWindowOfAnAppIsReadBeforeItGoes()
{
    Fixture test;
    test.awake();
    const quint64 window = test.open();
    test.edge.run(2 * ProfileKeeper::LookAgainMs);
    const int reads = test.edge.reads;
    const int looks = test.edge.looksAtOurs;
    test.keeper->close(window, End::Closed);
    QVERIFY(test.pages.at(window)->refuses);
    test.edge.run(ProfileKeeper::LookAgainMs + 100);
    QCOMPARE(test.edge.log, (QStringList { u"create 2"_s, u"opened 2"_s, u"close 2"_s }));
    QCOMPARE(test.edge.reads, reads + 1);
    QCOMPARE(test.edge.looksAtOurs, looks + 3);             // At once, soon and later, and without seeing any other.
}

void TestSignIn::aLostBrowserLeavesNothingBehind()
{
    Fixture test;
    const quint64 crashed = test.awake();
    test.keeper->close(crashed, End::Crashed);
    test.keeper->lost(&Fixture::First);
    test.edge.run(10);
    QCOMPARE(test.edge.log, QStringList { u"close 1"_s });

    const quint64 used = test.open(Fixture::Name, &Fixture::Second);
    test.edge.run(5000);
    test.keeper->lost(&Fixture::Second);
    test.keeper->close(used, End::Lost);
    test.edge.run(10);
    QCOMPARE(test.edge.log.constLast(), u"close 2"_s);

    // While a page is asked for the mark.
    test.edge.run(5000);
    test.edge.isMute = true;
    test.open();
    test.edge.run(200);
    test.keeper->lost(&Fixture::First);
    test.edge.run(10);
    QCOMPARE(test.edge.log.mid(test.edge.log.size() - 2), (QStringList { u"close 3"_s, u"failed"_s }));
}

void TestSignIn::sessionsOutlastALostBrowser_data()
{
    QTest::addColumn<std::function<void(ProfileKeeper&)>>("act");
    QTest::addColumn<int>("ms");
    QTest::newRow("a sign-in") << std::function([](ProfileKeeper& keeper) { keeper.signInLeft(Fixture::Name); }) << ProfileKeeper::SignedInMs;
    QTest::newRow("before standby") << std::function([](ProfileKeeper& keeper) { keeper.writeAll([] {}); }) << 0;
    QTest::newRow("in between") << std::function([](ProfileKeeper&) {}) << ProfileKeeper::CopyMs;
}

void TestSignIn::sessionsOutlastALostBrowser()
{
    QFETCH(std::function<void(ProfileKeeper&)>, act);
    QFETCH(int, ms);
    Fixture test;
    const quint64 id = test.awake();
    test.edge.stores[Fixture::Name].session = { cookie(u"host"_s) };
    act(*test.keeper);
    test.edge.run(ms + 100);
    test.keeper->lost(&Fixture::First);
    test.keeper->close(id, End::Lost);
    test.edge.run(5000);
    QCOMPARE(test.session(), QStringList());
    test.open(Fixture::Name, &Fixture::Second);
    test.edge.run(5000);
    QCOMPARE(test.session(), QStringList { u"host"_s });
}

void TestSignIn::sessionsOutlastABrowserThatIsLostSoonAfterTheSleep()
{
    Fixture test;
    const quint64 id = test.awake();
    test.edge.stores[Fixture::Name].session = { cookie(u"host"_s) };
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);
    const quint64 next = test.open();
    test.edge.run(ProfileKeeper::FreshMs + 1000);
    QCOMPARE(test.session(), QStringList { u"host"_s });
    test.keeper->lost(&Fixture::First);
    test.keeper->close(next, End::Lost);
    test.edge.run(5000);
    QCOMPARE(test.session(), QStringList());
    test.open(Fixture::Name, &Fixture::Second);
    test.edge.run(5000);
    QCOMPARE(test.session(), QStringList { u"host"_s });
}

/** It can't say any more what it has, but the copy is there. */
void TestSignIn::sessionsOutlastABrowserThatIsLostAsAPageCloses()
{
    Fixture test;
    const quint64 id = test.awake();
    test.edge.stores[Fixture::Name].session = { cookie(u"host"_s) };
    test.edge.run(ProfileKeeper::CopyMs + 60'000);
    test.edge.isMute = true;
    test.keeper->close(id, End::Closed);
    test.edge.run(100);
    test.keeper->lost(&Fixture::First);
    test.edge.run(5000);
    test.edge.isMute = false;
    QCOMPARE(test.session(), QStringList());
    test.open(Fixture::Name, &Fixture::Second);
    test.edge.run(5000);
    QCOMPARE(test.session(), QStringList { u"host"_s });
}

// --------------------------------------------------------------------------------------------------------- session cookies

void TestSignIn::sessionCookiesOutlastTheSleep()
{
    Fixture test;
    const quint64 id = test.awake();
    const QJsonArray before {
        cookie(u"host"_s), cookie(u"domain"_s, { { u"domain"_s, u".example.com"_s }, { u"sameSite"_s, u"None"_s } }),
        cookie(u"__Host-key"_s, { { u"sameSite"_s, u"Strict"_s } }),
        cookie(u"chips"_s, { { u"partitionKey"_s, QJsonObject { { u"topLevelSite"_s, u"https://example.com"_s }, { u"hasCrossSiteAncestor"_s, true } } } }),
        cookie(u"plain"_s, { { u"secure"_s, false }, { u"httpOnly"_s, false }, { u"value"_s, u"a\"b\\c ü"_s } }) };
    test.edge.stores[Fixture::Name].session = before;
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);
    QCOMPARE(test.edge.log, QStringList { u"close 1"_s });
    QCOMPARE(test.session(), QStringList());

    const quint64 next = test.open();
    test.edge.run(2000);
    QCOMPARE(test.edge.stores[Fixture::Name].session, before); // In the same order, too.
    QCOMPARE(test.edge.log.mid(1), (QStringList { u"create 2"_s, u"opened 2"_s }));

    // Kept once: what the page then does with them counts.
    test.edge.stores[Fixture::Name].session = {};
    test.keeper->close(next, End::Closed);
    test.edge.run(5000);
    const quint64 third = test.open();
    test.edge.run(2000);
    QCOMPARE(test.session(), QStringList());

    // Also when nobody can say what the page did with them.
    test.edge.stores[Fixture::Name].session = { cookie(u"key"_s) };
    test.keeper->close(third, End::Closed);
    test.edge.run(5000);
    const quint64 fourth = test.open();
    test.edge.run(2000);
    QCOMPARE(test.session(), QStringList { u"key"_s });
    test.edge.isMute = true;
    test.keeper->close(fourth, End::Closed);
    test.edge.run(20'000);
    test.edge.isMute = false;
    test.open();
    test.edge.run(2000);
    QCOMPARE(test.session(), QStringList());
}

void TestSignIn::sessionCookiesComeBackExactlyOrNotAtAll()
{
    Fixture test;
    const quint64 id = test.awake();
    test.edge.stores[Fixture::Name].session = { cookie(u"one"_s), cookie(u"two"_s), cookie(u"three"_s), cookie(u"four"_s) };
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);
    test.edge.refused = u"two"_s;
    test.edge.bent = u"three"_s;
    test.open();
    test.edge.run(2000);
    QCOMPARE(test.session(), (QStringList { u"one"_s, u"four"_s }));
    QCOMPARE(test.edge.log.constLast(), u"opened 2"_s);
}

void TestSignIn::oneRefusedCookieCostsNoOtherOne()
{
    Fixture test;
    const quint64 id = test.awake();
    QStringList names;
    for (int i = 0; i < 150; ++i) { names.append(QString::number(i)); }
    for (const QString& name : std::as_const(names)) { test.edge.stores[Fixture::Name].session.append(cookie(name)); }
    test.keeper->close(id, End::Closed);
    test.edge.run(5000);
    test.edge.refused = names.takeAt(20);
    test.edge.answerMs = 200; // A slow computer. Each in turn would take half a minute.
    test.open();
    test.edge.run(ProfileKeeper::RestoreMs);
    QCOMPARE(test.edge.log.constLast(), u"opened 2"_s);
    QCOMPARE(test.session(), names); // In the same order.
}

void TestSignIn::forgottenSessionsStayForgotten()
{
    const auto sessionAfter = [](const std::function<void(Fixture&, quint64)>& closeAndForget)
    {
        Fixture test;
        const quint64 id = test.awake();
        test.edge.stores[Fixture::Name].session = { cookie(u"key"_s) };
        closeAndForget(test, id);
        test.edge.run(5000);
        test.open();
        test.edge.run(5000);
        return test.session();
    };
    QCOMPARE(sessionAfter([](Fixture& test, quint64 id) { test.keeper->close(id, End::Closed); }), QStringList { u"key"_s });
    QCOMPARE(sessionAfter([](Fixture& test, quint64 id) { test.keeper->forget(Fixture::Name); test.keeper->close(id, End::Closed); }), QStringList());
    QCOMPARE(sessionAfter([](Fixture& test, quint64 id) { test.keeper->close(id, End::Closed); test.keeper->forget(Fixture::Name); }), QStringList());
    QCOMPARE(sessionAfter([](Fixture& test, quint64 id)
                          { test.keeper->close(id, End::Closed); test.edge.run(1000); test.keeper->forget(Fixture::Name); }), QStringList());
    QCOMPARE(sessionAfter([](Fixture& test, quint64 id) { test.keeper->close(id, End::Crashed); test.keeper->forget(Fixture::Name); }), QStringList());
    QCOMPARE(sessionAfter([](Fixture& test, quint64 id) { test.keeper->close(id, End::Closed); test.edge.run(1000); test.restart(); }), QStringList());
}

void TestSignIn::aPageThatDoesNotAnswerCanSleep()
{
    Fixture test;
    const quint64 id = test.awake();
    test.edge.isMute = true;
    test.keeper->close(id, End::Closed);
    test.edge.run(ProfileKeeper::ReadMs - 100);
    QCOMPARE(test.edge.log, QStringList());
    QVERIFY(test.pages.at(id)->refuses);
    test.edge.run(200);
    QCOMPARE(test.edge.log, QStringList { u"close 1"_s });
}

void TestSignIn::whoComesBackWhileItIsReadLosesNothing()
{
    Fixture test;
    const quint64 id = test.awake();
    test.edge.stores[Fixture::Name].session = { cookie(u"key"_s) };
    test.edge.answerMs = 400;
    test.keeper->close(id, End::Closed);
    test.edge.run(350);
    test.open();
    test.edge.run(5000);
    QCOMPARE(test.edge.log, (QStringList { u"create 2"_s, u"close 1"_s, u"opened 2"_s }));
    QCOMPARE(test.session(), QStringList { u"key"_s });
}

void TestSignIn::onlyTheLastReadingCounts_data()
{
    QTest::addColumn<bool>("isMute");
    QTest::newRow("the first one's time runs out") << false;
    QTest::newRow("no answer to the last one") << true;
}

/** The page signs out between the two. What it had before must not come back. */
void TestSignIn::onlyTheLastReadingCounts()
{
    QFETCH(bool, isMute);
    Fixture test;
    const quint64 id = test.awake();
    test.edge.stores[Fixture::Name].session = { cookie(u"key"_s) };
    test.edge.answerMs = 300;
    test.edge.createMs = 60'000;
    test.keeper->close(id, End::Closed);
    test.edge.run(100);
    const quint64 next = test.open();
    test.edge.run(ProfileKeeper::ReadMs - 200);
    test.edge.stores[Fixture::Name].session = {};
    test.edge.isMute = isMute;
    test.keeper->cancel(next);
    test.edge.run(100'000);
    QVERIFY(test.edge.log.contains(u"close 1"_s));

    test.edge.isMute = false;
    test.edge.answerMs = 5;
    test.edge.createMs = 120;
    test.open();
    test.edge.run(5000);
    QVERIFY(test.edge.log.constLast().startsWith(u"opened"_s));
    QCOMPARE(test.session(), QStringList());
}

void TestSignIn::anErasingPageIsAlone()
{
    Fixture test;
    const quint64 app = test.awake();
    test.edge.stores[Fixture::Name].session = { cookie(u"key"_s) };
    const int marks = test.edge.marksSet;
    test.keeper->forget(Fixture::Name);
    test.keeper->close(app, End::Closed);
    const quint64 eraser = test.open(Fixture::Name, &Fixture::First, Purpose::Erasing);
    test.edge.run(5000);
    QCOMPARE(test.edge.log.constLast(), u"opened 2"_s);
    QCOMPARE(test.edge.marksSet, marks);
    test.open();
    test.edge.run(5000);
    QCOMPARE(test.edge.log.constLast(), u"opened 2"_s);
    test.keeper->emptied(Fixture::Name);
    const int reads = test.edge.reads;
    test.keeper->close(eraser, End::Closed);
    QCOMPARE(test.edge.log.constLast(), u"close 2"_s);
    QCOMPARE(test.edge.reads, reads);
    test.edge.run(5000);
    QCOMPARE(test.edge.log.constLast(), u"opened 3"_s);
    QCOMPARE(test.session(), QStringList());
    QCOMPARE(test.edge.badLooks, 0);
}

// ---------------------------------------------------------------------------------------------------------- the second look

/** Seen on Windows once: an app that hung, and had a window open, was given a new page. That one had lasting cookies only. */
void TestSignIn::aDroppedSessionComesBack_data()
{
    QTest::addColumn<QString>("what");
    QTest::addColumn<int>("dropsAfterMs");
    for (const QString& what : { u"a new page for an app with a window"_s, u"its window closes"_s, u"it closes before its window"_s, u"it sleeps"_s })
    {
        for (const int ms : { 0, 30, 500 }) { QTest::addRow("%s, %d ms", qPrintable(what), ms) << what << ms; }
    }
}

void TestSignIn::aDroppedSessionComesBack()
{
    QFETCH(QString, what);
    QFETCH(int, dropsAfterMs);
    Fixture test;
    const quint64 app = test.awake();
    const quint64 window = test.open();
    test.edge.run(1000);
    Edge::Store& store = test.edge.stores[Fixture::Name];
    store.session = { cookie(u"key"_s), cookie(u"key"_s, { { u"partitionKey"_s, QJsonObject { { u"topLevelSite"_s, u"https://example.com"_s } } } }) };
    test.edge.dropsAfterMs = dropsAfterMs;
    test.edge.log.clear();
    const QStringList all { u"key"_s, u"key"_s };

    if (what == u"a new page for an app with a window"_s)
    {
        test.open();
        test.keeper->close(app, End::Closed);
        test.edge.run(10);
        test.keeper->close(window, End::Closed);
        test.edge.run(200);
        QCOMPARE(test.edge.log, (QStringList { u"create 3"_s, u"close 1"_s, u"close 2"_s, u"opened 3"_s }));
        if (dropsAfterMs == 0) { QCOMPARE(test.session(), all); }
    }
    else if (what == u"its window closes"_s) { test.keeper->close(window, End::Closed); }
    else if (what == u"it closes before its window"_s) { test.keeper->close(app, End::Closed); }
    else
    {
        test.keeper->close(app, End::Closed);
        test.edge.run(10);
        test.keeper->close(window, End::Closed);
        test.edge.run(10'000);
        QCOMPARE(test.edge.log, (QStringList { u"close 1"_s, u"close 2"_s }));
        test.open();
    }
    test.edge.run(dropsAfterMs < ProfileKeeper::LookSoonMs ? 150 : 1500);
    QCOMPARE(test.session(), all);
    QCOMPARE(store.session.at(1).toObject().value(u"partitionKey"_s).toObject().value(u"topLevelSite"_s), u"https://example.com"_s);
    QVERIFY(store.hasOurs);
}

void TestSignIn::whatASiteHasDeletedStaysDeleted()
{
    for (const int dropsAfterMs : { -1, 100 })
    {
        Fixture test;
        test.awake();
        const quint64 window = test.open();
        test.edge.run(1000);
        QJsonArray& session = test.edge.stores[Fixture::Name].session;
        session = { cookie(u"key"_s), cookie(u"other"_s) };
        test.edge.dropsAfterMs = dropsAfterMs;
        session.removeFirst();                              // It signs out, and its window closes.
        test.keeper->close(window, End::Closed);
        test.edge.run(50);
        if (dropsAfterMs < 0) { session.removeFirst(); }    // Everything has gone right after it was read, but not by Edge.
        test.edge.run(2000);
        QCOMPARE(test.session(), dropsAfterMs < 0 ? QStringList() : QStringList { u"other"_s });
    }
}

void TestSignIn::whatWasForgottenIsNotPutBack()
{
    Fixture test;
    test.awake();
    const quint64 window = test.open();
    test.edge.run(1000);
    test.edge.stores[Fixture::Name].session = { cookie(u"key"_s) };
    test.edge.dropsAfterMs = 100;
    test.keeper->close(window, End::Closed);
    test.edge.run(50);
    test.keeper->forget(Fixture::Name);
    test.edge.run(5000);
    QCOMPARE(test.session(), QStringList());
}

void TestSignIn::knowsWhatIsMissing()
{
    const QJsonObject frame { { u"partitionKey"_s, QJsonObject { { u"topLevelSite"_s, u"https://example.com"_s } } } };
    const auto from = [](const QJsonArray& cookies) { return *SessionCookies::from(toSecret(answerWith(cookies))); };
    const SessionCookies before = from({ cookie(u"a"_s), cookie(u"a"_s, frame), cookie(u"b"_s), Ours });
    QCOMPARE(before.count(), std::size_t(3));
    QVERIFY(before.hasOurs());
    QVERIFY2(SessionCookies::from(before.answer())->hasOurs(), "the vault keeps it as such an answer");
    const QJsonArray set = QJsonDocument::fromJson(toQt(before.toSet()).toUtf8()).object().value(u"cookies"_s).toArray();
    QCOMPARE(set.size(), 4);
    QVERIFY2(set.last().toObject().value(u"url"_s) == OurAddress, "when it is there, so are the others");
    // One that has got another value meanwhile is not missing.
    SessionCookies now = from({ cookie(u"a"_s, { { u"value"_s, u"new"_s } }) });
    QVERIFY(!now.hasOurs());
    const SessionCookies missing = before.missingIn(now);
    QCOMPARE(missing.answer(), from({ cookie(u"a"_s, frame), cookie(u"b"_s) }).answer());
    now.add(missing);
    QCOMPARE(now.count(), std::size_t(3));
    QVERIFY(before.missingIn(now).isEmpty());
}

// ------------------------------------------------------------------------------------------------------- written in good time

void TestSignIn::writesTakeASecondAtMost()
{
    Fixture test;
    qint64 doneAt = -1;
    int runs = 0;
    const auto done = [&] { ++runs; doneAt = test.edge.now; };
    test.keeper->writeAll(done);
    QCOMPARE(runs, 1); // Nothing is open.

    test.awake();
    test.open(); // A window of the same app shares its cookies.
    test.awake(u"other"_s);
    test.edge.writes = 0;
    qint64 start = test.edge.now;
    test.keeper->writeAll(done);
    QCOMPARE(runs, 1);
    test.edge.run(100);
    QCOMPARE(runs, 2);
    QCOMPARE(doneAt - start, test.edge.answerMs);
    QCOMPARE(test.edge.writes, 2);

    test.edge.isMute = true;
    start = test.edge.now;
    test.keeper->writeAll(done);
    test.edge.run(5000);
    QCOMPARE(runs, 3);
    QVERIFY(doneAt - start <= 1000);
    test.keeper->writeAll(done); // Windows ends the session right after that, say. It has had its second.
    QCOMPARE(runs, 4);
    test.edge.run(5000);
    QCOMPARE(runs, 4);
}

void TestSignIn::aSignInIsWrittenSoonAndOnce()
{
    Fixture test;
    test.awake();
    test.edge.writes = 0;
    test.keeper->signInLeft(Fixture::Name);
    test.edge.run(3000);
    test.keeper->signInLeft(Fixture::Name); // A second step.
    test.edge.run(4000);
    QCOMPARE(test.edge.writes, 0);
    test.edge.run(120'000);
    QCOMPARE(test.edge.writes, 1);
}

void TestSignIn::knowsWhenASignInPageWasLeft()
{
    Service service;
    service.url = QUrl(u"https://mail.google.com/"_s);
    SignInWatch watch(service);
    const QUrl app(u"https://mail.google.com/mail/u/0/"_s);
    const QUrl signIn(u"https://accounts.google.com/v3/signin/identifier"_s);
    QVERIFY(!watch.hasLeft(app));
    QVERIFY(!watch.hasLeft(signIn));
    QVERIFY(!watch.hasLeft(signIn));
    QVERIFY(watch.hasLeft(app));
    QVERIFY(!watch.hasLeft(app));
    QVERIFY(!watch.hasLeft(signIn));
    QVERIFY(watch.hasLeft()); // A window that closes itself afterwards.
    QVERIFY(!watch.hasLeft());
}

// ------------------------------------------------------------------------------------------------------------- the cookies

void TestSignIn::readsOnlyWhatCanComeBack()
{
    const QString answer = answerWith({ cookie(u"key"_s), cookie(u"lasting"_s, { { u"session"_s, false } }), cookie(u"opaque"_s, { { u"partitionKeyOpaque"_s, true } }),
                                        cookie(u"odd"_s, { { u"domain"_s, u"a\"b"_s } }), cookie(u"none"_s, { { u"domain"_s, QString() } }),
                                        cookie(u"{\"session\":false}]"_s) });
    const auto found = SessionCookies::from(toSecret(answer));
    QVERIFY(found);
    QCOMPARE(found->count(), std::size_t(2));
    QCOMPARE(SessionCookies::from(found->answer())->answer(), found->answer());
}

void TestSignIn::setsACookieOfOneHostByItsAddress()
{
    const auto set = [](const QJsonObject& other)
    {
        const auto found = SessionCookies::from(toSecret(answerWith({ cookie(u"key"_s, other) })));
        return QJsonDocument::fromJson(toQt(found->toSet()).toUtf8()).object().value(u"cookies"_s).toArray().at(0).toObject();
    };
    const QJsonObject host = set({});
    QCOMPARE(host.value(u"url"_s), u"https://mail.example.com/"_s);
    QVERIFY(!host.contains(u"domain"_s));
    QVERIFY2(!host.contains(u"sameSite"_s), "not given is not the same as any value");
    QCOMPARE(host.value(u"httpOnly"_s), true);
    QCOMPARE(set({ { u"secure"_s, false } }).value(u"url"_s), u"http://mail.example.com/"_s);
    const QJsonObject domain = set({ { u"domain"_s, u".example.com"_s }, { u"sameSite"_s, u"None"_s } });
    QCOMPARE(domain.value(u"domain"_s), u".example.com"_s);
    QVERIFY(!domain.contains(u"url"_s));
    QCOMPARE(domain.value(u"sameSite"_s), u"None"_s);
}

void TestSignIn::keepsNoMoreThanItsBounds()
{
    QJsonArray many;
    for (int i = 0; i < 1000; ++i) { many.append(cookie(QString::number(i))); }
    QCOMPARE(SessionCookies::from(toSecret(answerWith(many)))->count(), SessionCookies::MaxCount);

    QJsonArray large;
    for (int i = 0; i < 100; ++i) { large.append(cookie(QString::number(i), { { u"value"_s, QString(20'000, u'x') } })); }
    const auto found = SessionCookies::from(toSecret(answerWith(large)));
    QVERIFY(found->answer().size() <= SessionCookies::MaxCharacters + SessionCookies::MaxCount + 20);
    QVERIFY(found->count() > 20);

    const QString huge = answerWith({ cookie(u"huge"_s, { { u"value"_s, QString(40'000, u'x') } }), cookie(u"key"_s) });
    QCOMPARE(SessionCookies::from(toSecret(huge))->count(), std::size_t(1));
}

void TestSignIn::readsNonsense_data()
{
    QTest::addColumn<QString>("answer");
    const QString whole = answerWith({ cookie(u"key"_s) });
    for (qsizetype length = 0; length < whole.size(); length += 7) { QTest::addRow("cut after %d", int(length)) << whole.first(length); }
    QTest::newRow("nothing in it") << u"{}"_s;
    QTest::newRow("no list") << u"{\"cookies\":3}"_s;
    QTest::newRow("null") << u"null"_s;
    QTest::newRow("deep") << u"{\"cookies\":"_s + QString(100'000, u'[');
    QTest::newRow("backslash at the end") << u"{\"cookies\":[{\"name\":\"\\"_s;
}

void TestSignIn::readsNonsense()
{
    QFETCH(QString, answer);
    QVERIFY(!SessionCookies::from(toSecret(answer)));
}

void TestSignIn::theVaultHoldsNothingReadable()
{
    QByteArray locked;
    bool works = true;
    SessionVault vault({ [&](void* memory, std::size_t bytes)
                         {
                             if (!works || !Edge::scramble(memory, bytes)) { return false; }
                             locked = QByteArray(static_cast<const char*>(memory), static_cast<qsizetype>(bytes));
                             return true;
                         },
                         [&](void* memory, std::size_t bytes) { return works && Edge::scramble(memory, bytes); } });
    const SessionCookies cookies = *SessionCookies::from(toSecret(answerWith({ cookie(u"key"_s) })));
    vault.put(u"mail"_s, cookies);
    QVERIFY(!locked.isEmpty());
    const QString secret = u"v-key"_s;
    QVERIFY(!locked.contains(QByteArrayView(reinterpret_cast<const char*>(secret.utf16()), secret.size() * 2)));
    QCOMPARE(vault.get(u"mail"_s)->answer(), cookies.answer());
    QVERIFY(!vault.get(u"chat"_s));
    vault.drop(u"mail"_s);
    QVERIFY(vault.isEmpty());

    works = false;
    vault.put(u"mail"_s, cookies);
    QVERIFY2(vault.isEmpty(), "rather nothing than something readable");
}

void TestSignIn::secretsAreOverwritten()
{
    char text[] = "secret";
    wipe(text, 3);
    QCOMPARE(QByteArray(text, 6), QByteArray("\0\0\0ret", 6));
}

// ---------------------------------------------------------------------------------------------------------- random sequences

/** COMMSHUB_SEQUENCES plays more of them, from COMMSHUB_SEED on. COMMSHUB_SAY names each one first, for one that ends the program. */
void TestSignIn::theNextEdgeOpensNothingByItself_data()
{
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<QByteArray>("after");
    const auto add = [](const char* name, const QByteArray& head, const QByteArray& list, const QByteArray& tail)
    {
        QTest::newRow(name) << head + list + tail << head + tail;
    };
    // As Edge writes it, on one line. A number of 64 bits and one with a long fraction must stay as they are.
    // After a proper end only the name is left.
    add("only the last one", R"({"profile":{"last_active_profiles":[],"last_used":")", "WV2Profile_app", R"(","x":1.0}})");
    add("the last one before the empty list", R"({"last_used":"y","profile":{"last_used":")", "a", R"(","last_active_profiles":[]}})");
    add("as it was found", R"({"os_crypt":{"audit_enabled":true,"encrypted_key":"RFBBUEkBAAAA0Iyd=="},"profile":{"info_cache":{"WV2Profile_app":{"active_time":1766930000.1234567}},)"
        R"("last_active_profiles":[)", R"("WV2Profile_other","WV2Profile_app")", R"(],"last_used":"","profile_counts_reported":"13411403627123456789"}})");
    add("with spaces", "{ \"profile\" : {\n  \"last_active_profiles\" : [", "\n  \"a\"\n", "] } }\n");
    add("the same words before it", R"({"last_active_profiles":["x"],"other":"last_active_profiles","profile":{"last_active_profiles":[)", R"("a")", "]}}");
    add("the same words after it", R"({"profile":{"last_active_profiles":[)", R"("a")", R"(],"x":{"last_active_profiles":["b"]}}})");
}

void TestSignIn::theNextEdgeOpensNothingByItself()
{
    QFETCH(const QByteArray, before);
    QFETCH(const QByteArray, after);
    QCOMPARE(withoutLastOpened(before), after);
    QCOMPARE(withoutLastOpened(after), std::nullopt);

    QTemporaryDir folder;
    const QString name = folder.filePath(u"EBWebView/Local State"_s);
    QVERIFY(forgetLastOpened(folder.path()));               // There is none before the first start.
    QVERIFY(!QFile::exists(name) && QDir().mkpath(folder.filePath(u"EBWebView"_s)));
    const auto write = [&name](const QByteArray& text) { QFile file(name); return file.open(QIODevice::WriteOnly) && file.write(text) == text.size(); };
    const auto read = [&name] { QFile file(name); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("none"); };
    QVERIFY(write(before));
    QVERIFY(forgetLastOpened(folder.path()));
    QCOMPARE(read(), after);
    QVERIFY(forgetLastOpened(folder.path()));               // It is empty now, and nobody has to wait for that.
    QCOMPARE(read(), after);
    QCOMPARE(QDir(folder.filePath(u"EBWebView"_s)).entryList(QDir::Files), QStringList { u"Local State"_s });
}

void TestSignIn::theNextEdgeForgetsBoth()
{
    const QByteArray text = R"({"a":1,"profile":{"last_active_profiles":["one","two"],"last_used":"two","z":{}}})";
    QCOMPARE(withoutLastOpened(text), R"({"a":1,"profile":{"last_active_profiles":[],"last_used":"","z":{}}})");
}

void TestSignIn::whatIsNotUnderstoodStaysAsItIs_data()
{
    QTest::addColumn<QByteArray>("text");
    QTest::newRow("nothing") << QByteArray();
    QTest::newRow("no JSON") << QByteArray(R"("profile":{"last_active_profiles":["a"]})");
    QTest::newRow("cut off") << QByteArray(R"({"profile":{"last_active_profiles":["a"])");
    QTest::newRow("a list of its own") << QByteArray(R"([{"profile":{"last_active_profiles":["a"]}}])");
    QTest::newRow("no such group") << QByteArray(R"({"last_active_profiles":["a"]})");
    QTest::newRow("another kind") << QByteArray(R"({"profile":{"last_active_profiles":{"a":["b"]}}})");
    QTest::newRow("a list that is not understood, and a name") << QByteArray(R"({"profile":{"last_active_profiles":["a]b"],"last_used":"a"}})");
    QTest::newRow("a bracket in a name") << QByteArray(R"({"profile":{"last_active_profiles":["a]b"]}})");
}

void TestSignIn::whatIsNotUnderstoodStaysAsItIs()
{
    QFETCH(const QByteArray, text);
    QCOMPARE(withoutLastOpened(text), std::nullopt);

    // And nobody waits for it, because it would not change.
    QTemporaryDir folder;
    QFile file(folder.filePath(u"EBWebView/Local State"_s));
    QVERIFY(QDir().mkpath(folder.filePath(u"EBWebView"_s)) && file.open(QIODevice::WriteOnly) && file.write(text) == text.size());
    file.close();
    QVERIFY(forgetLastOpened(folder.path()));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), text);
}

/** What keeps it from being read does not matter. Here it is a folder. Who has the file of a real one is in tst_engine_edge. */
void TestSignIn::whatCannotBeReadIsNotForgotten()
{
    QTemporaryDir folder;
    QVERIFY(QDir().mkpath(folder.filePath(u"EBWebView/Local State"_s)));
    QVERIFY(!forgetLastOpened(folder.path()));
}

void TestSignIn::whoSignsInAnewIsNotDeleted_data()
{
    QTest::addColumn<bool>("isAlone");
    QTest::addColumn<bool>("isAtQuit");
    QTest::newRow("a moment later") << true << false;
    QTest::newRow("a moment later, and another one is still to go") << false << false;
    QTest::newRow("at quit") << true << true;
    QTest::newRow("at quit, and another one is still to go") << false << true;
}

/** The next start deletes what is in the list. The list can't be changed at the moment when somebody signs in again. */
void TestSignIn::whoSignsInAnewIsNotDeleted()
{
#ifdef Q_OS_WIN
    QSKIP("There a folder is not closed that easily.");
#else
    if (::geteuid() == 0) { QSKIP("Root can write everywhere."); }
    QFETCH(const bool, isAlone);
    QFETCH(const bool, isAtQuit);
    const QTemporaryDir folder;
    const QString file = folder.filePath(u"list"_s);
    const auto mayWrite = [&](bool may)
    {
        return QFile::setPermissions(folder.path(), may ? QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner : QFile::ReadOwner | QFile::ExeOwner);
    };
    const QStringList others = isAlone ? QStringList() : QStringList { u"app-chat"_s };
    auto list = std::make_unique<ProfilesToDelete>(file);
    QCOMPARE(list->names(), QStringList());
    list->add(u"app-mail"_s);
    if (!isAlone) { list->add(u"app-chat"_s); }
    QCOMPARE(ProfilesToDelete(file).names(), QStringList { u"app-mail"_s } + others);

    QVERIFY(mayWrite(false));
    list->remove(u"app-mail"_s);
    QTest::qWait(700);
    QCOMPARE(list->names(), others);
    QCOMPARE(ProfilesToDelete(file).names(), QStringList { u"app-mail"_s } + others);
    QVERIFY(mayWrite(true));
    if (isAtQuit) { list.reset(); }
    QTRY_COMPARE(ProfilesToDelete(file).names(), others);
    QCOMPARE(QFile::exists(file), !isAlone);
#endif
}

void TestSignIn::holdsWhateverHappens()
{
    QTemporaryDir folder;
    const QString marks = folder.filePath(u"marks"_s);
    const int given = qEnvironmentVariableIntValue("COMMSHUB_SEQUENCES");
    const int count = given > 0 ? given : 2000;
    const quint32 first = static_cast<quint32>(std::max(qEnvironmentVariableIntValue("COMMSHUB_SEED"), 1));
    const bool says = qEnvironmentVariableIsSet("COMMSHUB_SAY");
    play::Play::Tally sum;
    for (quint32 seed = first; seed - first < static_cast<quint32>(count); ++seed)
    {
        if (says) { qInfo("seed %u", seed); }
        const std::vector<play::Step> steps = play::sequence(seed);
        const auto fault = play::run(steps, marks, &sum);
        if (!fault) { continue; }
        const std::vector<play::Step> fewer = play::cutDown(steps, fault->rule, marks);
        QFAIL(qPrintable(u"Seed %1: %2, %3\nThe shortest that does it:\n%4"_s
                             .arg(seed).arg(fault->rule, play::run(fewer, marks)->details, play::describe(fewer))));
    }
    // Or it would prove nothing.
    if (given > 0) { return; }
    QCOMPARE_GT(sum.served, 3 * count);
    QCOMPARE_GT(sum.restored, count / 10);
    QCOMPARE_GT(sum.missed, count / 10);
    QCOMPARE_GT(sum.dropped, count / 50);
    QCOMPARE_LT(sum.helpless, sum.served / 20);
    QCOMPARE_GT(sum.encrypted, count / 2);
    QCOMPARE_GT(sum.gotBack, count / 2);
    QCOMPARE_GT(sum.wentBack, count / 50);
}

/** What random sequences have found, cut down. */
void TestSignIn::holdsInTheseCasesToo_data()
{
    using enum play::Does;
    QTest::addColumn<std::vector<play::Step>>("steps");
    const auto add = [](const char* name, std::vector<play::Step> steps) { QTest::newRow(name) << std::move(steps); };

    add("Edge never takes the session cookies back",
        { { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { Leave, 0, 0, 10 }, { Open, 0, 0, 0 }, { AnswersTake, 0, -1, 5'000 } });

    add("forgotten, and somebody else comes as it goes",
        { { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { Forget, 0, 0, 0 }, { Open, 1, 0, 0 }, { Leave, 0, 0, 0 } });
    add("forgotten, and a page outlives it",
        { { OpenElsewhere, 1, 0, 0 }, { Open, 0, 0, 100 }, { SignIn, 1, 0, 0 }, { Forget, 0, 0, 0 } });
    add("standby while it is read", { { Open, 1, 0, 100 }, { SignIn, 1, 0, 0 }, { Leave, 1, 0, 0 }, { Standby, 0, 15'000, 0 } });
    add("standby while Edge opens the file",
        { { Open, 0, 0, 100 }, { Leave, 0, 0, 100 }, { ScannerIsFirst, 0, 4'000, 277 }, { Open, 1, 0, 390 }, { Standby, 0, 3'600'000, 0 } });
    add("standby while a page is made", { { Open, 0, 0, 0 }, { Standby, 1, 15'000, 0 }, { Leave, 0, 0, 0 }, { OpenElsewhere, 0, 0, 0 } });
    add("a page after more than ten seconds",
        { { PagesTake, 1, 12'000, 0 }, { Open, 1, 0, 847 }, { Leave, 1, 0, 9'559 }, { Open, 2, 0, 1'819 }, { Leave, 2, 0, 10 }, { Open, 0, 0, 0 } });
    add("erased at once", { { FileIsOpened, 0, 150, 0 }, { Open, 0, 0, 100 }, { Erase, 0, 30, 0 } });
    add("left at once",
        { { AnswersAre, 2, 0, 0 }, { FileIsOpened, 0, 400, 0 }, { Open, 0, 0, 100 }, { Leave, 0, 0, 0 }, { Open, 0, 0, 0 } });
    add("our cookie is missing, says a slow Edge",
        { { Open, 1, 0, 100 }, { SignIn, 1, 0, 0 }, { Leave, 1, 0, 1'000 }, { ScannerIsFirst, 0, 1'500, 0 }, { AnswersTake, 1, 10'100, 0 }, { Open, 1, 0, 12'000 } });
    add("the file is taken again and again",
        { { Open, 0, 0, 100 }, { Leave, 0, 0, 0 }, { ScannerReads, 0, 9'000, 0 }, { FileIsFree, 0, 9'000, 0 }, { ScannerIsFirst, 0, 9'900, 1'000 },
          { Open, 0, 0, 10'000 }, { ScannerIsFirst, 0, 45'000, 0 } });

    add("forgotten, and the next one was on its way",
        { { Open, 1, 0, 0 }, { PagesTake, 1, 10'010, 100 }, { ComingPagesHold, 1, 0, 0 }, { SignIn, 1, 0, 0 }, { Forget, 0, 0, 0 },
          { Open, 0, 0, 0 }, { Leave, 0, 0, 0 }, { Crash, 1, 0, 0 }, { Open, 0, 0, 0 } });
    add("the browser ends while it is erased",
        { { Open, 1, 0, 0 }, { FileIsFree, 1, 1'900, 100 }, { LeaveSignIn, 1, 0, 364 }, { Erase, 0, 3'000, 3'596 }, { ChangeSession, 0, 2, 1'162 },
          { BrowserEnds, 0, 20, 0 } });
    add("a page is made in the place of a late one",
        { { Open, 1, 0, 100 }, { PagesTake, 1, -1, 0 }, { Open, 0, 0, 0 }, { Erase, 0, 3'000, 0 }, { Open, 0, 0, 4'160 },
          { PagesTake, 0, 170, 16'357 }, { Open, 2, 0, 0 }, { Leave, 0, 0, 0 } });
    add("a forgotten page never comes",
        { { PagesTake, 0, -1, 0 }, { Open, 0, 0, 0 }, { Open, 1, 0, 0 }, { PagesTake, 0, 170, 0 }, { Forget, 0, 0, 0 }, { Leave, 0, 0, 0 },
          { Open, 0, 0, 18'736 }, { Leave, 1, 0, 0 }, { Open, 1, 0, 0 }, { Leave, 0, 0, 0 } });
    add("erased, and Edge does not tell of our cookie",
        { { ScannerIsFirst, 0, 200, 0 }, { Open, 0, 0, 100 }, { Leave, 0, 0, 0 }, { PagesTake, 1, 12'000, 0 }, { Open, 0, 0, 5'000 },
          { Erase, 0, 3'000, 0 }, { AnswersAre, 2, 0, 10'000 }, { FileIsFree, 1, 4'150, 0 } });
    add("a late page keeps a profile without the file",
        { { Open, 0, 0, 100 }, { Leave, 0, 0, 0 }, { FileIsOpened, 1, -1, 10 }, { Open, 0, 0, 0 }, { PagesTake, 1, 25'000, 0 },
          { ScannerReads, 0, 15'000, 10'000 }, { Crash, 0, 0, 0 }, { Open, 0, 0, 0 } });
    add("signed in, and another browser has a page as well",
        { { Open, 0, 0, 68 }, { AnswersTake, 1, 10'100, 0 }, { OpenElsewhere, 1, 0, 10 }, { SignIn, 0, 0, 16'233 }, { Open, 2, 0, 0 },
          { LeaveSignIn, 0, 0, 0 }, { Leave, 0, 0, 10'000 }, { BrowserEnds, 0, 300, 0 } });
    add("the old browser's page is read while the new one's gets the session",
        { { OpenElsewhere, 1, 0, 0 }, { AnswersAre, 1, 0, 100 }, { AnswersAre, 0, 0, 0 }, { FileIsOpened, 1, 400, 0 }, { SignIn, 1, 0, 0 },
          { LeaveSignIn, 1, 0, 5'000 }, { Open, 0, 0, 86 }, { ChangeSession, 0, 1, 9'984 }, { Leave, 1, 0, 0 } });
    add("a page that a slow Edge makes for the old browser",
        { { FileIsBarred, 1, 0, 0 }, { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { MoveToNewEdge, 0, 0, 1'000 }, { Open, 0, 0, 0 },
          { AnswersTake, 1, 9'900, 100 }, { MoveToNewEdge, 0, 0, 0 }, { Open, 0, 0, 53'493 } });

    add("Edge drops the session as one of two pages closes",
        { { Open, 0, 0, 0 }, { SharedPagesDrop, 1, 0, 0 }, { Open, 1, 0, 152 }, { SignIn, 1, 0, 0 }, { Leave, 0, 0, 0 } });
    add("a little after a second page was made", { { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { SharedPagesDrop, 2, 300, 1 }, { Open, 1, 0, 0 } });
    add("as a page goes that nobody wanted any more",
        { { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { SharedPagesDrop, 1, 0, 0 }, { Open, 1, 0, 0 }, { Leave, 1, 0, 0 } });
    add("before the last page has crashed, and nobody was there to notice",
        { { SharedPagesDrop, 1, 30, 0 }, { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { Crash, 0, 0, 0 }, { Open, 0, 0, 0 }, { Crash, 0, 0, 5'000 },
          { Open, 0, 0, 0 } });
    add("before there was anything in it",
        { { SharedPagesDrop, 1, 30, 0 }, { Open, 0, 0, 100 }, { Leave, 0, 0, 0 }, { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { Crash, 0, 0, 1'000 },
          { Open, 0, 0, 0 } });
    add("as the next page is made for one that has crashed",
        { { SharedPagesDrop, 2, 0, 0 }, { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { Crash, 0, 0, 1 }, { Open, 0, 0, 0 } });
    add("a slow Edge has not taken ours when the page goes, and its site still does something",
        { { AnswersTake, 1, 9'900, 0 }, { OpenElsewhere, 3, 0, 100 }, { AnswersTake, 1, 5, 0 }, { ChangeSession, 1, 2, 0 }, { Leave, 3, 0, 5 },
          { ChangeSession, 1, 2, 0 } });
    add("signed in, and nobody has the page that comes in the place of the old one",
        { { Open, 0, 0, 100 }, { AnswersTake, 0, 2'900, 0 }, { SignIn, 0, 0, 0 }, { LeaveSignIn, 0, 0, 0 }, { Leave, 0, 0, 0 }, { Open, 0, 0, 7'742 },
          { BrowserEnds, 0, 300, 0 } });
    add("found missing by two at once, and its site has signed in again",
        { { Open, 1, 0, 0 }, { SharedPagesDrop, 1, 900, 0 }, { Open, 0, 0, 100 }, { SignIn, 1, 0, 100 }, { Leave, 1, 0, 492 },
          { AnswersTake, 0, 150, 521 }, { Open, 1, 0, 400 }, { SignIn, 1, 0, 0 } });
    add("nobody wants the page any more that waits for a slow Edge, and another browser does",
        { { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { AnswersTake, 1, 9'900, 0 }, { Leave, 0, 0, 0 }, { Open, 0, 0, 100 }, { Leave, 0, 0, 0 },
          { OpenElsewhere, 0, 0, 116'795 } });
    add("the last page goes as the next one is made, and Edge drops the session a little later",
        { { ComingPagesHold, 1, 0, 0 }, { SharedPagesDrop, 1, 300, 0 }, { Open, 0, 0, 100 }, { SignIn, 0, 0, 10 }, { Leave, 0, 0, 0 }, { Open, 0, 0, 0 },
          { Leave, 0, 0, 10 }, { Open, 0, 0, 0 } });
    add("dropped again while they are given back",
        { { Open, 1, 0, 0 }, { Open, 0, 0, 288 }, { SignIn, 0, 0, 0 }, { Open, 2, 0, 0 }, { SharedPagesDrop, 1, 0, 100 }, { Leave, 2, 0, 7 },
          { Leave, 1, 0, 0 } });
    add("as a page is made that nobody wants any more, and it stays while somebody waits for another browser",
        { { Open, 0, 0, 0 }, { SharedPagesDrop, 2, 0, 1'000 }, { SignIn, 0, 0, 10 }, { Open, 1, 0, 0 }, { Leave, 1, 0, 0 }, { OpenElsewhere, 1, 0, 0 },
          { Open, 2, 0, 0 } });
    add("dropped again while they are given back, and somebody gets the page right after that",
        { { SharedPagesDrop, 1, 900, 0 }, { Open, 2, 0, 100 }, { SignIn, 2, 0, 0 }, { Open, 1, 0, 100 }, { Leave, 1, 0, 825 }, { Open, 1, 0, 0 },
          { SharedPagesDrop, 2, 0, 0 } });
    add("the browser ends as one of two pages closes",
        { { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { Forget, 0, 0, 0 }, { Leave, 0, 0, 0 }, { Open, 1, 0, 0 }, { Open, 0, 0, 1'000 }, { SignIn, 0, 0, 0 },
          { Leave, 0, 0, 0 }, { Open, 0, 0, 5'000 }, { Leave, 1, 0, 0 }, { BrowserEnds, 0, 0, 0 }, { Open, 1, 0, 0 } });
    add("the browser ends twice within a few seconds",
        { { Open, 0, 0, 100 }, { SignIn, 0, 0, 0 }, { Forget, 0, 0, 0 }, { Leave, 0, 0, 0 }, { Open, 1, 0, 0 }, { Open, 0, 0, 1'000 }, { SignIn, 0, 0, 0 },
          { Leave, 0, 0, 10 }, { BrowserEnds, 0, 0, 0 }, { Open, 0, 0, 5'000 }, { Leave, 1, 0, 0 }, { BrowserEnds, 0, 0, 0 }, { Open, 1, 0, 0 } });
    add("a late page of another browser gets the file, and a slow Edge says that ours is missing",
        { { OpenElsewhere, 2, 0, 0 }, { PagesTake, 0, 12'000, 0 }, { AnswersTake, 0, 9'900, 0 }, { ComingPagesHold, 1, 0, 10'000 }, { Open, 1, 0, 0 },
          { Leave, 2, 0, 0 }, { FileIsOpened, 1, -1, 0 }, { Open, 0, 0, 21'809 }, { Leave, 1, 0, 0 }, { PagesTake, 0, 900, 17'029 } });

    // With profiles that are encrypted.
    add("broken when it is back, and a scanner has its file first",
        { { StoreTakes, 1, 3'000, 10'000 }, { ScannerIsFirst, 0, 800, 0 }, { Open, 0, 0, 5'000 }, { Leave, 0, 0, 5 }, { Open, 0, 0, 0 } });
    add("the disk fails as the app goes, and what it was made of is still there",
        { { StoreTakes, 1, 0, 5'000 }, { Open, 1, 0, 100 }, { StoreIs, 3, 0, 0 }, { Leave, 1, 0, 10 }, { ProfileBreaks, 0, 0, 5'000 } });
    add("broken, and somebody has its files open for minutes",
        { { Open, 1, 0, 1'000 }, { Leave, 1, 0, 10'000 }, { ScannerIsFirst, 0, 800, 0 }, { Open, 0, 0, 300 }, { StoreIs, 2, 0, 0 },
          { ProfileBreaks, 0, 0, 200'000 } });
    add("erased, and a page of another browser is late",
        { { StoreTakes, 1, 600, 0 }, { PagesTake, 1, 25'000, 0 }, { Open, 0, 0, 10'000 }, { Erase, 0, 30, 1'000 }, { OpenElsewhere, 1, 0, 1'000 } });
    add("ended by force, and broken at the next start",
        { { Open, 4, 0, 100 }, { FileIsFree, 1, 4'150, 86 }, { Kill, 0, 0, 0 }, { ProfileBreaks, 1, 0, 0 } });
    add("broken while a page of it is open",
        { { ProfileBreaks, 1, 0, 100 }, { ScannerIsFirst, 0, 4'000, 2'998 }, { Open, 0, 0, 271 }, { Leave, 0, 0, 0 }, { ScannerReads, 0, 15'000, 5'000 },
          { Open, 0, 0, 12'340 }, { ProfileBreaks, 0, 0, 0 } });
    add("erased while it was on its way back, and the next page fails",
        { { StoreTakes, 1, 3'000, 0 }, { Erase, 0, 800, 0 }, { Open, 0, 0, 0 }, { FileIsOpened, 1, 400, 0 }, { NextPageFails, 0, 0, 5'000 } });
    add("a cookie of ours that was set only now proves nothing",
        { { StoreTakes, 1, 0, 5'000 }, { ScannerIsFirst, 0, 5, 0 }, { Open, 1, 0, 0 }, { Open, 0, 0, 1'000 }, { SignIn, 0, 0, 0 }, { Leave, 1, 0, 10 },
          { BrowserEnds, 0, 20, 0 }, { Open, 1, 0, 2'833 }, { ProfileBreaks, 0, 0, 0 } });
    add("broken, and another browser may still get a page of it",
        { { Open, 0, 0, 1'000 }, { Leave, 0, 0, 0 }, { PagesTake, 1, -1, 5'000 }, { OpenElsewhere, 0, 0, 92 }, { Leave, 0, 0, 0 }, { Open, 0, 0, 0 },
          { ProfileBreaks, 0, 0, 0 } });
    add("broken, and another browser has had it since",
        { { StoreTakes, 1, 60, 5'000 }, { Open, 0, 0, 1'000 }, { SignIn, 0, 0, 0 }, { Leave, 0, 0, 10 }, { ProfileBreaks, 0, 0, 0 },
          { OpenElsewhere, 0, 0, 5'000 }, { BrowserEnds, 1, 0, 0 }, { Leave, 0, 0, 0 }, { Open, 0, 0, 0 } });
    add("our cookie is lost, and the store cannot go back yet",
        { { Open, 0, 0, 153 }, { Leave, 0, 0, 5'000 }, { AnswersTake, 0, 5'500, 0 }, { Open, 0, 0, 57 }, { StoreIs, 2, 0, 0 }, { MarkIsLost, 0, 0, 50'553 } });
    add("the store is slow, and so is whoever has the file",
        { { StoreTakes, 0, 30'000, 0 }, { OpenElsewhere, 0, 0, 0 }, { Open, 2, 0, 1'000 }, { FileIsFree, 0, 4'150, 0 }, { ScannerIsFirst, 0, 5, 5'542 } });
    add("all encrypted at the end, and erased at the next start with a disk that fails",
        { { Restart, 1, 0, 0 }, { Erase, 0, 30, 0 }, { StoreIs, 3, 0, 0 }, { OpenElsewhere, 2, 0, 0 }, { MoveToNewEdge, 1, 0, 100 } });
    add("gone back, asked for by two, and left at once",
        { { StoreTakes, 0, 0, 0 }, { ScannerIsFirst, 0, 200, 0 }, { ComingPagesHold, 1, 0, 0 }, { Open, 0, 0, 100 }, { Open, 1, 0, 0 }, { Leave, 1, 0, 0 },
          { Leave, 0, 0, 7 }, { Open, 0, 0, 0 } });
    add("erased with a disk that fails, and opened again",
        { { Open, 0, 0, 615 }, { Leave, 0, 0, 3'779 }, { StoreIs, 3, 0, 0 }, { Erase, 0, 3'000, 0 }, { Open, 0, 0, 1'000 }, { Leave, 0, 0, 5'000 } });
    add("our cookie is lost for good, and the file is held for long each time",
        { { StoreTakes, 0, 0, 0 }, { Open, 0, 0, 100 }, { MarkIsLost, 0, 0, 0 }, { FileIsFree, 1, 4'150, 0 }, { Leave, 0, 0, 86'138 }, { Open, 2, 0, 0 },
          { Leave, 2, 0, 0 }, { Open, 0, 0, 5'000 } });
    add("erased while somebody waits for the file",
        { { StoreTakes, 0, 600, 0 }, { Erase, 1, 800, 5'000 }, { NextPageFails, 1, 0, 0 }, { Open, 3, 0, 614 }, { Erase, 1, 800, 0 },
          { ScannerReads, 1, 45'000, 0 } });
    add("gone back without our cookie, encrypted again, and broken",
        { { Open, 1, 0, 1'000 }, { MarkIsLost, 0, 0, 0 }, { Leave, 1, 0, 5'000 }, { Open, 1, 0, 5'141 }, { Leave, 1, 0, 0 }, { PagesTake, 1, 12'000, 5'000 },
          { Open, 1, 0, 12'625 }, { ProfileBreaks, 0, 0, 0 } });
    add("gone back once, and broken later, when our cookie was there again",
        { { Open, 1, 0, 1'000 }, { MarkIsLost, 0, 0, 0 }, { Leave, 1, 0, 5'000 }, { Open, 1, 0, 14'000 }, { Leave, 1, 0, 5'000 },
          { ScannerIsFirst, 0, 300, 0 }, { Open, 1, 0, 250 }, { ProfileBreaks, 0, 0, 0 } });
    add("broken, while another Edge is still making a page in it",
        { { Open, 2, 0, 174 }, { MoveToNewEdge, 0, 0, 0 }, { PagesTake, 1, 25'000, 10 }, { ProfileBreaks, 0, 0, 5'000 }, { Open, 1, 0, 100 },
          { MoveToNewEdge, 0, 0, 0 }, { Open, 0, 0, 0 } });
    add("left while our cookie is asked for, and it is missing",
        { { Open, 0, 0, 1'000 }, { Leave, 0, 0, 10 }, { Open, 0, 0, 0 }, { PagesTake, 0, 4'000, 0 }, { ScannerIsFirst, 0, 800, 762 }, { Leave, 0, 0, 0 },
          { AnswersTake, 0, 9'900, 0 }, { Open, 0, 0, 5'000 }, { ProfileBreaks, 1, 0, 0 }, { Leave, 0, 0, 0 } });
    add("Edge refuses our cookie, and the file is held for long each time",
        { { Open, 0, 0, 0 }, { StoreTakes, 0, 3'000, 166 }, { Leave, 0, 0, 10 }, { Open, 0, 0, 0 }, { FileIsFree, 1, 4'150, 0 }, { MarksAreRefused, 1, 0, 0 } });
    add("Edge refuses our cookie, and is slow to say so",
        { { Open, 0, 0, 1'000 }, { MarksAreRefused, 1, 0, 0 }, { Leave, 0, 0, 10 }, { Open, 0, 0, 1'000 }, { SignIn, 0, 0, 0 }, { Leave, 0, 0, 0 },
          { StoreIs, 0, 0, 3'585 }, { AnswersTake, 0, 2'900, 0 }, { OpenElsewhere, 0, 0, 179 }, { AnswersTake, 0, 10'100, 98'962 } });
    add("the encryption is turned on while the folder of a page that failed is still being made",
        { { NextPageFails, 0, 0, 0 }, { FileIsOpened, 1, 150, 0 }, { Erase, 1, 30, 82 }, { StoreComes, 0, 4'150, 0 } });
    add("broken before our cookie was ever there",
        { { StoreTakes, 1, 600, 5'000 }, { Open, 0, 0, 100 }, { AnswersTake, 1, 1'200, 580 }, { SignIn, 0, 0, 0 }, { Leave, 0, 0, 1'760 },
          { ProfileBreaks, 0, 0, 0 }, { StoreIs, 1, 0, 0 }, { Open, 0, 0, 249 }, { Leave, 0, 0, 10'000 } });
    add("a profile breaks, and the disk fails as well",
        { { Open, 1, 0, 0 }, { ScannerIsFirst, 0, 5, 1'000 }, { SignIn, 1, 0, 0 }, { Leave, 1, 0, 5'000 }, { Open, 0, 0, 270 }, { ProfileBreaks, 0, 0, 0 },
          { StoreIs, 3, 0, 0 }, { MarksAreRefused, 1, 0, 5'000 } });
    add("found, asleep for a moment, and broken when it is opened again",
        { { StoreTakes, 1, 60, 5'000 }, { Open, 0, 0, 1'000 }, { SignIn, 0, 0, 0 }, { Leave, 0, 0, 8'000 }, { Open, 0, 0, 500 }, { Leave, 0, 0, 2'700 },
          { ProfileBreaks, 0, 0, 0 }, { Open, 0, 0, 5'000 } });
    add("found, and broken when the browser has crashed",
        { { StoreTakes, 1, 60, 5'000 }, { Open, 0, 0, 1'000 }, { SignIn, 0, 0, 0 }, { Leave, 0, 0, 8'000 }, { Open, 0, 0, 500 }, { BrowserEnds, 0, 0, 10 },
          { Leave, 0, 0, 2'700 }, { ProfileBreaks, 0, 0, 0 }, { Open, 0, 0, 5'000 } });
}

void TestSignIn::aProfileThatSomebodyHasIsPutAwaySoonAfter_data()
{
    QTest::addColumn<bool>("isEncrypted");
    QTest::newRow("the profile") << false;
    QTest::newRow("what it was made of") << true;
}

/** "Ten minutes after an app falls asleep", say the settings. A virus scanner that is there at that moment may not make many more of it. */
void TestSignIn::aProfileThatSomebodyHasIsPutAwaySoonAfter()
{
    QFETCH(bool, isEncrypted);
    Fixture test;
    SimpleStore store(test.edge);
    bool& isHeld = isEncrypted ? store.isRestHeld : store.isHeld;
    test.keeper->keepWith(store);
    test.keeper->close(test.awake(), End::Closed);
    const qint64 asleep = test.edge.now;
    isHeld = true;
    test.edge.run(625'000);
    QVERIFY(!store.isAway && !store.triedAt.isEmpty());
    QCOMPARE_LT(store.triedAt.constFirst() - asleep, 610'000);
    QCOMPARE_GE(store.triedAt.constFirst() - asleep, 600'000);
    QCOMPARE_LE(store.triedAt.size(), 3);                   // And nobody is kept busy by that.
    isHeld = false;
    test.edge.run(11'000);
    QVERIFY2(store.isAway, qPrintable(u"%1 tries, the last one %2 s after it fell asleep"_s.arg(store.triedAt.size()).arg((store.triedAt.constLast() - asleep) / 1000)));
    const qsizetype tries = store.triedAt.size();
    test.edge.run(60'000);
    QCOMPARE(store.triedAt.size(), tries);                  // And then it is left alone.
    test.keeper.reset();                                    // Before the store.
}

void TestSignIn::whatCannotBePutAwayIsTriedAgainInAWhile_data()
{
    using Outcome = StoreResult::Outcome;
    QTest::addColumn<int>("outcome");
    QTest::addColumn<bool>("hasWritten");
    QTest::newRow("no room") << int(Outcome::NoRoom) << false;
    QTest::newRow("failed") << int(Outcome::Failed) << false;
    QTest::newRow("a file that nobody may read") << int(Outcome::NotNow) << true;
}

/** "Comms Hub tries again later", say the settings. But most of the work was done by then, and all day long that would be gigabytes. */
void TestSignIn::whatCannotBePutAwayIsTriedAgainInAWhile()
{
    QFETCH(int, outcome);
    QFETCH(bool, hasWritten);
    Fixture test;
    SimpleStore store(test.edge);
    test.keeper->keepWith(store);
    test.keeper->close(test.awake(), End::Closed);
    store.putAwayIs = StoreResult::Outcome(outcome);
    store.hasWritten = hasWritten;
    test.edge.run(3'605'000);
    QCOMPARE_GE(store.triedAt.size(), 5);
    QCOMPARE_LE(store.triedAt.size(), 6);
    store.putAwayIs = StoreResult::Outcome::Done;
    store.hasWritten = false;
    test.edge.run(610'000);
    QVERIFY(store.isAway);
    const qsizetype tries = store.triedAt.size();
    // One that is too large waits for the end of the program.
    store.putAwayIs = StoreResult::Outcome::TooLarge;
    test.keeper->close(test.awake(), End::Closed);
    test.edge.run(3'605'000);
    QCOMPARE(store.triedAt.size(), tries + 1);
    test.keeper.reset();                                    // Before the store.
}

/** What has come out of the file by then lies there, and anybody can read it. */
void TestSignIn::whatDidNotComeBackIsClearedAway()
{
    Fixture test;
    SimpleStore store(test.edge);
    test.keeper->keepWith(store);
    test.keeper->close(test.awake(), End::Closed);
    test.edge.run(610'000);
    QVERIFY(store.isAway);
    store.getBackIs = StoreResult::Outcome::Failed;
    test.open();
    test.edge.run(1'000);
    QCOMPARE(test.edge.log.last(), u"failed"_s);
    const qsizetype tries = store.triedAt.size();
    test.edge.run(610'000);
    QCOMPARE(store.triedAt.size(), tries + 1);
    test.keeper.reset();                                    // Before the store.
}

/** Our cookie was there when the page opened. Whether what the profile was made of may go is asked again, and by then it can be another answer. */
void TestSignIn::settlesOnlyWhatIsStillGood()
{
    for (const auto* const what : { "good", "lost", "mute", "asleep" })
    {
        Fixture test;
        SimpleStore store(test.edge);
        test.keeper->keepWith(store);
        test.keeper->close(test.awake(), End::Closed);
        test.edge.run(610'000);
        const int before = store.foundAgain;
        const quint64 id = test.awake();
        QCOMPARE(store.foundAgain, before + 1);             // Going back can be needed once more after this.
        if (what == "lost"_L1) { test.edge.stores[Fixture::Name].isMarked = false; }
        if (what == "mute"_L1) { test.edge.isMute = true; }
        if (what == "asleep"_L1) { test.keeper->close(id, End::Closed); }
        test.edge.run(300'000);
        QVERIFY2(store.settled == (what == "good"_L1 ? 1 : 0), what);
        test.keeper.reset();                                // Before the store.
    }
}

/** Edge has emptied the profile as it opened it, and the file that says where our cookie is was lost. With ours in there the empty one would
 *  look like the right one from then on. */
void TestSignIn::asksForOurCookieIfTheStoreHasSeenIt()
{
    for (const bool hasOurs : { true, false })
    {
        Fixture test;
        SimpleStore store(test.edge);
        store.hasOurs = hasOurs;
        test.keeper->keepWith(store);
        test.open();
        test.edge.run(60'000);
        QCOMPARE(store.wentBack, hasOurs ? 1 : 0);
        QCOMPARE(test.pages.size(), 1U);
        test.keeper.reset();                                // Before the store.
    }
}

void TestSignIn::holdsInTheseCasesToo()
{
    QFETCH(std::vector<play::Step>, steps);
    QTemporaryDir folder;
    const auto fault = play::run(steps, folder.filePath(u"marks"_s));
    QVERIFY2(!fault, fault ? qPrintable(fault->rule + u", "_s + fault->details) : "");
}

QTEST_GUILESS_MAIN(TestSignIn)
#include "tst_engine_signin.moc"
