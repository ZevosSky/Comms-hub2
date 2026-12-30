/**
 * @file tst_vault_store.cpp
 * @brief All the profiles that are encrypted while their apps sleep: who waits for whom, and what is left at the end. What happens to the files
 *        of a single one is in tst_vault_sealed.cpp.
 */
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

/** Somebody who has a profile open, for as long as this lives. */
class Holder
{
public:
#ifdef Q_OS_WIN
    Holder(const QString& folder, const QString&)
        : m_file(CreateFileW(QDir::toNativeSeparators(folder + u"/Cache/data"_s).toStdWString().c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr))
    {
    }
    ~Holder() { CloseHandle(m_file); }
    bool isHolding() const { return m_file != INVALID_HANDLE_VALUE; }

private:
    const HANDLE m_file;
#else
    // Here nobody can be in the way of a renaming. What the profile is renamed to can be, if it cannot be deleted.
    Holder(const QString&, const QString& beside) : m_folder(beside + u".rest/kept"_s)
    {
        m_isHolding = write(m_folder + u"/file"_s, "x") && QFile::setPermissions(m_folder, QFile::ReadOwner | QFile::ExeOwner);
    }
    ~Holder() { QFile::setPermissions(m_folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner); }
    bool isHolding() const { return m_isHolding && ::geteuid() != 0; } // Root can delete everything.

private:
    const QString m_folder;
    bool m_isHolding = false;
#endif
    Q_DISABLE_COPY_MOVE(Holder)
};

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
    void aDamagedOneIsKept();
    void whatIsForgottenStaysAway();
    void goesBackOnce();
    void anotherFolderThanExpected();
    void theEndFindsWhatWasBeingEncrypted();
    void theEndCanBeStopped();
    void theEndWaitsForTheBrowser();
    void asksForNoMoreThanItReads();
    void whoeverHasItIsSaid();
    void theEndLeavesWordOfWhatItLeaves();
    void theWordIsThereBeforeAnythingElse();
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
    QString beside(const QString& name) const { return m_folder->filePath(u"vault/"_s + name); }
    QStringList inTheVault() const { return QDir(m_folder->filePath(u"vault"_s)).entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name); }
    bool lay(const QString& name, qsizetype bytes = 5'000) const
    {
        return write(cookiesOf(name), "cookies of " + name.toUtf8()) && write(folderOf(name) + u"/Cache/data"_s, QByteArray(bytes, 'x'));
    }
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
    QCOMPARE(all->inTheClear(), QStringList({ Mail, Work }));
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
    QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
}

/** It stays in the clear, and that must not go unsaid. */
void tst_vault_store::whatCannotBePutAwayIsSaid()
{
    QVERIFY(lay(Mail));
    // Edge has it in another folder than we think.
    const auto all = store();
    QSignalSpy changed(all.get(), &SealedProfiles::changed);
    all->found(Mail, u"C:\\somewhere\\Profile 7"_s);
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Failed);
    QCOMPARE(all->state().failed, QStringList { Mail });
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Failed);
    QCOMPARE(changed.size(), 1);
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
    // Once it is gone there is nothing to say any more.
    QCOMPARE(run(*all, Task::Forget, Mail), Outcome::Done);
    QCOMPARE(all->state().failed, QStringList());
    QCOMPARE(changed.size(), 2);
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
    // The folder of the other one is the browser's, which deletes it when it ends. Nobody is in its way.
    QCOMPARE(run(*all, Task::Forget, Chat), Outcome::Done);
    QVERIFY(end(*all));
    QVERIFY(QFileInfo::exists(cookiesOf(Chat)));
    QCOMPARE(inTheVault(), QStringList());
}

void tst_vault_store::goesBackOnce()
{
    QVERIFY(lay(Mail));
    const auto all = store();
    QCOMPARE(run(*all, Task::GoBack, Mail), Outcome::Failed); // There is nothing yet.
    QCOMPARE(run(*all, Task::PutAway, Mail), Outcome::Done);
    QCOMPARE(run(*all, Task::GetBack, Mail), Outcome::Done);
    QVERIFY(write(cookiesOf(Mail), "broken"));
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
    QCOMPARE(run(*all, Task::PutAway, Chat), Outcome::Failed);
    QVERIFY(end(*all));
    QCOMPARE(inTheVault(), QStringList { Mail + u".sealed"_s });
    QVERIFY(QFileInfo::exists(cookiesOf(Chat)));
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
#ifndef Q_OS_WIN
    QSKIP("Here nobody can keep a file from anybody");
#else
    QVERIFY(lay(Mail) && lay(Chat));
    QFile held(cookiesOf(Mail));
    QVERIFY(held.open(QIODevice::ReadWrite));
    QTimer::singleShot(700, &held, [&] { held.close(); });
    QVERIFY(end(*store()));
    QCOMPARE(inTheVault(), QStringList({ Chat + u".sealed"_s, Mail + u".sealed"_s }));

    // And not for ever.
    const auto next = store();
    QCOMPARE(run(*next, Task::GetBack, Chat), Outcome::Done);
    QCOMPARE(run(*next, Task::GetBack, Mail), Outcome::Done);
    QVERIFY(held.open(QIODevice::ReadWrite));
    QCOMPARE(run(*next, Task::PutAway, Mail), Outcome::NotNow);
    QElapsedTimer timer;
    timer.start();
    QVERIFY(end(*next, std::chrono::milliseconds(1'500)));
    QCOMPARE_LT(timer.elapsed(), 10'000);
    QVERIFY(QFileInfo::exists(beside(Chat) + u".sealed"_s));
    held.close();
    QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
#endif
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
    QVERIFY(lay(Mail));
    const auto all = store();
    QSignalSpy changed(all.get(), &SealedProfiles::changed);
    {
        const Holder holder(folderOf(Mail), beside(Mail));
        if (!holder.isHolding()) { QSKIP("Root can delete everything."); }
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
    QVERIFY(lay(Mail, 100) && lay(Chat));
    {
        const Holder holder(folderOf(Mail), beside(Mail));
        if (!holder.isHolding()) { QSKIP("Root can delete everything."); }
        const auto all = std::make_unique<SealedProfiles>(places(), someKeys(), SealedProfiles::Times { .giveUpAfterMs = 1'000 });
        QElapsedTimer timer;
        timer.start();
        QVERIFY(end(*all));                                 // The first one is in nobody's way.
        QCOMPARE_LT(timer.elapsed(), 10'000);
        QCOMPARE_GE(timer.elapsed(), 1'000);
        QVERIFY(QFileInfo::exists(beside(Chat) + u".sealed"_s) && !QFileInfo::exists(folderOf(Chat)));
        QCOMPARE(read(cookiesOf(Mail)), "cookies of app-mail");
        QCOMPARE(SealedProfiles::leftAtEnd(places()), QStringList { Mail });
        QCOMPARE(SealedProfiles::leftAtEnd(places()), QStringList()); // Once.
    }
    QVERIFY(end(*store()));
    QCOMPARE(inTheVault(), QStringList({ Chat + u".sealed"_s, Mail + u".sealed"_s })); // It takes its word back.
    QCOMPARE(SealedProfiles::leftAtEnd(places()), QStringList());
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
    QCOMPARE(SealedProfiles::leftAtEnd(places()), QStringList({ Mail, Work }));
    QVERIFY(!QFileInfo::exists(word));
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
