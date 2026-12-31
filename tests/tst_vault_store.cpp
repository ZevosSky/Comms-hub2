/**
 * @file tst_vault_store.cpp
 * @brief All the profiles that are encrypted while their apps sleep: who waits for whom, and what is left at the end. What happens to the files
 *        of a single one is in tst_vault_sealed.cpp.
 */
#include "InTheWay.h"
#include "vault/SealedProfiles.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <atomic>
#include <cstring>
#include <memory>
#include <optional>
#include <thread>

using namespace hub;
using namespace Qt::StringLiterals;
using Outcome = StoreResult::Outcome;
using Step = SealedProfile::Step;
using Task = ProfileStore::Task;

namespace
{

const QString Mail = u"app-mail"_s;
const QString Chat = u"app-chat"_s;
const QString Work = u"id.0123456789abcdef0123456789abcdef0123456789abcdef01"_s;

bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

MasterKeys someKeys()
{
    MasterKeys keys(1);
    keys[0].id = 1;
    std::memset(keys[0].key.data(), 5, SecretKey::Bytes);
    return keys;
}

} // namespace

class tst_vault_store : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void putsAwayAndGetsBack();
    void knowsWhatIsInTheClear();
    void nobodyWaitsForAnother();
    void stopsForWhoeverWantsIt();
    void cleansUpAfterTheLastRun();
    void withoutAKeyNothingIsLost();
    void aSlowOneIsPutAwayAtTheEnd();
    void whilePausedNoneIsPutAway();
    void whatCannotBePutAwayIsSaid();
    void whatWasLeftIsForgottenOnceItIsDone();
    void soIsWhatTheStartHasDeleted();
    void whoeverIsStillHeldChangesNothing();
    void theEndDoesNotWriteItAgainAndAgain();
    void aDamagedOneIsKept();
    void whatIsForgottenStaysAway();
    void whatIsForgottenIsGoneAtTheEnd();
    void onlyWhatIsForgottenGoes();
    void goesBackOnce();
    void anotherFolderThanExpected();
    void aFolderOfTheSameNameIsAnotherOne();
    void whatIsElsewhereIsNotForgottenByAStart();
    void theEndFindsWhatWasBeingEncrypted();
    void theEndCanBeStopped();
    void theEndWaitsForTheBrowser();
    void asksForNoMoreThanItReads();
    void whoeverHasItIsSaid();
    void theEndLeavesWordOfWhatItLeaves();
    void theWordIsThereBeforeAnythingElse();
    void whatWasOnItsWayDoesNotMoveAside();
    void whatItWasMadeOfGoesAsWell();
    void goesOnWhereItCouldNotGoBack();
    void looksOnceForOurCookie();
    void givesAllBack();
    void givesAllBackOrNone();
    void whatCannotBeSeenIsNotGone_data();
    void whatCannotBeSeenIsNotGone();
    void needsRoomForAll();
    void goesOnWhereSomebodyHasEnded();
    void waitsForAnEdgeThatIsEnding();

private:
    QString folderOf(const QString& name) const { return m_folder->filePath(u"profiles/WV2Profile_"_s + name); }
    QString cookiesOf(const QString& name) const { return folderOf(name) + u"/Network/Cookies"_s; }
    QString dataOf(const QString& name) const { return folderOf(name) + u"/Cache/data"_s; }
    QString beside(const QString& name) const { return m_folder->filePath(u"vault/"_s + name); }
    QStringList inTheVault() const { return QDir(m_folder->filePath(u"vault"_s)).entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name); }
    bool lay(const QString& name, qsizetype bytes = 5'000) const
    {
        return write(cookiesOf(name), "cookies of " + name.toUtf8()) && write(cookiesOf(name) + u"-journal"_s, QByteArray(MarkHost.data(), MarkHost.size()))
            && write(dataOf(name), QByteArray(bytes, 'x'));
    }
    /** The browser has made its cookies anew. */
    bool empty(const QString& name) const { return QFile::remove(cookiesOf(name) + u"-journal"_s) && write(cookiesOf(name), "broken"); }
    std::unique_ptr<SealedProfiles> store(MasterKeys keys = someKeys()) const
    {
        return std::make_unique<SealedProfiles>(places(), std::move(keys));
    }
    /** And waits for the answer. */
    static Outcome run(SealedProfiles& store, Task task, const QString& name)
    {
        std::optional<Outcome> outcome;
        store.run(task, name, [&](const StoreResult& result) { outcome = result.outcome; });
        if (outcome) { qFatal("an answer from inside the call"); }
        if (!QTest::qWaitFor([&] { return outcome.has_value(); }, 20'000)) { qFatal("no answer"); }
        return *outcome;
    }
    static SealedProfiles::Given giveBack(SealedProfiles& store)
    {
        std::optional<SealedProfiles::Given> given;
        store.giveBack([&](const SealedProfiles::Given& result) { given = result; });
        if (given) { qFatal("an answer from inside the call"); }
        if (!QTest::qWaitFor([&] { return given.has_value(); }, 20'000)) { qFatal("no answer"); }
        return *given;
    }
    SealedProfiles::Places places() const { return { m_folder->filePath(u"profiles"_s), u"WV2Profile_"_s, m_folder->filePath(u"vault"_s) }; }
    static bool end(SealedProfiles& store, std::chrono::milliseconds within = std::chrono::seconds(20))
    {
        bool isDone = false;
        store.end(within, [&] { isDone = true; });
        return !isDone && QTest::qWaitFor([&] { return isDone; }, 25'000);
    }

    std::unique_ptr<QTemporaryDir> m_folder;
};

void tst_vault_store::init()
{
    m_folder = std::make_unique<QTemporaryDir>();
    QVERIFY(m_folder->isValid() && QDir().mkpath(m_folder->filePath(u"vault"_s)) && QDir().mkpath(m_folder->filePath(u"profiles"_s)));
}

void tst_vault_store::putsAwayAndGetsBack()
{
    QVERIFY(lay(Mail));
    const auto all = store();
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QVERIFY(!QFileInfo::exists(folderOf(Mail)));
    QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done); // There is nothing to do.
    QCOMPARE(run(*all, Task::PutAway, Chat), Outcome::Done);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    QVERIFY(all->canGoBack(Mail));
    QCOMPARE(run(*all, Task::Settle, Mail), Outcome::Done);
    QVERIFY(!all->canGoBack(Mail));
    QCOMPARE(inTheVault(), QStringList());
    QCOMPARE(run(*all, Task::GetBack, Chat), Outcome::Done); // The browser makes it.
    QVERIFY(!QFileInfo::exists(folderOf(Chat)));
}

void tst_vault_store::knowsWhatIsInTheClear()
{
    // Whatever else lies in these folders is not ours: the profile that every WebView2 has, and one of a name that no app can have.
    QVERIFY(lay(Mail) && lay(Chat) && lay(Work) && lay(u"Strange One"_s));
    QVERIFY(write(m_folder->filePath(u"profiles/Default/Network/Cookies"_s), "?"));
    QVERIFY(write(m_folder->filePath(u"vault/vault.json"_s), "{}"));
    QVERIFY(write(m_folder->filePath(u"vault/notes.sealed"_s), "?"));
    const auto all = store();
    QCOMPARE(all->inTheClear(), QStringList({ Chat, Mail, Work }));
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(all->inTheClear(), QStringList({ Chat, Work }));
    QVERIFY(end(*all));
    QCOMPARE(inTheVault(), QStringList({ Chat + u".sealed"_s, Mail + u".sealed"_s, Work + u".sealed"_s, u"notes.sealed"_s, u"vault.json"_s }));
    QCOMPARE(QDir(m_folder->filePath(u"profiles"_s)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name),
             QStringList({ u"Default"_s, u"WV2Profile_Strange One"_s }));
}

void tst_vault_store::nobodyWaitsForAnother()
{
    // One is being put away and takes for ever, another one has its turn after it, and a third one is woken.
    QVERIFY(lay(Mail) && lay(Chat) && lay(Work));
    QCOMPARE(run(*store(), Task::PutAway, Work), Outcome::Done);
    QSemaphore begun;
    QSemaphore mayGoOn;
    const auto all = store();
    all->reached = [&](Step step)
    {
        if (step != Step::Taken) { return; }
        begun.release();
        mayGoOn.acquire();
    };
    std::vector<Outcome> answers;
    const auto note = [&](const StoreResult& result) { answers.push_back(result.outcome); };
    all->run(Task::PutAway, Mail, note);
    all->run(Task::PutAway, Chat, note);
    QTRY_VERIFY(begun.available() > 0);
    QCOMPARE(run(*all, Task::GetBack, Work), Outcome::Done);
    QCOMPARE(answers.size(), 0U);
    QVERIFY(QFileInfo::exists(cookiesOf(Chat)));
    mayGoOn.release(2);
    QTRY_COMPARE(answers.size(), 2U);
    QCOMPARE(answers, std::vector<Outcome>(2, Outcome::Done));
}

void tst_vault_store::stopsForWhoeverWantsIt()
{
    QVERIFY(lay(Mail) && lay(Chat));
    QSemaphore begun;
    QSemaphore mayGoOn;
    const auto all = store();
    all->reached = [&](Step step)
    {
        if (step != Step::Taken) { return; }
        begun.release();
        mayGoOn.acquire();
    };
    std::map<QString, Outcome> answers;
    for (const QString& name : { Mail, Chat }) { all->run(Task::PutAway, name, [&, name](const StoreResult& result) { answers[name] = result.outcome; }); }
    QTRY_VERIFY(begun.available() > 0);
    // The second one has not begun, and hears of it at once.
    all->stop(Chat);
    QCOMPARE(answers.size(), 0U);                           // But not from inside the call.
    QTRY_COMPARE(answers.size(), 1U);
    QCOMPARE(answers.at(Chat), Outcome::Stopped);
    all->stop(Mail);
    mayGoOn.release(10);
    QTRY_COMPARE(answers.size(), 2U);
    QCOMPARE(answers.at(Mail), Outcome::Stopped);
    for (const QString& name : { Mail, Chat })
    {
        QCOMPARE(run(*all, Task::GetBack, name), Outcome::Done);
        QCOMPARE(read(cookiesOf(name)), "cookies of " + name.toUtf8());
    }
    QCOMPARE(inTheVault(), QStringList());
    // It counts for that time only.
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QVERIFY(QFileInfo::exists(beside(Mail) + u".sealed"_s));
}

void tst_vault_store::cleansUpAfterTheLastRun()
{
    // It ended while it put one away, and while it got another one back.
    QVERIFY(lay(Mail) && lay(Chat) && lay(Work));
    QVERIFY(QDir().rename(folderOf(Mail), beside(Mail) + u".rest"_s) && write(beside(Mail) + u".new"_s, "half"));
    QCOMPARE(run(*store(), Task::PutAway, Chat), Outcome::Done);
    QVERIFY(write(beside(Chat) + u".coming/Network/Cookies"_s, "half"));
    const auto all = store();
    QCOMPARE(all->inTheClear(), QStringList({ Chat, Mail, Work })); // Of the first one only what never got its place.
    all->tidy();
    QTRY_COMPARE(inTheVault(), QStringList { Chat + u".sealed"_s });
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    // Whoever is quicker than that does not need it.
    QVERIFY(QDir().rename(folderOf(Mail), beside(Mail) + u".rest"_s));
    const auto next = store();
    QCOMPARE(run(*next, Task::GetBack, Mail), Outcome::Done);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
}

void tst_vault_store::withoutAKeyNothingIsLost()
{
    QVERIFY(lay(Mail) && lay(Chat) && lay(Work));
    QCOMPARE(run(*store(), Task::PutAway, Chat), Outcome::Done);
    QVERIFY(QDir().rename(folderOf(Mail), beside(Mail) + u".rest"_s));
    const auto all = store({});
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::NoKey);
    QCOMPARE(run(*all, Task::GetBack, Chat), Outcome::NoKey);
    run(*all, Task::PutAway, Chat);                         // There is nothing to put away, and that says nothing about the other.
    QCOMPARE(all->state().unreadable, QStringList { Chat });
    QVERIFY(QFileInfo::exists(beside(Chat) + u".sealed"_s));
    QVERIFY(end(*all));
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    QCOMPARE(read(cookiesOf(Work)), "cookies of " + Work.toUtf8());
}

void tst_vault_store::aSlowOneIsPutAwayAtTheEnd()
{
    QVERIFY(lay(Mail) && write(beside(Mail) + u".slow"_s, "2400"));
    const auto all = store();
    QSignalSpy changed(all.get(), &SealedProfiles::changed);
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::TooLarge);
    QVERIFY(QFileInfo::exists(cookiesOf(Mail)));
    QCOMPARE(changed.size(), 1);
    QCOMPARE(all->state().onlyAtEnd, QStringList { Mail });
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::TooLarge);
    QCOMPARE(changed.size(), 1);
    QVERIFY(end(*all));
    QVERIFY(!QFileInfo::exists(folderOf(Mail)));
    QVERIFY(QFileInfo::exists(beside(Mail) + u".sealed"_s));
}

/** A version that may have to give way to an older one. */
void tst_vault_store::whilePausedNoneIsPutAway()
{
    QVERIFY(lay(Mail) && lay(Chat));
    QCOMPARE(run(*store(), Task::PutAway, Mail), Outcome::Done);
    const auto all = store();
    all->pause(true);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    for (const QString& name : { Mail, Chat }) { QCOMPARE(run(*all, Task::PutAway, name), Outcome::NotNow); } // So it is asked again.
    QCOMPARE(run(*all, Task::PutAway, Work), Outcome::Done); // Of that one there is nothing.
    QCOMPARE(all->state().inUse, QStringList());            // Nobody is to blame for that.
    all->pause(false);
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    all->pause(true);
    QVERIFY(end(*all));
    QCOMPARE(read(cookiesOf(Chat)), "cookies of app-chat");
    QCOMPARE(inTheVault(), QStringList({ Mail + u".sealed"_s, u"not-encrypted"_s }));
    QCOMPARE(SealedProfiles::leftAtEnd(places()).names, QStringList { Chat }); // The next start has to say so.
}

/** It stays in the clear, and that must not go unsaid. */
void tst_vault_store::whatCannotBePutAwayIsSaid()
{
    QVERIFY(lay(Mail));
    // Edge has it in another folder than we think.
    const auto all = store();
    QSignalSpy changed(all.get(), &SealedProfiles::changed);
    all->found(Mail, u"C:\\somewhere\\Profile 7"_s);
    all->found(Mail, u"C:\\somewhere\\Profile 7"_s);
    QCOMPARE(all->state().elsewhere, QStringList { Mail });
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Failed);
    QCOMPARE(all->state().failed, QStringList());           // That would promise another try.
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Failed);
    QCOMPARE(changed.size(), 1);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
}

/** Whatever it was at the end, it says nothing about today once it has worked. */
void tst_vault_store::whatWasLeftIsForgottenOnceItIsDone()
{
    QVERIFY(lay(Mail) && lay(Chat));
    const auto all = store();
    QSignalSpy changed(all.get(), &SealedProfiles::changed);
    all->remember({ .names = { Mail, Chat }, .elsewhere = { Work } });
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(all->state().leftAtEnd, QStringList { Chat });
    QCOMPARE(all->state().elsewhere, QStringList { Work });
    QCOMPARE(changed.size(), 1);
    QCOMPARE(run(*all, Task::GetBack, Chat), Outcome::Done); // It is still in the clear.
    QCOMPARE(all->state().leftAtEnd, QStringList { Chat });
    QCOMPARE(run(*all, Task::Forget, Chat), Outcome::Done);
    QCOMPARE(all->state().leftAtEnd, QStringList());
    // The browser keeps it here again.
    all->found(Work, folderOf(Work));
    QCOMPARE(all->state().elsewhere, QStringList());
    QCOMPARE(changed.size(), 3);
}

/** Somebody had a file of the rest open at "Quit". After the start there is nothing left to do, and still ProfileKeeper has to come back to it. */
void tst_vault_store::soIsWhatTheStartHasDeleted()
{
    QVERIFY(lay(Mail) && lay(Chat));
    QCOMPARE(run(*store(), Task::PutAway, Mail), Outcome::Done);
    QVERIFY(write(beside(Mail) + u".rest/Local Storage/leveldb/000003.log"_s, "a token"));
    QVERIFY(write(m_folder->filePath(u"vault/not-encrypted"_s), Mail.toUtf8() + '\n' + Chat.toUtf8() + '\n'));
    const SealedProfiles::LeftBehind left = SealedProfiles::leftAtEnd(places());
    QCOMPARE(left.names, QStringList({ Mail, Chat }));
    const auto all = store();
    all->tidy();
    all->remember(left);
    QTRY_COMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
    QCOMPARE(all->inTheClear(), QStringList({ Chat, Mail }));
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(all->state().leftAtEnd, QStringList { Chat });
    QCOMPARE(all->inTheClear(), QStringList { Chat });
    // And one of which there is nothing at all any more.
    all->remember({ .names = { Work }, .elsewhere = {} });
    QCOMPARE(all->inTheClear(), QStringList({ Chat, Work }));
    QCOMPARE(run(*all, Task::PutAway, Work), Outcome::Done);
    QCOMPARE(all->state().leftAtEnd, QStringList());
}

/** What the settings show may not jump about every ten seconds. */
void tst_vault_store::whoeverIsStillHeldChangesNothing()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(Mail) && lay(Chat));
    const auto all = store();
    QSignalSpy changed(all.get(), &SealedProfiles::changed);
    for (int round = 0; round < 3; ++round)
    {
        for (const QString& name : { Mail, Chat })
        {
            const InTheWay somebody(dataOf(name));
            QCOMPARE(run(*all, Task::PutAway, name), Outcome::NotNow);
        }
        QCOMPARE(all->state().inUse, QStringList({ Mail, Chat }));
        QCOMPARE(changed.size(), 2);
    }
}

/** Such a try writes all of the profile, and "Quit" has time for hundreds of them. */
void tst_vault_store::theEndDoesNotWriteItAgainAndAgain()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(Mail));
    const auto all = std::make_unique<SealedProfiles>(places(), someKeys(), SealedProfiles::Times { .giveUpAfterMs = 1'500 });
    std::atomic<int> written = 0;
    std::optional<InTheWay> somebody;
    all->reached = [&](Step step)
    {
        if (step == Step::Taken) { somebody.reset(); }      // A virus scanner that looks into every new file.
        if (step != Step::Compared) { return; }
        ++written;
        somebody.emplace(beside(Mail) + u".new"_s);
    };
    QVERIFY(end(*all));
    QVERIFY(somebody && somebody->isThere());
    QCOMPARE(written, 1);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    QCOMPARE(SealedProfiles::leftAtEnd(places()).names, QStringList { Mail });
}

void tst_vault_store::aDamagedOneIsKept()
{
    QVERIFY(lay(Mail));
    QCOMPARE(run(*store(), Task::PutAway, Mail), Outcome::Done);
    const QByteArray good = read(beside(Mail) + u".sealed"_s);
    QByteArray bad = good;
    bad[bad.size() / 2] = char(bad[bad.size() / 2] ^ 1);
    QVERIFY(write(beside(Mail) + u".sealed"_s, bad));
    const auto all = store();
    QSignalSpy changed(all.get(), &SealedProfiles::changed);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Damaged);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Damaged); // Nothing happens to it by itself.
    QCOMPARE(all->state().unreadable, QStringList { Mail });
    QCOMPARE(changed.size(), 1);
    QCOMPARE(read(beside(Mail) + u".sealed"_s), bad);
    QVERIFY(all->setAside(Mail));
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    QVERIFY(!QFileInfo::exists(folderOf(Mail)));
    QCOMPARE(read(beside(Mail) + u".damaged"_s), bad);
    QCOMPARE(SealedProfiles::damaged(places()), QStringList { Mail });
    QCOMPARE(all->state().unreadable, QStringList());
    QCOMPARE(changed.size(), 2);
}

void tst_vault_store::whatIsForgottenStaysAway()
{
    QVERIFY(lay(Mail) && lay(Chat));
    const auto all = store();
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(run(*all, Task::Forget, Mail), Outcome::Done);
    QCOMPARE(inTheVault(), QStringList());
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    QVERIFY(!QFileInfo::exists(folderOf(Mail)));
    QCOMPARE(run(*all, Task::Forget, Chat), Outcome::Done);
    QVERIFY(QFileInfo::exists(cookiesOf(Chat)));            // The folder is the browser's as long as that runs.
}

/** An app that stays has an empty profile after that, and a browser may not have deleted all of the others. */
void tst_vault_store::whatIsForgottenIsGoneAtTheEnd()
{
    QVERIFY(lay(Mail) && lay(Chat));
    QVERIFY(QFile::remove(cookiesOf(Chat)));                // The browser has got as far as this.
    const auto all = std::make_unique<SealedProfiles>(places(), someKeys(), SealedProfiles::Times { .giveUpAfterMs = 500 });
    for (const QString& name : { Mail, Chat }) { QCOMPARE(run(*all, Task::Forget, name), Outcome::Done); }
    QVERIFY(end(*all));
    QVERIFY(!QFileInfo::exists(folderOf(Mail)) && !QFileInfo::exists(folderOf(Chat)));
    QCOMPARE(inTheVault(), QStringList());

    // Whatever somebody else holds is still there, and that is said.
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(Chat));
    QCOMPARE(run(*all, Task::Forget, Chat), Outcome::Done);
    {
        const InTheWay somebody(dataOf(Chat));
        QVERIFY(somebody.isThere());
        QVERIFY(end(*all));
    }
    QVERIFY(!QFileInfo::exists(cookiesOf(Chat)) && QFileInfo::exists(dataOf(Chat)));
    QCOMPARE(SealedProfiles::leftAtEnd(places()).names, QStringList { Chat });
}

void tst_vault_store::onlyWhatIsForgottenGoes()
{
    // A page has had it since.
    QVERIFY(lay(Mail));
    auto all = store();
    QCOMPARE(run(*all, Task::Forget, Mail), Outcome::Done);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    QVERIFY(end(*all));
    QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });

    // Forgetting it once more did not work. Then a page may get it without asking for it first.
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    all = store();
    QCOMPARE(run(*all, Task::Forget, Mail), Outcome::Done);
    QVERIFY(write(beside(Mail) + u".rest/Cache/data"_s, "x"));
    {
        const InTheWay somebody(beside(Mail) + u".rest/Cache/data"_s);
        QVERIFY(somebody.isThere());
        QVERIFY(run(*all, Task::Forget, Mail) != Outcome::Done);
    }
    QVERIFY(lay(Mail));
    QVERIFY(end(*all));
    QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
    QCOMPARE(run(*store(), Task::GetBack, Mail), Outcome::Done);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
}

void tst_vault_store::goesBackOnce()
{
    QVERIFY(lay(Mail));
    const auto all = store();
    QCOMPARE(run(*all, Task::GoBack, Mail), Outcome::Failed); // There is nothing yet.
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    QCOMPARE(run(*all, Task::GoBack, Mail), Outcome::Failed); // It is as good as the one before.
    QVERIFY(empty(Mail));
    QCOMPARE(run(*all, Task::GoBack, Mail), Outcome::Done);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    QCOMPARE(run(*all, Task::GoBack, Mail), Outcome::Failed);
}

void tst_vault_store::anotherFolderThanExpected()
{
    QVERIFY(lay(Mail) && lay(Chat));
    const auto all = store();
    all->found(Mail, QDir::toNativeSeparators(folderOf(Mail)));
    all->found(Chat, m_folder->filePath(u"profiles/Profile 7"_s));
    all->found(Work, m_folder->filePath(u"profiles/Profile 8"_s)); // Of that one we have nothing.
    QCOMPARE(run(*all, Task::PutAway, Chat), Outcome::Failed);
    QVERIFY(end(*all));
    const SealedProfiles::LeftBehind left = SealedProfiles::leftAtEnd(places()); // Nobody can say that they are encrypted.
    QCOMPARE(QSet<QString>(left.elsewhere.cbegin(), left.elsewhere.cend()), QSet<QString>({ Chat, Work }));
    QCOMPARE(left.names, QStringList());
    QCOMPARE(inTheVault(), QStringList({ Mail + u".sealed"_s, u"not-encrypted"_s }));
    QVERIFY(QFileInfo::exists(cookiesOf(Chat)));

    // The next runs do not open these apps, so nobody asks the browser again. One of them had no time at the end.
    for (const bool isStopped : { false, true })
    {
        const auto next = store();
        next->remember({ .names = {}, .elsewhere = { Work } });
        if (isStopped) { next->stopEnd(); }
        QVERIFY(end(*next));
        QCOMPARE(SealedProfiles::leftAtEnd(places()).elsewhere, QStringList { Work });
    }
    // Until the user wants it gone.
    const auto last = store();
    last->remember({ .names = {}, .elsewhere = { Work } });
    QCOMPARE(run(*last, Task::Forget, Work), Outcome::Done);
    QCOMPARE(last->state().elsewhere, QStringList());
    last->found(Work, m_folder->filePath(u"profiles/Profile 8"_s)); // The page that deletes it.
    QCOMPARE(last->state().elsewhere, QStringList());
    QVERIFY(end(*last));
    QCOMPARE(SealedProfiles::leftAtEnd(places()).elsewhere, QStringList());
}

/** As if an administrator had moved the folder of every browser. */
void tst_vault_store::aFolderOfTheSameNameIsAnotherOne()
{
    const QString other = m_folder->filePath(u"moved/WV2Profile_"_s);
    for (const bool isAlsoHere : { true, false })
    {
        QVERIFY((!isAlsoHere || lay(Mail)) && write(other + Mail + u"/Network/Cookies"_s, "a token"));
        const auto all = store();
        all->found(Mail, QDir::toNativeSeparators(other + Mail));
        QCOMPARE(all->state().elsewhere, QStringList { Mail });
        QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Failed);
        QVERIFY(end(*all));
        QCOMPARE(SealedProfiles::leftAtEnd(places()).elsewhere, QStringList { Mail });
        QVERIFY(!isAlsoHere || QDir(folderOf(Mail)).removeRecursively());
    }
    // The same one, by another way.
    QVERIFY(lay(Chat));
    const auto all = store();
    all->found(Chat, m_folder->filePath(u"vault/../profiles/WV2Profile_"_s + Chat));
#ifndef Q_OS_WIN
    QVERIFY(QFile::link(m_folder->filePath(u"profiles"_s), m_folder->filePath(u"way"_s)));
    all->found(Chat, m_folder->filePath(u"way/WV2Profile_"_s + Chat));
#endif
    all->found(Work, folderOf(Work));                       // The browser has not made it yet.
    QCOMPARE(all->state().elsewhere, QStringList());
}

/** Not every run gets as far as its end. */
void tst_vault_store::whatIsElsewhereIsNotForgottenByAStart()
{
    QVERIFY(lay(Mail));
    QVERIFY(write(m_folder->filePath(u"vault/not-encrypted"_s), Mail.toUtf8() + "\napp-chat elsewhere\n"));
    QCOMPARE(SealedProfiles::leftAtEnd(places()).names, QStringList { Mail });
    for (int start = 0; start < 2; ++start)
    {
        const SealedProfiles::LeftBehind left = SealedProfiles::leftAtEnd(places());
        QCOMPARE(left.names, QStringList());
        QCOMPARE(left.elsewhere, QStringList { Chat });
    }
    // The browser has it here again.
    const auto all = store();
    all->remember(SealedProfiles::leftAtEnd(places()));
    all->found(Chat, folderOf(Chat));
    QVERIFY(end(*all));
    QCOMPARE(SealedProfiles::leftAtEnd(places()).elsewhere, QStringList());
    QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
}

/** The run before was ended by force right after the profile had got out of the way. This one is over before it has tidied up. */
void tst_vault_store::theEndFindsWhatWasBeingEncrypted()
{
    // Many times: it may be tidying up at the very moment when the end looks what there is.
    for (int round = 0; round < 200; ++round)
    {
        for (const QString& name : inTheVault()) { QVERIFY(QFile::remove(beside(name))); }
        QVERIFY(lay(Mail) && lay(Chat));
        QVERIFY(QDir().rename(folderOf(Mail), beside(u"app-mail.rest"_s)));
        const auto all = store();
        all->tidy();
        if (round % 2 == 1) { std::this_thread::sleep_for(std::chrono::microseconds(round)); }
        QVERIFY(end(*all));
        if (round == 0) { QTest::qWait(100); }
        QCOMPARE(inTheVault(), (QStringList { u"app-chat.sealed"_s, u"app-mail.sealed"_s }));
        QVERIFY(QDir(m_folder->filePath(u"profiles"_s)).isEmpty());
    }
}

void tst_vault_store::theEndCanBeStopped()
{
    QVERIFY(lay(Mail, 100) && lay(Chat, 2'000'000) && lay(Work, 3'000'000));
    QSemaphore begun;
    QSemaphore mayGoOn;
    const auto all = store();
    all->reached = [&](Step step)
    {
        if (step != Step::Taken) { return; }
        begun.release();
        mayGoOn.acquire();
    };
    bool isDone = false;
    all->end(std::chrono::minutes(10), [&] { isDone = true; });
    mayGoOn.release();                                      // The smallest comes first, and gets through.
    QTRY_COMPARE(begun.available(), 2);
    all->stopEnd();
    mayGoOn.release(10);
    QTRY_VERIFY(isDone);
    QVERIFY(QFileInfo::exists(beside(Mail) + u".sealed"_s));
    for (const QString& name : { Chat, Work }) { QCOMPARE(read(cookiesOf(name)), "cookies of " + name.toUtf8()); }
    QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
}

void tst_vault_store::theEndWaitsForTheBrowser()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(Mail) && lay(Chat));
    std::optional<InTheWay> browser(std::in_place, cookiesOf(Mail));
    QVERIFY(browser->isThere());
    browser->letGoAfter(std::chrono::milliseconds(700));
    QVERIFY(end(*store()));
    QCOMPARE(inTheVault(), QStringList({ Chat + u".sealed"_s, Mail + u".sealed"_s }));

    // And not for ever.
    const auto next = store();
    QCOMPARE(run(*next, Task::GetBack, Chat), Outcome::Done);
    QCOMPARE(run(*next, Task::GetBack, Mail), Outcome::Done);
    browser.emplace(cookiesOf(Mail));
    QVERIFY(browser->isThere());
    QCOMPARE(run(*next, Task::PutAway, Mail), Outcome::NotNow);
    QElapsedTimer timer;
    timer.start();
    QVERIFY(end(*next, std::chrono::milliseconds(1'500)));
    QCOMPARE_LT(timer.elapsed(), 10'000);
    QVERIFY(QFileInfo::exists(beside(Chat) + u".sealed"_s));
    browser.reset();
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
}

/** Each of these questions can take 40 ms, on a PC on which much is running. */
void tst_vault_store::asksForNoMoreThanItReads()
{
    for (const QString& name : { Mail, Chat, Work })
    {
        QVERIFY(lay(name));
        for (int n = 0; n < 50; ++n) { QVERIFY(write(folderOf(name) + u"/IndexedDB/%1.ldb"_s.arg(n), QByteArray(100, 'x'))); }
    }
    std::atomic<int> asked = 0;
    const auto all = store();
    all->reached = [&](Step step) { asked += step == Step::Asked ? 1 : 0; };
    for (const QString& name : { Mail, Chat }) { QCOMPARE(run(*all, Task::PutAway, name), Outcome::Done); }
    QCOMPARE(asked, 0);
    for (const QString& name : { Mail, Chat }) { QCOMPARE(run(*all, Task::GetBack, name), Outcome::Done); }
    QCOMPARE(run(*all, Task::Settle, Mail), Outcome::Done);
    QVERIFY(end(*all));
    QCOMPARE(inTheVault(), QStringList({ Chat + u".sealed"_s, Mail + u".sealed"_s, Work + u".sealed"_s }));
    for (const QString& name : { Mail, Chat, Work }) { QCOMPARE(run(*all, Task::GetBack, name), Outcome::Done); }
    QVERIFY(empty(Mail));
    QCOMPARE(run(*all, Task::GoBack, Mail), Outcome::Done);
    QCOMPARE(run(*all, Task::Settle, Work), Outcome::Done);
    QCOMPARE(asked, 0);
    // At the next start what one of them was made of is still there, and then its cookies are looked at while a browser could want them.
    const auto next = store();
    next->reached = all->reached;
    QVERIFY(end(*next));
    QCOMPARE(inTheVault(), QStringList({ Chat + u".sealed"_s, Mail + u".failed"_s, Mail + u".sealed"_s, Work + u".sealed"_s }));
    QCOMPARE(asked, 1);
}

/** While its app sleeps, and the settings name it. */
void tst_vault_store::whoeverHasItIsSaid()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(Mail));
    const auto all = store();
    QSignalSpy changed(all.get(), &SealedProfiles::changed);
    {
        const InTheWay somebody(dataOf(Mail));
        QVERIFY(somebody.isThere());
        QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::NotNow);
        QCOMPARE(all->state().inUse, QStringList { Mail });
        QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::NotNow);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done); // Its app is awake.
        QCOMPARE(all->state().inUse, QStringList());
        QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::NotNow);
        QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    }
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(all->state().inUse, QStringList());
    QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
}

/** Nobody sees the settings any more when that happens, so the next start has to say it. */
void tst_vault_store::theEndLeavesWordOfWhatItLeaves()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(Mail, 100) && lay(Chat));
    {
        const InTheWay somebody(dataOf(Mail));
        QVERIFY(somebody.isThere());
        const auto all = std::make_unique<SealedProfiles>(places(), someKeys(), SealedProfiles::Times { .giveUpAfterMs = 1'000 });
        QElapsedTimer timer;
        timer.start();
        QVERIFY(end(*all));                                 // The first one is in nobody's way.
        QCOMPARE_LT(timer.elapsed(), 10'000);
        QCOMPARE_GE(timer.elapsed(), 1'000);
        QVERIFY(QFileInfo::exists(beside(Chat) + u".sealed"_s) && !QFileInfo::exists(folderOf(Chat)));
        QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
        QCOMPARE(SealedProfiles::leftAtEnd(places()).names, QStringList { Mail });
        QCOMPARE(SealedProfiles::leftAtEnd(places()).names, QStringList()); // Once.
    }
    QVERIFY(end(*store()));
    QCOMPARE(inTheVault(), QStringList({ Chat + u".sealed"_s, Mail + u".sealed"_s })); // It takes its word back.
    QCOMPARE(SealedProfiles::leftAtEnd(places()).names, QStringList());

    // Where it cannot leave any, the log has to say so.
    QCOMPARE(run(*store(), Task::GetBack, Mail), Outcome::Done);
    QVERIFY(QDir().mkpath(m_folder->filePath(u"vault/not-encrypted/in the way"_s)));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"not-encrypted can't be written"_s));
    QVERIFY(end(*store()));
    QVERIFY(QFileInfo::exists(beside(Mail) + u".sealed"_s) && !QFileInfo::exists(folderOf(Mail)));
}

/** The PC goes off, or somebody ends the program. */
void tst_vault_store::theWordIsThereBeforeAnythingElse()
{
    QVERIFY(lay(Mail, 100) && lay(Chat) && lay(Work));
    const QString word = m_folder->filePath(u"vault/not-encrypted"_s);
    std::atomic<int> without = 0;
    const auto all = store();
    all->reached = [&](Step) { without += QFileInfo::exists(word) ? 0 : 1; };
    QVERIFY(end(*all));
    QCOMPARE(without, 0);
    QVERIFY(!QFileInfo::exists(word));

    // One was done, one is on its way, one has not begun, one was removed, and one is no name of ours.
    for (const QString& name : { Mail, Work }) { QCOMPARE(run(*all, Task::GetBack, name), Outcome::Done); }
    for (const QString& name : { Mail, Work }) { QCOMPARE(run(*all, Task::Settle, name), Outcome::Done); }
    QVERIFY(QDir().rename(folderOf(Mail), beside(Mail) + u".rest"_s));
    QVERIFY(write(word, Mail.toUtf8() + "\napp-chat\napp-gone\n../../app-mail\n" + Work.toUtf8() + '\n'));
    QCOMPARE(SealedProfiles::leftAtEnd(places()).names, QStringList({ Mail, Work }));
    QVERIFY(!QFileInfo::exists(word));
}

/** "Start afresh", after a run that was ended while it put one away and got another one back. Who asks for that says what moves is encrypted. */
void tst_vault_store::whatWasOnItsWayDoesNotMoveAside()
{
    QVERIFY(lay(Mail) && lay(Chat));
    QCOMPARE(run(*store(), Task::PutAway, Chat), Outcome::Done);
    QVERIFY(QDir().rename(folderOf(Mail), beside(Mail) + u".rest"_s));
    QVERIFY(write(beside(Chat) + u".coming/Network/Cookies"_s, "a token"));
    SealedProfiles::tidyNow(places());
    QCOMPARE(inTheVault(), QStringList { Chat + u".sealed"_s });
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
}

/** Somebody, such as a virus scanner, has the cookies open that are to be deleted once they are encrypted. Until then anybody can read them. */
void tst_vault_store::whatItWasMadeOfGoesAsWell()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    const QString there = beside(Mail) + u".rest/Network/Cookies"_s;
    std::optional<InTheWay> somebody;
    const auto open = [&](SealedProfiles& all, int letsGoAfterMs = 0)
    {
        all.reached = [&, letsGoAfterMs](Step step)
        {
            if (step != Step::Sealed) { return; }
            somebody.emplace(there);
            if (letsGoAfterMs > 0) { somebody->letGoAfter(std::chrono::milliseconds(letsGoAfterMs)); }
        };
    };
    const auto isAllGone = [&] { return inTheVault() == QStringList { Mail + u".sealed"_s }; };
    const SealedProfiles::Times hasty { .giveUpAfterMs = 500 };

    // At the end, for a moment, and for as long as that lasts.
    QVERIFY(lay(Mail));
    auto all = std::make_unique<SealedProfiles>(places(), someKeys(), hasty);
    open(*all, 300);
    QVERIFY(end(*all));
    QVERIFY2(isAllGone(), qPrintable(inTheVault().join(u' ')));
    QCOMPARE(run(*store(), Task::GetBack, Mail), Outcome::Done);
    all = std::make_unique<SealedProfiles>(places(), someKeys(), hasty);
    open(*all);
    QVERIFY(end(*all));
    QVERIFY(somebody->isThere());
    QCOMPARE(read(there), "cookies of app-mail");
    QCOMPARE(SealedProfiles::leftAtEnd(places()).names, QStringList { Mail });
    QCOMPARE(store()->inTheClear(), QStringList { Mail });  // For ProfileKeeper, which has it put away again.
    somebody.reset();
    QVERIFY(end(*store()));                                 // Whoever ends next deletes them.
    QVERIFY2(isAllGone(), qPrintable(inTheVault().join(u' ')));

    // And while its app sleeps.
    all = store();
    open(*all);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    std::optional<StoreResult> first;
    all->run(Task::PutAway, Mail, [&](const StoreResult& result) { first = result; });
    QTRY_VERIFY_WITH_TIMEOUT(first.has_value(), 20'000);
    QVERIFY(first->outcome == Outcome::Done && first->isRestLeft);
    QCOMPARE(all->state().inUse, QStringList { Mail });
    somebody.reset();
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(all->state().inUse, QStringList());
    QVERIFY2(isAllGone(), qPrintable(inTheVault().join(u' ')));
}

/** It was taken and could not be encrypted, and somebody was in the way when it was to go back. "There is nothing to do" would be wrong. */
void tst_vault_store::goesOnWhereItCouldNotGoBack()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    for (const bool isEnd : { false, true })
    {
        init();
        QVERIFY(lay(Mail));
        const auto all = store();
        std::optional<InTheWay> somebody;
        all->reached = [&](Step step)
        {
            if (step != Step::Written || somebody) { return; }
            somebody.emplace(beside(Mail) + u".rest/Cache/data"_s);
            QFile::remove(beside(Mail) + u".new"_s);
            write(beside(Mail) + u".new"_s, "not what was written");
        };
        QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Failed);
        QVERIFY(somebody && somebody->isThere());
        QCOMPARE(inTheVault(), QStringList { Mail + u".rest"_s });
        QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::NotNow);
        QCOMPARE(all->state().inUse, QStringList { Mail });
        somebody->letGo();
        if (isEnd) { QVERIFY(end(*all)); }
        else { QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done); }
        QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
        QCOMPARE(run(*store(), Task::GetBack, Mail), Outcome::Done);
        QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    }
}

/** Through all of the encrypted file, which can be large. Not in every round while somebody has the profile open. */
void tst_vault_store::looksOnceForOurCookie()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(Mail) && empty(Mail));                      // Ours is not in there.
    const auto all = std::make_unique<SealedProfiles>(places(), someKeys(), SealedProfiles::Times { .giveUpAfterMs = 2'500 });
    std::atomic<int> searched = 0;
    std::atomic<int> rounds = 0;
    all->reached = [&](Step step)
    {
        searched += step == Step::Searched ? 1 : 0;
        rounds += step == Step::PutAside ? 1 : 0;
    };
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    rounds = 0;
    {
        const InTheWay somebody(dataOf(Mail));
        QVERIFY(somebody.isThere());
        QVERIFY(end(*all));
    }
    QCOMPARE_GE(rounds, 3);
    QCOMPARE(searched, 0);
    const auto next = store();                              // At the first try of every run it is needed.
    next->reached = all->reached;
    QVERIFY(end(*next));
    QCOMPARE_LE(searched, 2);
    QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
}

void tst_vault_store::givesAllBack()
{
    QVERIFY(lay(Mail) && lay(Chat) && lay(Work));
    const auto all = store();
    QVERIFY(!SealedProfiles::hasAny(places()));
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(run(*all, Task::PutAway, Work), Outcome::Done);
    QCOMPARE(run(*all, Task::GetBack, Work), Outcome::Done); // Not settled yet.
    QVERIFY(SealedProfiles::hasAny(places()));
    all->pause(true);
    QCOMPARE(giveBack(*all).result.outcome, Outcome::Done);
    for (const QString& name : { Mail, Chat, Work }) { QCOMPARE(read(cookiesOf(name)), "cookies of " + name.toUtf8()); }
    QVERIFY(!SealedProfiles::hasAny(places()));             // So the vault can go.
    QVERIFY(end(*all));
    QVERIFY(!SealedProfiles::hasAny(places()));
}

void tst_vault_store::givesAllBackOrNone()
{
    QVERIFY(lay(Mail) && lay(Chat) && lay(Work));
    {
        const auto all = store();
        QCOMPARE(run(*all, Task::PutAway, Chat), Outcome::Done);
        QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    }
    const QByteArray good = read(beside(Mail) + u".sealed"_s);
    QByteArray bad = good;
    bad[bad.size() / 2] = char(bad[bad.size() / 2] ^ 1);
    QVERIFY(write(beside(Mail) + u".sealed"_s, bad));
    const QByteArray chat = read(beside(Chat) + u".sealed"_s);
    const auto all = store();
    const SealedProfiles::Given given = giveBack(*all);
    QCOMPARE(given.profile, Mail);
    QCOMPARE(given.result.outcome, Outcome::Damaged);
    QVERIFY(!QFileInfo::exists(folderOf(Chat)) && !QFileInfo::exists(folderOf(Mail)));
    QCOMPARE(read(beside(Chat) + u".sealed"_s), chat);
    QCOMPARE(read(cookiesOf(Work)), "cookies of " + Work.toUtf8()); // It was never encrypted.
    QVERIFY(SealedProfiles::hasAny(places()));
    QCOMPARE(run(*all, Task::GetBack, Chat), Outcome::Done); // And all goes on.
    QCOMPARE(read(cookiesOf(Chat)), "cookies of app-chat");
}

void tst_vault_store::whatCannotBeSeenIsNotGone_data()
{
    QTest::addColumn<int>("rights");
    QTest::addColumn<QString>("profile");
    QTest::newRow("the folder can't be read") << int(QFile::WriteOwner | QFile::ExeOwner) << QString();
    QTest::newRow("the files in it can't be looked at") << int(QFile::ReadOwner | QFile::WriteOwner) << Mail;
}

/** Whoever hears that all of them are in the clear again deletes what is encrypted. */
void tst_vault_store::whatCannotBeSeenIsNotGone()
{
#ifdef Q_OS_WIN
    QSKIP("There a folder is not closed that easily.");
#else
    if (::geteuid() == 0) { QSKIP("Root can read everything."); }
    QFETCH(int, rights);
    QFETCH(QString, profile);
    QVERIFY(lay(Mail) && lay(Work));
    QCOMPARE(run(*store(), Task::PutAway, Mail), Outcome::Done);
    QVERIFY(QFile::setPermissions(places().vault, QFile::Permissions(rights)));
    const SealedProfiles::Given given = giveBack(*store());
    QVERIFY(QFile::setPermissions(places().vault, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    QCOMPARE(given.result.outcome, Outcome::Failed);
    QCOMPARE(given.profile, profile);
    QVERIFY(!given.result.why.isEmpty() && !QFileInfo::exists(folderOf(Mail)));
    QCOMPARE(read(cookiesOf(Work)), "cookies of " + Work.toUtf8()); // It was never encrypted.
    QCOMPARE(giveBack(*store()).result.outcome, Outcome::Done);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
#endif
}

void tst_vault_store::needsRoomForAll()
{
    QCOMPARE(SealedProfiles::missingFor(places()), quint64(0));
    // Nothing is encrypted yet, perhaps because the disk is full. That must not keep anybody from turning it off.
    QVERIFY(lay(Chat));
    QCOMPARE(SealedProfiles::neededFor(places()), quint64(0));
    const auto all = store();
    QCOMPARE(run(*all, Task::PutAway, Chat), Outcome::Done);
    QVERIFY(SealedProfiles::neededFor(places()) > SealedProfile::SpareBytes);
#ifdef Q_OS_WIN
    QSKIP("There files with holes are not made that easily.");
#else
    QVERIFY(write(beside(Mail) + u".sealed"_s, "x") && QFile::resize(beside(Mail) + u".sealed"_s, qint64(1) << 43));
    QVERIFY(SealedProfiles::missingFor(places()) > quint64(1) << 43);
    const SealedProfiles::Given given = giveBack(*all);
    QCOMPARE(given.result.outcome, Outcome::NoRoom);
    QCOMPARE(given.result.needed, SealedProfiles::missingFor(places()));
    QVERIFY(given.profile.isEmpty() && !QFileInfo::exists(folderOf(Chat)));
#endif
}

/** One that has just ended holds the profile of the page that was open last for longer than three seconds. */
void tst_vault_store::waitsForAnEdgeThatIsEnding()
{
#ifdef Q_OS_WIN
    QVERIFY(lay(Mail) && lay(Chat));
    {
        const auto all = store();
        for (const QString& name : { Mail, Chat }) { QCOMPARE(run(*all, Task::PutAway, name), Outcome::Done); }
        QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done); // Its app is awake.
    }
    const auto hold = [](const QString& path)
    {
        return CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    };
    // Longer than anybody wants to wait. Nothing has changed. A virus scanner can hold the encrypted one just as well.
    for (const auto& [name, path] : { std::pair(Chat, beside(Chat) + u".sealed"_s), std::pair(Mail, cookiesOf(Mail)) })
    {
        const HANDLE held = hold(path);
        QVERIFY2(held != INVALID_HANDLE_VALUE, qPrintable(path));
        const auto hasty = std::make_unique<SealedProfiles>(places(), someKeys(), SealedProfiles::Times { .edgeTakesMs = 500 });
        const SealedProfiles::Given given = giveBack(*hasty);
        CloseHandle(held);
        QCOMPARE(given.result.outcome, Outcome::NotNow);
        QCOMPARE(given.profile, name);
        QVERIFY(!QFileInfo::exists(folderOf(Chat)));
    }
    const HANDLE file = hold(cookiesOf(Mail));
    QVERIFY(file != INVALID_HANDLE_VALUE);
    constexpr int HeldMs = 5'000;
    QTimer::singleShot(HeldMs, qApp, [&] { CloseHandle(file); });
    QElapsedTimer taken;
    taken.start();
    QCOMPARE(giveBack(*store()).result.outcome, Outcome::Done);
    QVERIFY(taken.elapsed() >= HeldMs - 500);
    for (const QString& name : { Mail, Chat }) { QCOMPARE(read(cookiesOf(name)), "cookies of " + name.toUtf8()); }
#else
    QSKIP("Only there an open file is in anybody's way.");
#endif
}

void tst_vault_store::goesOnWhereSomebodyHasEnded()
{
    QVERIFY(lay(Mail, 3'000'000) && lay(Chat, 3'000'000) && lay(Work, 3'000'000));
    {
        const auto all = store();
        for (const QString& name : { Mail, Chat, Work }) { QCOMPARE(run(*all, Task::PutAway, name), Outcome::Done); }
    }
    for (int n = 0; n < 5; ++n)
    {
        const auto all = store();
        all->giveBack([](const SealedProfiles::Given&) { qFatal("an answer after the end"); });
        QThread::msleep(n);                                 // And no event loop: it goes meanwhile.
    }
    QCOMPARE(giveBack(*store()).result.outcome, Outcome::Done);
    for (const QString& name : { Mail, Chat, Work }) { QCOMPARE(read(cookiesOf(name)), "cookies of " + name.toUtf8()); }
}

QTEST_GUILESS_MAIN(tst_vault_store)
#include "tst_vault_store.moc"
