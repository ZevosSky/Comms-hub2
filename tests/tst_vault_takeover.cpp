/**
 * @file tst_vault_takeover.cpp
 * @brief Profiles from before there was a vault: whatever happens on the way, the sign-ins are in one of the two places, and whole.
 *
 * Most of it needs no mount: to TakeOver it is a folder. COMMSHUB_TEST_BIG=1 takes over one gigabyte and says how long that takes.
 */
#include "vault/TakeOver.h"
#include "vault/VaultMount.h"

#include <QDirIterator>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QtTest>

#include <csignal>
#include <cstring>

#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

using namespace hub;
using namespace Qt::StringLiterals;

/** The folders whose disk was written out, in their order. */
static QStringList synced;

extern "C" int syncfs(int folder) noexcept
{
    synced += QFileInfo(u"/proc/self/fd/"_s + QString::number(folder)).symLinkTarget();
    return int(::syscall(SYS_syncfs, folder));
}

namespace
{

using Tree = QMap<QString, QByteArray>;

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("cannot be opened");
}

bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

/** Every file below, with contents. */
Tree filesIn(const QString& folder)
{
    Tree all;
    QDirIterator it(folder, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString path = it.next();
        all.insert(QDir(folder).relativeFilePath(path), read(path));
    }
    return all;
}

/** As the browser leaves it, in small. */
Tree someProfile(const QByteArray& account)
{
    Tree files { { u"data/Cookies"_s, "cookies of " + account }, { u"data/Preferences"_s, "{}" }, { u"data/Local Storage/leveldb/CURRENT"_s, "MANIFEST-000001\n" },
                 { u"data/Local Storage/leveldb/LOCK"_s, {} }, { u"data/IndexedDB/http_127.0.0.1_1.indexeddb.leveldb/000003.log"_s, QByteArray(70000, 'i') } };
    for (int i = 0; i < 40; ++i) { files.insert(u"data/Service Worker/CacheStorage/%1/%2"_s.arg(i % 5).arg(i), QByteArray(i * 811, char('a' + i % 26))); }
    return files;
}

void lay(const QString& folder, const Tree& files)
{
    for (const auto& [path, bytes] : files.asKeyValueRange()) { QVERIFY(write(folder + u'/' + path, bytes)); }
}

QStringList namesIn(const QString& folder)
{
    return QDir(folder).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
}

} // namespace

class tst_vault_takeover : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void takesEverythingAlong_data();
    void takesEverythingAlong();
    void hasTheDiskWriteBeforeAndAfter();
    void canEndAnywhere_data();
    void canEndAnywhere();
    void noticesAWrongByte();
    void keepsWhatWasThereBeforeAnOlderVersion();
    void prefersWhatAnOlderVersionHasUsedForLong();
    void keepsASignInOverNone();
    void isAsBeforeWhenTheEndGoesWrong();
    void keepsThePlainOneWithoutRoom();
    void keepsThePlainOneWhenItCannotBeRead();
    void keepsThePlainOneThatItCannotLookInto();
    void findsItsWayThroughOddThings();
    void deletesWhatWasToBeDeleted();
    void forgetsEverything();
    void takesAGigabyte();

private:
    QString plain(const QString& name = {}) const { return m_folder->filePath(u"profiles/"_s + name); }
    QString shown(const QString& name = {}) const { return m_shown + u'/' + name; }
    TakeOver takeOver() { return TakeOver({ plain(), m_shown, m_folder->filePath(u"vault/profiles"_s) }, [this] { return !m_stop; }); }
    /** As at the next start. */
    void takeAll();
    /** As if an older Comms Hub had used its profile for that many days. False: this disk can't say how old a folder is. */
    bool useFor(int days);

    std::unique_ptr<QTemporaryDir> m_folder;
    QString m_shown;
    bool m_stop = false;
};

void tst_vault_takeover::init()
{
    m_folder = std::make_unique<QTemporaryDir>();
    QVERIFY(m_folder->isValid());
    m_shown = m_folder->filePath(u"vault/profiles"_s);
    QVERIFY(QDir().mkpath(m_shown) && QDir().mkpath(plain()));
    m_stop = false;
}

void tst_vault_takeover::takeAll()
{
    TakeOver next = takeOver();
    next.clearAway();
    for (const QString& name : next.waiting())
    {
        const TakeOver::Result result = next.take(name);
        QVERIFY2(result.outcome == TakeOver::Outcome::Done, qPrintable(result.why));
    }
    QCOMPARE(next.waiting(), QStringList());
}

bool tst_vault_takeover::useFor(int days)
{
    const timespec when { ::time(nullptr) + days * 24 * 60 * 60, 0 }; // Nobody can change when a folder was made, but the last change.
    const timespec times[2] = { when, when };
    struct statx made {};
    ::utimensat(AT_FDCWD, QFile::encodeName(plain(u"gmail/data/Cookies"_s)).constData(), times, 0);
    return ::statx(AT_FDCWD, QFile::encodeName(plain(u"gmail"_s)).constData(), 0, STATX_BTIME, &made) == 0 && (made.stx_mask & STATX_BTIME);
}

void tst_vault_takeover::takesEverythingAlong_data()
{
    QTest::addColumn<bool>("isMounted");
    QTest::newRow("folder") << false;
    QTest::newRow("mount") << true;
}

void tst_vault_takeover::takesEverythingAlong()
{
    QFETCH(bool, isMounted);
    VaultMount mount;
    if (isMounted)
    {
        MasterKeys keys(1);
        keys[0].id = 1;
        std::memset(keys[0].key.data(), 5, SecretKey::Bytes);
        const VaultMount::Result result = mount.start(m_folder->filePath(u"vault"_s), keys);
        using Problem = VaultMount::Problem;
        if (result.problem == Problem::NoFuse || result.problem == Problem::NoFusermount) { QSKIP("This system has no fuse3."); }
        QCOMPARE(result.problem, Problem::None);
        m_shown = mount.path();
    }
    const Tree mail = someProfile("mail");
    const Tree chat = someProfile("chat");
    lay(plain(u"gmail"_s), mail);
    lay(plain(u"custom-1"_s), chat);
    lay(plain(u"custom-1/cache"_s), { { u"Cache/Cache_Data/index"_s, "downloaded again anyway" } });
    QVERIFY(QDir().mkpath(plain(u"empty/data"_s)));
    const timespec times[2] = { { 1500000000, 5 }, { 1400000000, 123456789 } };
    QCOMPARE(::utimensat(AT_FDCWD, QFile::encodeName(plain(u"gmail/data/Cookies"_s)).constData(), times, 0), 0);

    QStringList waiting = takeOver().waiting();
    waiting.sort();
    QCOMPARE(waiting, QStringList({ u"custom-1"_s, u"gmail"_s }));
    takeAll();
    if (QTest::currentTestFailed()) { return; }
    QCOMPARE(filesIn(shown(u"gmail"_s)), mail);
    QCOMPARE(filesIn(shown(u"custom-1"_s)), chat);
    QCOMPARE(namesIn(m_shown), QStringList({ u"custom-1"_s, u"gmail"_s }));
    QCOMPARE(namesIn(plain()), QStringList { u"empty"_s });
    struct stat now {};
    QCOMPARE(::stat(QFile::encodeName(shown(u"gmail/data/Cookies"_s)).constData(), &now), 0);
    QCOMPARE(qint64(now.st_mtim.tv_sec), 1400000000);
    QCOMPARE(qint64(now.st_mtim.tv_nsec), 123456789);
    if (!isMounted) { return; }
    mount.end();
    QVERIFY(mount.waitForEnd(10000));
    for (const auto& [path, bytes] : filesIn(m_folder->path()).asKeyValueRange()) { QVERIFY2(!bytes.contains("cookies of"), qPrintable(path)); }
}

/** Before: what the pages wrote last would be half there after a power cut, and the copy would last. After: the old profile goes then. */
void tst_vault_takeover::hasTheDiskWriteBeforeAndAfter()
{
    lay(plain(u"gmail"_s), someProfile("mail"));
    TakeOver one = takeOver();
    synced.clear();
    QStringList before;
    QStringList after;
    one.reached = [&](TakeOver::Step step)
    {
        if (step == TakeOver::Step::Emptied) { before = synced; }
        if (step == TakeOver::Step::Compared) { after = synced; }
        return true;
    };
    QCOMPARE(one.take(u"gmail"_s).outcome, TakeOver::Outcome::Done);
    const QString old = QFileInfo(plain()).canonicalFilePath();
    QCOMPARE(before, QStringList { old });
    QCOMPARE(after, QStringList({ old, QFileInfo(m_folder->filePath(u"vault/profiles"_s)).canonicalFilePath() }));
}

void tst_vault_takeover::canEndAnywhere_data()
{
    QTest::addColumn<int>("last");
    QTest::addColumn<bool>("isThereAnOlderOne");
    using Step = TakeOver::Step;
    for (const Step step : { Step::Emptied, Step::Copied, Step::Compared, Step::PutAside, Step::Renamed, Step::Moved, Step::Deleted })
    {
        QTest::addRow("%d", int(step)) << int(step) << false;
        QTest::addRow("%d, with an older one", int(step)) << int(step) << true;
    }
}

/** T11: killed after each step. What the next start uses is whole at that moment, and in the end nothing is missing. */
void tst_vault_takeover::canEndAnywhere()
{
    QFETCH(int, last);
    QFETCH(bool, isThereAnOlderOne);
    const Tree files = someProfile("mail");
    const Tree older = someProfile("nobody");
    lay(plain(u"gmail"_s), files);
    if (isThereAnOlderOne) { lay(shown(u"gmail"_s), older); }
    if (!useFor(8) && isThereAnOlderOne) { QSKIP("This disk does not note when a folder was made."); }
    TakeOver first = takeOver();
    first.reached = [last](TakeOver::Step step) { return int(step) != last; };
    first.clearAway();
    first.take(u"gmail"_s);

    // Under its old name it counts, so nothing may be missing there.
    const bool isPlain = QFileInfo::exists(plain(u"gmail"_s));
    QCOMPARE(isPlain, last < int(TakeOver::Step::Moved));
    QCOMPARE(filesIn(isPlain ? plain(u"gmail"_s) : shown(u"gmail"_s)), files);

    takeAll();
    if (QTest::currentTestFailed()) { return; }
    QCOMPARE(filesIn(shown(u"gmail"_s)), files);
    QVERIFY(namesIn(plain()).isEmpty());
    int asides = 0;
    for (const QString& name : namesIn(m_shown))
    {
        if (name == "gmail"_L1) { continue; }
        QVERIFY(name.startsWith("gmail.aside"_L1));
        asides += filesIn(shown(name)) == older ? 1 : 0;
    }
    QCOMPARE(asides, isThereAnOlderOne ? 1 : 0);
}

void tst_vault_takeover::noticesAWrongByte()
{
    const Tree files = someProfile("mail");
    for (const int what : { 0, 1, 2 })
    {
        lay(plain(u"gmail"_s), files);
        TakeOver one = takeOver();
        one.reached = [&](TakeOver::Step step)
        {
            const QString path = shown(u"gmail.coming/data/Cookies"_s);
            if (step == TakeOver::Step::Copied && what == 0) { write(path, "cookies of mail!"); }
            if (step == TakeOver::Step::Copied && what == 1) { write(path, "cookies of maiL"); }
            if (step == TakeOver::Step::Copied && what == 2) { QFile::remove(path); }
            return true;
        };
        QCOMPARE(one.take(u"gmail"_s).outcome, TakeOver::Outcome::Failed);
        QCOMPARE(filesIn(plain(u"gmail"_s)), files);
        QVERIFY(namesIn(m_shown).isEmpty());
    }
}

/** T11: it makes a new one in the clear. Whoever has only looked and come back wants what was there before, and pages leave cookies with
 *  somebody who has not signed in as well. */
void tst_vault_takeover::keepsWhatWasThereBeforeAnOlderVersion()
{
    lay(shown(u"gmail"_s), someProfile("before"));
    for (int i = 0; i < 2; ++i)
    {
        lay(plain(u"gmail"_s), someProfile("visitor"));
        useFor(6);
        takeAll();
        if (QTest::currentTestFailed()) { return; }
        QCOMPARE(filesIn(shown(u"gmail"_s)), someProfile("before"));
        QCOMPARE(namesIn(m_shown).size(), 2 + i);
        QCOMPARE(filesIn(shown(namesIn(m_shown).value(1))), someProfile("visitor"));
    }

    // Without room for the other one the encrypted one counts all the same.
    lay(plain(u"gmail"_s), someProfile("visitor"));
    const QString large = plain(u"gmail/data/large"_s);
    QVERIFY(write(large, "x") && QFile::resize(large, qint64(1) << 43)); // A hole: it has its length but takes no room.
    QCOMPARE(takeOver().take(u"gmail"_s).outcome, TakeOver::Outcome::Kept);
    QVERIFY(QFileInfo::exists(plain(u"gmail/data/Cookies"_s)));
    QCOMPARE(filesIn(shown(u"gmail"_s)), someProfile("before"));

    // An encrypted one whose cookies can no longer be read is not better than any other.
    QVERIFY(QFile::remove(large) && write(shown(u"gmail/data/Cookies"_s), {}));
    takeAll();
    QCOMPARE(filesIn(shown(u"gmail"_s)), someProfile("visitor"));
}

/** T11: somebody has used it for more than a week, so he has signed in there. */
void tst_vault_takeover::prefersWhatAnOlderVersionHasUsedForLong()
{
    lay(shown(u"gmail"_s), someProfile("before"));
    lay(plain(u"gmail"_s), someProfile("after"));
    if (!useFor(8)) { QSKIP("This disk does not note when a folder was made."); }
    takeAll();
    if (QTest::currentTestFailed()) { return; }
    QCOMPARE(filesIn(shown(u"gmail"_s)), someProfile("after"));
    const QStringList names = namesIn(m_shown);
    QCOMPARE(names.size(), 2);
    QCOMPARE(filesIn(shown(names[1])), someProfile("before"));

    // Beside it for 30 days, and then no longer.
    const auto setAge = [&](int days)
    {
        const timespec when { ::time(nullptr) - days * 24 * 60 * 60, 0 };
        const timespec times[2] = { when, when };
        ::utimensat(AT_FDCWD, QFile::encodeName(shown(names[1])).constData(), times, 0);
    };
    setAge(29);
    takeOver().clearAway();
    QCOMPARE(namesIn(m_shown), names);
    setAge(31);
    takeOver().clearAway();
    QCOMPARE(namesIn(m_shown), QStringList { u"gmail"_s });
}

/** T11: a folder without a cookie file. Nobody has signed in there, so the encrypted one stays in use. */
void tst_vault_takeover::keepsASignInOverNone()
{
    Tree empty = someProfile("nobody");
    empty.remove(u"data/Cookies"_s);
    lay(shown(u"gmail"_s), someProfile("mail"));
    lay(plain(u"gmail"_s), empty);
    takeAll();
    if (QTest::currentTestFailed()) { return; }
    QCOMPARE(filesIn(shown(u"gmail"_s)), someProfile("mail"));
    QVERIFY(namesIn(plain()).isEmpty());
    QCOMPARE(filesIn(shown(namesIn(m_shown).value(1))), empty);

    // Where there is none, it is better than nothing.
    lay(plain(u"other"_s), empty);
    takeAll();
    QCOMPARE(filesIn(shown(u"other"_s)), empty);
}

/** The copy has taken its place, and only then the original can't be thrown away. It stays in use, so the copy must not count. */
void tst_vault_takeover::isAsBeforeWhenTheEndGoesWrong()
{
    if (::geteuid() == 0) { QSKIP("Root can write everywhere."); }
    for (const bool isOlder : { false, true })
    {
        const Tree before = someProfile("before");
        if (isOlder) { lay(shown(u"gmail"_s), before); }
        lay(plain(u"gmail"_s), someProfile("mail"));
        const QByteArray folder = QFile::encodeName(plain());
        QCOMPARE(::chmod(folder.constData(), 0500), 0);
        const TakeOver::Result result = takeOver().take(u"gmail"_s);
        QCOMPARE(::chmod(folder.constData(), 0700), 0);
        QCOMPARE(result.outcome, isOlder ? TakeOver::Outcome::Kept : TakeOver::Outcome::Failed);
        QCOMPARE(filesIn(plain(u"gmail"_s)), someProfile("mail"));
        QCOMPARE(namesIn(m_shown), isOlder ? QStringList { u"gmail"_s } : QStringList());
        if (isOlder) { QCOMPARE(filesIn(shown(u"gmail"_s)), before); }
    }
}

/** T11: too little at first, and too little in the middle. */
void tst_vault_takeover::keepsThePlainOneWithoutRoom()
{
    const Tree files = someProfile("mail");
    lay(plain(u"gmail"_s), files);
    Tree before = someProfile("before");
    before.remove(u"data/Cookies"_s);                       // Or that one would count.
    lay(shown(u"gmail"_s), before);
    // A file with a hole has its length but takes no room, so this works on every disk.
    const QString large = plain(u"gmail/data/large"_s);
    QVERIFY(write(large, "x") && QFile::resize(large, qint64(1) << 43));
    const TakeOver::Result result = takeOver().take(u"gmail"_s);
    QCOMPARE(result.outcome, TakeOver::Outcome::NoRoom);
    QVERIFY(result.needed > (qint64(1) << 43));
    QVERIFY(QFile::remove(large));

    const auto handler = std::signal(SIGXFSZ, SIG_IGN);
    rlimit limit {};
    ::getrlimit(RLIMIT_FSIZE, &limit);
    const rlimit less { 30000, limit.rlim_max };
    ::setrlimit(RLIMIT_FSIZE, &less);
    const TakeOver::Outcome outcome = takeOver().take(u"gmail"_s).outcome;
    ::setrlimit(RLIMIT_FSIZE, &limit);
    std::signal(SIGXFSZ, handler);
    QCOMPARE(outcome, TakeOver::Outcome::Failed);
    QCOMPARE(filesIn(plain(u"gmail"_s)), files);
    QCOMPARE(namesIn(m_shown), QStringList { u"gmail"_s });
    QCOMPARE(filesIn(shown(u"gmail"_s)), before);

    // And told to stop.
    m_stop = true;
    QCOMPARE(takeOver().take(u"gmail"_s).outcome, TakeOver::Outcome::Stopped);
    QCOMPARE(filesIn(plain(u"gmail"_s)), files);
    m_stop = false;
    takeAll();
    QCOMPARE(filesIn(shown(u"gmail"_s)), files);
}

void tst_vault_takeover::keepsThePlainOneWhenItCannotBeRead()
{
    if (::geteuid() == 0) { QSKIP("Root can read everything."); }
    lay(plain(u"gmail"_s), someProfile("mail"));
    const QByteArray locked = QFile::encodeName(plain(u"gmail/data/Service Worker/CacheStorage/2/7"_s));
    QCOMPARE(::chmod(locked.constData(), 0), 0);
    const TakeOver::Result result = takeOver().take(u"gmail"_s);
    QCOMPARE(result.outcome, TakeOver::Outcome::Failed);
    QVERIFY(result.why.contains(u"7: Permission denied"_s));
    QVERIFY(namesIn(m_shown).isEmpty());
    QCOMPARE(::chmod(locked.constData(), 0600), 0);
    QCOMPARE(filesIn(plain(u"gmail"_s)), someProfile("mail"));
}

/** It is none of those that are gone, nor of those that were to be deleted: its app goes on with it, and is not opened empty. */
void tst_vault_takeover::keepsThePlainOneThatItCannotLookInto()
{
    if (::geteuid() == 0) { QSKIP("Root can read everything."); }
    for (const auto& [closed, rights] : { std::pair(u"gmail"_s, 0), std::pair(u"gmail"_s, 0600), std::pair(u"gmail/data"_s, 0) })
    {
        init();
        lay(plain(u"gmail"_s), someProfile("mail"));
        QCOMPARE(::chmod(QFile::encodeName(plain(closed)).constData(), mode_t(rights)), 0);
        const auto open = qScopeGuard([&] { ::chmod(QFile::encodeName(plain(closed)).constData(), 0700); });
        TakeOver one = takeOver();
        one.clearAway();
        QCOMPARE(one.waiting(), QStringList { u"gmail"_s });
        QCOMPARE(one.take(u"gmail"_s).outcome, TakeOver::Outcome::Failed);
        QVERIFY(namesIn(m_shown).isEmpty());
        QCOMPARE(::chmod(QFile::encodeName(plain(closed)).constData(), 0700), 0);
        QCOMPARE(filesIn(plain(u"gmail"_s)), someProfile("mail"));
    }
}

void tst_vault_takeover::findsItsWayThroughOddThings()
{
    const Tree files = someProfile("mail");
    lay(m_folder->filePath(u"elsewhere"_s), files);
    // Somebody has moved the profile to a larger disk, and the browser's files hold a socket and a link to nowhere.
    QVERIFY(QFile::link(m_folder->filePath(u"elsewhere"_s), plain(u"gmail"_s)));
    QVERIFY(QFile::link(u"nowhere"_s, plain(u"gmail/data/SingletonLock"_s)));
    QCOMPARE(::mkfifo(QFile::encodeName(plain(u"gmail/data/pipe"_s)).constData(), 0600), 0);
    takeAll();
    if (QTest::currentTestFailed()) { return; }
    QCOMPARE(filesIn(shown(u"gmail"_s)), files);
    QVERIFY(namesIn(plain()).isEmpty());
    QCOMPARE(QFileInfo(m_folder->filePath(u"elsewhere/data/Cookies"_s)).size(), files[u"data/Cookies"_s].size()); // Not ours to delete.

    // Another program wants to have what is thrown away.
    lay(plain(u"chat"_s), files);
    const QString others = m_folder->filePath(u"others"_s);
    QVERIFY(QDir().mkpath(others) && QFile::link(others, plain(u".trash"_s)));
    QCOMPARE(takeOver().take(u"chat"_s).outcome, TakeOver::Outcome::Done);
    QCOMPARE(filesIn(shown(u"chat"_s)), files);
    QVERIFY(namesIn(plain()).isEmpty() && namesIn(others).isEmpty());

    // A folder that holds itself ends somewhere, and nothing is lost.
    lay(plain(u"loop"_s), files);
    QVERIFY(QFile::link(plain(u"loop/data"_s), plain(u"loop/data/again"_s)));
    QVERIFY(takeOver().take(u"loop"_s).outcome != TakeOver::Outcome::Done);
    QVERIFY(QFileInfo::exists(plain(u"loop/data/Cookies"_s)));
}

/** T11: what bears the mark is deleted, and never comes back encrypted. */
void tst_vault_takeover::deletesWhatWasToBeDeleted()
{
    lay(plain(u"gone"_s), someProfile("gone"));
    QVERIFY(write(plain(u"gone/delete-me"_s), {}));
    lay(plain(u".trash/4711"_s), someProfile("gone"));
    lay(plain(u"gmail"_s), someProfile("mail"));
    QCOMPARE(takeOver().waiting(), QStringList { u"gmail"_s });
    takeOver().clearAway();
    QCOMPARE(namesIn(plain()), QStringList { u"gmail"_s });
    QVERIFY(namesIn(m_shown).isEmpty());
}

/** "Sign out and clear data" while the app still waits for its turn, or could not be taken over. */
void tst_vault_takeover::forgetsEverything()
{
    for (const bool isPlain : { false, true })
    {
        lay(plain(u"gmail"_s), someProfile("new"));
        lay(shown(u"gmail"_s), someProfile("older"));
        lay(shown(u"gmail.coming"_s), someProfile("new"));
        lay(shown(u"gmail.aside-12345678"_s), someProfile("oldest"));
        lay(shown(u"gmail2"_s), someProfile("other"));
        QVERIFY(takeOver().hasMore(u"gmail"_s, isPlain));
        // Ended right after the click: the mark is there, in both.
        takeOver().markForDeletion(u"gmail"_s);
        QVERIFY(QFileInfo::exists(plain(u"gmail/delete-me"_s)) && QFileInfo::exists(shown(u"gmail/delete-me"_s)));
        QCOMPARE(takeOver().waiting(), QStringList());

        takeOver().forget(u"gmail"_s, isPlain);
        QCOMPARE(QFileInfo::exists(plain(u"gmail"_s)), isPlain); // That one the engine deletes.
        QCOMPARE(QFileInfo::exists(shown(u"gmail"_s)), !isPlain);
        QVERIFY(!takeOver().hasMore(u"gmail"_s, isPlain));
        QCOMPARE(filesIn(shown(u"gmail2"_s)), someProfile("other"));
        QVERIFY(QDir(plain(u"gmail"_s)).removeRecursively() && QDir(shown(u"gmail"_s)).removeRecursively());
    }
}

void tst_vault_takeover::takesAGigabyte()
{
    if (!qEnvironmentVariableIsSet("COMMSHUB_TEST_BIG")) { QSKIP("Only with COMMSHUB_TEST_BIG=1."); }
    MasterKeys keys(1);
    keys[0].id = 1;
    VaultMount mount;
    QCOMPARE(mount.start(m_folder->filePath(u"vault"_s), keys).problem, VaultMount::Problem::None);
    m_shown = mount.path();
    QByteArray piece(1024 * 1024, Qt::Uninitialized);
    for (qsizetype i = 0; i < piece.size(); ++i) { piece[i] = char(i * 7 + i / 251); }
    for (int i = 0; i < 1000; ++i)
    {
        piece[0] = char(i);
        QVERIFY(write(plain(u"gmail/data/%1/%2"_s.arg(i % 20).arg(i)), piece));
    }
    QVERIFY(write(plain(u"gmail/data/Cookies"_s), "cookies"));
    ::sync();
    QElapsedTimer clock;
    clock.start();
    takeAll();
    qInfo("1 GB in 1000 files: %lld ms", clock.elapsed());
    piece[0] = char(999 % 256);
    QCOMPARE(read(shown(u"gmail/data/19/999"_s)), piece);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QTemporaryDir runtime;                            // An empty folder stays there after each mount.
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()));
    tst_vault_takeover test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_vault_takeover.moc"
