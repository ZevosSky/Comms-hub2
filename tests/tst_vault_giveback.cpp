/**
 * @file tst_vault_giveback.cpp
 * @brief The way back out of the vault: all profiles are in the clear and whole, or all are encrypted as before. Ended after any step, too.
 *
 * To GiveBack the mount is a folder, so most of it needs none. With the whole program, on Windows as well: tst_app_switch.
 */
#include "vault/GiveBack.h"
#include "vault/TakeOver.h"
#include "vault/VaultMount.h"

#include <QDirIterator>
#include <QProcess>
#include <QScopeGuard>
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
using Step = GiveBack::Step;
using Outcome = GiveBack::Result::Outcome;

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

Tree someProfile(const QByteArray& account)
{
    Tree files { { u"data/Cookies"_s, "cookies of " + account }, { u"data/Preferences"_s, "{}" }, { u"data/Local Storage/leveldb/LOCK"_s, {} },
                 { u"data/IndexedDB/http_127.0.0.1_1.indexeddb.leveldb/000003.log"_s, QByteArray(70000, 'i') } };
    for (int i = 0; i < 20; ++i) { files.insert(u"data/Service Worker/CacheStorage/%1/%2"_s.arg(i % 5).arg(i), QByteArray(i * 811, char('a' + i % 26))); }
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

class tst_vault_giveback : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void bringsEverythingBack_data();
    void bringsEverythingBack();
    void hasTheDiskWriteBeforeAndAfter();
    void canEndAnywhere_data();
    void canEndAnywhere();
    void allOrNone();
    void deletesNothingItCouldNotSee_data();
    void deletesNothingItCouldNotSee();
    void deletesNothingWithoutItsHelper_data();
    void deletesNothingWithoutItsHelper();
    void noticesAWrongByte();
    void needsRoom();
    void stopsAtOnce();
    void anOlderVersionInBetween();
    void whatWasPutAsideStaysThere();
    void takesOverWhatItHasGivenBack();

private:
    QString plain(const QString& name = {}) const { return m_folder->filePath(u"profiles/"_s + name); }
    QString shown(const QString& name = {}) const { return m_shown + u'/' + name; }
    GiveBack giveBack() { return GiveBack({ plain(), m_shown, m_stored.isEmpty() ? m_shown : m_stored }, [this] { return !m_stop; }); }
    /** As if an older Comms Hub had used its profile for that many days. False: this disk can't say how old a folder is. */
    bool useFor(int days);

    std::unique_ptr<QTemporaryDir> m_folder;
    QString m_shown;
    QString m_stored;                                       ///< Empty: the same.
    bool m_stop = false;
};

void tst_vault_giveback::init()
{
    m_folder = std::make_unique<QTemporaryDir>();
    QVERIFY(m_folder->isValid());
    m_shown = m_folder->filePath(u"shown"_s);
    m_stored.clear();
    QVERIFY(QDir().mkpath(m_shown));
    m_stop = false;
}

bool tst_vault_giveback::useFor(int days)
{
    const timespec when { ::time(nullptr) + days * 24 * 60 * 60, 0 };
    const timespec times[2] = { when, when };
    struct statx made {};
    ::utimensat(AT_FDCWD, QFile::encodeName(plain(u"gmail/data/Cookies"_s)).constData(), times, 0);
    return ::statx(AT_FDCWD, QFile::encodeName(plain(u"gmail"_s)).constData(), 0, STATX_BTIME, &made) == 0 && (made.stx_mask & STATX_BTIME);
}

void tst_vault_giveback::bringsEverythingBack_data()
{
    QTest::addColumn<bool>("isMounted");
    QTest::newRow("folder") << false;
    QTest::newRow("mount") << true;
}

void tst_vault_giveback::bringsEverythingBack()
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
        m_stored = m_folder->filePath(u"vault/profiles"_s);
    }
    lay(shown(u"gmail"_s), someProfile("mail"));
    lay(shown(u"custom-1"_s), someProfile("chat"));
    lay(shown(u"custom-1/cache"_s), { { u"Cache/Cache_Data/index"_s, "downloaded again anyway" } });
    lay(plain(u"slack"_s), someProfile("one that could not be encrypted"));
    const timespec times[2] = { { 1500000000, 5 }, { 1400000000, 123456789 } };
    QCOMPARE(::utimensat(AT_FDCWD, QFile::encodeName(shown(u"gmail/data/Cookies"_s)).constData(), times, 0), 0);
    const Tree encrypted = filesIn(m_shown);

    GiveBack one = giveBack();
    QCOMPARE(one.missing(), 0);
    QCOMPARE(one.copyAll().outcome, Outcome::Done);
    // Not decided yet: no profile has its name, so nobody takes one for that of an older version.
    QCOMPARE(namesIn(plain()), QStringList({ u".back"_s, u"slack"_s }));
    QVERIFY(one.isToFinish());
    QCOMPARE(filesIn(m_shown), encrypted);
    QVERIFY(one.finish());
    QVERIFY(!one.isToFinish());
    QCOMPARE(filesIn(m_shown), encrypted);
    QCOMPARE(namesIn(plain()), QStringList({ u"custom-1"_s, u"gmail"_s, u"slack"_s }));
    QCOMPARE(filesIn(plain(u"gmail"_s)), someProfile("mail"));
    QCOMPARE(filesIn(plain(u"custom-1"_s)), someProfile("chat"));
    QCOMPARE(filesIn(plain(u"slack"_s)), someProfile("one that could not be encrypted"));
    struct stat now {};
    QCOMPARE(::stat(QFile::encodeName(plain(u"gmail/data/Cookies"_s)).constData(), &now), 0);
    QCOMPARE(qint64(now.st_mtim.tv_sec), 1400000000);
    for (const QString& name : { u"gmail"_s, u"custom-1"_s })
    {
        QCOMPARE(::stat(QFile::encodeName(plain(name)).constData(), &now), 0);
        QCOMPARE(int(now.st_mode & 0777), 0700);            // Nobody else may look into it.
    }
}

/** Before: what the pages wrote last would be half there after a power cut, and the copy would last. After: everything encrypted goes then. */
void tst_vault_giveback::hasTheDiskWriteBeforeAndAfter()
{
    lay(shown(u"gmail"_s), someProfile("mail"));
    GiveBack one = giveBack();
    synced.clear();
    QStringList before;
    one.reached = [&](Step step)
    {
        if (step == Step::Emptied) { before = synced; }
        return true;
    };
    QCOMPARE(one.copyAll().outcome, Outcome::Done);
    const QString old = QFileInfo(m_shown).canonicalFilePath();
    QCOMPARE(before, QStringList { old });
    QCOMPARE(synced, QStringList({ old, QFileInfo(plain()).canonicalFilePath() }));
}

void tst_vault_giveback::canEndAnywhere_data()
{
    QTest::addColumn<int>("last");
    QTest::addColumn<int>("at");
    QTest::addColumn<bool>("isThereAnOlderOne");
    for (const Step step : { Step::Emptied, Step::Copied, Step::OnDisk, Step::Compared, Step::OldGone, Step::Named, Step::Cleared })
    {
        for (const int at : { 1, 2 })
        {
            const bool isOnce = step == Step::Emptied || step == Step::OnDisk || step == Step::OldGone || step == Step::Cleared;
            if (at == 2 && isOnce) { continue; }
            QTest::addRow("%d the %d. time", int(step), at) << int(step) << at << false;
            QTest::addRow("%d the %d. time, with an older one", int(step), at) << int(step) << at << true;
        }
    }
}

/** As if killed after each step. What the next start uses is whole at that moment, and in the end nothing is missing. */
void tst_vault_giveback::canEndAnywhere()
{
    QFETCH(int, last);
    QFETCH(int, at);
    QFETCH(bool, isThereAnOlderOne);
    lay(shown(u"gmail"_s), someProfile("mail"));
    lay(shown(u"chat"_s), someProfile("chat"));
    if (isThereAnOlderOne) { lay(plain(u"gmail"_s), someProfile("somebody who has only looked")); }
    const Tree encrypted = filesIn(m_shown);
    int count = 0;
    bool isOver = false;
    GiveBack first = giveBack();
    first.reached = [&](Step step)
    {
        if (isOver) { return false; }
        isOver = int(step) == last && ++count == at;
        return !isOver;
    };
    const bool isDecided = first.copyAll().outcome == Outcome::Done;
    QCOMPARE(isDecided, last > int(Step::Compared));        // Then everybody has been copied and compared.
    if (isDecided) { QCOMPARE(first.finish(), last == int(Step::OldGone) && !isThereAnOlderOne); }
    QCOMPARE(filesIn(m_shown), encrypted);

    // The next start. Undecided, it does not trust what it finds.
    GiveBack next = giveBack();
    if (!isDecided)
    {
        if (FolderCopy::isThere(FolderCopy::pathOf(plain(u".back/gmail"_s)))) { QVERIFY(write(plain(u".back/gmail/data/Cookies"_s), "half")); }
        QCOMPARE(next.copyAll().outcome, Outcome::Done);
    }
    else { QVERIFY(QDir(m_shown).removeRecursively()); }    // Nobody may need them any more.
    QVERIFY(next.finish());
    QCOMPARE(filesIn(plain(u"gmail"_s)), someProfile("mail"));
    QCOMPARE(filesIn(plain(u"chat"_s)), someProfile("chat"));
    QCOMPARE(namesIn(plain()), QStringList({ u"chat"_s, u"gmail"_s }));
}

/** One can't be read. Then none of them comes back, and it is said which one it was. */
void tst_vault_giveback::allOrNone()
{
    if (::geteuid() == 0) { QSKIP("Root can read everything."); }
    for (const QString& name : { u"a"_s, u"b"_s, u"c"_s }) { lay(shown(name), someProfile(name.toUtf8())); }
    lay(plain(u"b"_s), someProfile("somebody who has only looked"));
    const Tree before = filesIn(plain());
    const QString odd = shown(u"b/data/Preferences"_s);
    QVERIFY(QFile::setPermissions(odd, QFile::Permissions()));
    GiveBack one = giveBack();
    const GiveBack::Result result = one.copyAll();
    QCOMPARE(result.outcome, Outcome::Failed);
    QCOMPARE(result.profile, u"b"_s);
    QVERIFY2(result.why.contains("ermission"_L1), qPrintable(result.why));
    one.undo();
    QCOMPARE(filesIn(plain()), before);
    QCOMPARE(namesIn(plain()), QStringList { u"b"_s });
    QVERIFY(QFile::setPermissions(odd, QFile::ReadOwner | QFile::WriteOwner));
    QCOMPARE(one.copyAll().outcome, Outcome::Done);
    QVERIFY(one.finish());
    for (const QString& name : { u"a"_s, u"b"_s, u"c"_s }) { QCOMPARE(filesIn(plain(name)), someProfile(name.toUtf8())); }
}

void tst_vault_giveback::deletesNothingItCouldNotSee_data()
{
    QTest::addColumn<QString>("closed");
    QTest::newRow("the profile") << u"b"_s;
    QTest::newRow("what is in it") << u"b/data"_s;
    QTest::newRow("a folder far below") << u"b/data/Service Worker/CacheStorage/2"_s;
}

/** One folder can't be looked into. That is not the same as nothing: whoever goes on now deletes the vault with a profile that is nowhere else. */
void tst_vault_giveback::deletesNothingItCouldNotSee()
{
    if (::geteuid() == 0) { QSKIP("Root can read everything."); }
    QFETCH(QString, closed);
    for (const bool isThereAnOlderOne : { false, true })
    {
        init();
        for (const QString& name : { u"a"_s, u"b"_s, u"c"_s }) { lay(shown(name), someProfile(name.toUtf8())); }
        if (isThereAnOlderOne) { lay(plain(u"b"_s), someProfile("somebody who has only looked")); }
        const Tree before = filesIn(plain());
        const auto open = qScopeGuard([&] { ::chmod(QFile::encodeName(shown(closed)).constData(), 0700); });
        QCOMPARE(::chmod(QFile::encodeName(shown(closed)).constData(), 0), 0);
        GiveBack one = giveBack();
        const GiveBack::Result result = one.copyAll();
        QCOMPARE(result.outcome, Outcome::Failed);
        QCOMPARE(result.profile, u"b"_s);
        QVERIFY2(result.why.contains("ermission"_L1), qPrintable(result.why));
        one.undo();
        QCOMPARE(filesIn(plain()), before);
    }
}

void tst_vault_giveback::deletesNothingWithoutItsHelper_data()
{
    QTest::addColumn<int>("after");
    QTest::addColumn<bool>("isKilled");
    for (const bool isKilled : { true, false })
    {
        const char* const how = isKilled ? "killed" : "taken away";
        QTest::addRow("%s before it begins", how) << -1 << isKilled;
        for (const Step step : { Step::Emptied, Step::Copied, Step::OnDisk, Step::Compared }) { QTest::addRow("%s after step %d", how, int(step)) << int(step) << isKilled; }
    }
}

/** The helper is killed, or somebody takes its folder away. What was below can be empty then, without any error. */
void tst_vault_giveback::deletesNothingWithoutItsHelper()
{
    QFETCH(int, after);
    QFETCH(bool, isKilled);
    if (VaultMount::foreseen().problem != VaultMount::Problem::None) { QSKIP("This system has no fuse3."); }
    VaultMount mount;
    MasterKeys keys(1);
    keys[0].id = 1;
    std::memset(keys[0].key.data(), 5, SecretKey::Bytes);
    QCOMPARE(mount.start(m_folder->filePath(u"vault"_s), keys).problem, VaultMount::Problem::None);
    m_shown = mount.path();
    m_stored = m_folder->filePath(u"vault/profiles"_s);
    lay(shown(u"gmail"_s), someProfile("mail"));
    lay(shown(u"chat"_s), someProfile("chat"));
    QVERIFY(mount.isServing());
    const auto takeAway = [&]
    {
        if (isKilled) { ::kill(pid_t(mount.helper()), SIGKILL); }
        QProcess::execute(u"/usr/bin/fusermount3"_s, { u"-u"_s, u"-z"_s, m_shown });
        // The worst that can be there: somebody has given the folder below its rights back.
        QTRY_VERIFY(::chmod(QFile::encodeName(m_shown).constData(), 0700) == 0 && namesIn(m_shown).isEmpty());
    };
    if (after < 0) { takeAway(); }
    GiveBack one = giveBack();
    int count = 0;
    one.reached = [&](Step step) { if (int(step) == after && ++count == 1) { takeAway(); } return true; };
    QCOMPARE(one.copyAll().outcome, Outcome::Failed);
    QTRY_VERIFY(!mount.isServing());
}

void tst_vault_giveback::noticesAWrongByte()
{
    lay(shown(u"gmail"_s), someProfile("mail"));
    for (const int what : { 0, 1, 2 })
    {
        GiveBack one = giveBack();
        one.reached = [&](Step step)
        {
            const QString path = plain(u".back/gmail/data/Cookies"_s);
            if (step == Step::OnDisk && what == 0) { write(path, "cookies of mail!"); }
            if (step == Step::OnDisk && what == 1) { write(path, "cookies of maiL"); }
            if (step == Step::OnDisk && what == 2) { QFile::remove(path); }
            return true;
        };
        const GiveBack::Result result = one.copyAll();
        QCOMPARE(result.outcome, Outcome::Failed);
        QCOMPARE(result.profile, u"gmail"_s);
    }
}

void tst_vault_giveback::needsRoom()
{
    lay(shown(u"gmail"_s), someProfile("mail"));
    lay(plain(u"chat"_s), someProfile("chat"));
    const Tree before = filesIn(plain());
    const QString large = shown(u"gmail/data/large"_s);
    QVERIFY(write(large, "x") && QFile::resize(large, qint64(1) << 43)); // A hole: it has its length but takes no room.
    GiveBack one = giveBack();
    QVERIFY(one.missing() > (qint64(1) << 43));
    const GiveBack::Result result = one.copyAll();
    QCOMPARE(result.outcome, Outcome::NoRoom);
    QCOMPARE(result.needed, one.missing());
    one.undo();
    QCOMPARE(filesIn(plain()), before);
    QVERIFY(QFile::remove(large));

    // The disk becomes full on the way, whatever was said about it before.
    rlimit limit {};
    ::getrlimit(RLIMIT_FSIZE, &limit);
    const auto old = std::signal(SIGXFSZ, SIG_IGN);
    const rlimit less { 20000, limit.rlim_max };
    ::setrlimit(RLIMIT_FSIZE, &less);
    const Outcome outcome = one.copyAll().outcome;
    ::setrlimit(RLIMIT_FSIZE, &limit);
    std::signal(SIGXFSZ, old);
    QVERIFY(outcome == Outcome::Failed || outcome == Outcome::NoRoom);
    one.undo();
    QCOMPARE(filesIn(plain()), before);
    QCOMPARE(one.missing(), 0);
}

void tst_vault_giveback::stopsAtOnce()
{
    lay(shown(u"gmail"_s), someProfile("mail"));
    lay(shown(u"chat"_s), someProfile("chat"));
    for (const Step at : { Step::Emptied, Step::Copied, Step::OnDisk, Step::Compared })
    {
        m_stop = false;
        int after = 0;
        GiveBack one = giveBack();
        one.reached = [&](Step step) { after += m_stop ? 1 : 0; m_stop = m_stop || step == at; return true; };
        QCOMPARE(one.copyAll().outcome, Outcome::Stopped);
        QCOMPARE(after, 0);
    }
}

/** Two of one name. The one that somebody has signed in to counts, by the same rule as on the way in. */
void tst_vault_giveback::anOlderVersionInBetween()
{
    for (const bool hasUsedIt : { false, true })
    {
        for (const bool isLate : { false, true })           // After the copy was made and before it got its name.
        {
            init();
            lay(shown(u"gmail"_s), someProfile("before"));
            GiveBack one = giveBack();
            if (isLate) { QCOMPARE(one.copyAll().outcome, Outcome::Done); }
            lay(plain(u"gmail"_s), someProfile("older"));
            if (!useFor(hasUsedIt ? 8 : 6)) { QSKIP("This disk does not note when a folder was made."); }
            if (!isLate) { QCOMPARE(one.copyAll().outcome, Outcome::Done); }
            QVERIFY(one.finish());
            QCOMPARE(filesIn(plain(u"gmail"_s)), someProfile(hasUsedIt ? "older" : "before"));
            QCOMPARE(namesIn(plain()), QStringList { u"gmail"_s });
        }
    }
    // Nobody has signed in there.
    init();
    lay(shown(u"gmail"_s), someProfile("before"));
    QVERIFY(QDir().mkpath(plain(u"gmail/data"_s)));
    GiveBack one = giveBack();
    QCOMPARE(one.copyAll().outcome, Outcome::Done);
    QVERIFY(one.finish());
    QCOMPARE(filesIn(plain(u"gmail"_s)), someProfile("before"));
}

/** What another version has made and what was not used any more for weeks is no profile. */
void tst_vault_giveback::whatWasPutAsideStaysThere()
{
    lay(shown(u"gmail"_s), someProfile("mail"));
    lay(shown(u"gmail.aside.1"_s), someProfile("visitor"));
    lay(shown(u"chat.coming"_s), someProfile("half"));
    lay(shown(u"slack"_s), someProfile("to be deleted"));
    QVERIFY(write(shown(u"slack/delete-me"_s), {}));
    GiveBack one = giveBack();
    QCOMPARE(one.copyAll().outcome, Outcome::Done);
    QVERIFY(one.finish());
    for (const QString& name : namesIn(plain())) { QVERIFY2(name == "gmail"_L1 || QFileInfo::exists(plain(name + u"/delete-me"_s)), qPrintable(name)); }
    QCOMPARE(filesIn(plain(u"gmail"_s)), someProfile("mail"));
}

void tst_vault_giveback::takesOverWhatItHasGivenBack()
{
    lay(shown(u"gmail"_s), someProfile("mail"));
    for (int i = 0; i < 3; ++i)
    {
        GiveBack one = giveBack();
        QCOMPARE(one.copyAll().outcome, Outcome::Done);
        QVERIFY(one.finish());
        QVERIFY(QDir(m_shown).removeRecursively() && QDir().mkpath(m_shown));
        QCOMPARE(namesIn(plain()), QStringList { u"gmail"_s });
        TakeOver back({ plain(), m_shown, m_shown }, [] { return true; });
        QCOMPARE(back.waiting(), QStringList { u"gmail"_s });
        QCOMPARE(back.take(u"gmail"_s).outcome, TakeOver::Outcome::Done);
        back.clearAway();
        QCOMPARE(filesIn(shown(u"gmail"_s)), someProfile("mail"));
        QCOMPARE(namesIn(m_shown), QStringList { u"gmail"_s });
        QVERIFY(namesIn(plain()).isEmpty());
    }
}

int main(int argc, char** argv)
{
    const QTemporaryDir runtime;                            // An empty folder stays there after each mount.
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()));
    QCoreApplication application(argc, argv);
    tst_vault_giveback tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_vault_giveback.moc"
