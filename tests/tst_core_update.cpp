/**
 * @file tst_core_update.cpp
 * @brief Which version starts next, the files that say it, and on Linux the exchange of the archive's folder with real programs.
 */
#include "Helper.h"
#include "core/Version.h"
#include "update/Copy.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <cstdio>

#ifndef Q_OS_WIN
#include <csignal>
#include <unistd.h>
#endif

using namespace hub::update;
using namespace Qt::StringLiterals;

namespace
{

std::string digest(const Path& path)
{
    QFile file(QString::fromStdString(path.string()));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file) ? hash.result().toHex().toStdString() : std::string();
}

void write(const Path& path, const QByteArray& text)
{
    std::filesystem::create_directories(path.parent_path());
    QFile file(QString::fromStdString(path.string()));
    QVERIFY(file.open(QIODevice::WriteOnly) && file.write(text) == text.size());
}

/** files.txt of what is in the folder. */
void list(const Path& folder)
{
    QByteArray lines;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder))
    {
        if (!entry.is_regular_file()) { continue; }
        lines += QByteArray::fromStdString(digest(entry.path()) + ' ' + entry.path().lexically_relative(folder).generic_string()) + '\n';
    }
    write(folder / ListFile, lines);
}

State state(const char* text) { return parseState(text); }

} // namespace

class TestCoreUpdate : public QObject
{
    Q_OBJECT

private slots:
    void knowsVersions()
    {
        for (const char* good : { "2.1.0", "0.0.1", "10.200.3000" }) { QVERIFY2(isVersion(good) && isFolderName(good), good); }
        for (const char* bad : { "", "2", "2.1", "2.1.0.4", "v2.1.0", "2.1.0-beta", "2.1.0 ", " 2.1.0", "2..0", "2.1.", "-2.1.0", "2.1.0/..", "1234567.0.0" })
        {
            QVERIFY2(!isVersion(bad) && !isFolderName(bad), bad);
        }
        QVERIFY(isFolderName("2.1.0_2") && isFolderName("2.1.0_9") && !isVersion("2.1.0_2"));
        for (const char* bad : { "2.1.0_", "2.1.0_1", "2.1.0_10", "2.1.0_2/", "..", "plugins", "2.1.0_a" }) { QVERIFY2(!isFolderName(bad), bad); }
        QCOMPARE(versionOf("2.1.0_2"), std::string("2.1.0"));
        QCOMPARE(compareNumbers("2.10.0", "2.9.9"), 1);
        QCOMPARE(compareNumbers("2.1.0_2", "2.1.0"), 0);
        QCOMPARE(compareNumbers("2.0.9", "2.1.0"), -1);
    }

    void readsAndWritesTheState()
    {
        const State full { "2.1.0_2", "2.0.3", "2.0.9", "2.2.0", "2.0.9", 1 };
        QCOMPARE(state(formatState(full).c_str()), full);
        QCOMPARE(state(formatState(State()).c_str()), State());
        // Cut off at any place: a line that is not whole does not count, so there is never half a version.
        const std::string text = formatState(full);
        for (std::size_t length = 0; length < text.size(); ++length)
        {
            const State part = parseState(std::string_view(text).substr(0, length));
            QVERIFY(part.current.empty() || part.current == full.current);
            QVERIFY(part.before.empty() || part.before == full.before);
        }
        QCOMPARE(state("current ..\nbefore C:\\x\nfailed 2.1\ntries 11\nlater word\nnonsense\n"), State());
        QCOMPARE(state("current 2.1.0\nlater word\ntries 2\n").tries, 2);
    }

    void triesTwiceAndGoesBack()
    {
        State now = afterInstalling(state("current 2.0.3\n"), "2.1.0", false);
        QCOMPARE(now, state("current 2.1.0\nbefore 2.0.3\ntries 0\n"));
        now = nextStart(now, false);
        QCOMPARE(now.tries, 1);
        QCOMPARE(nextStart(now, true), now);                // An impatient second click is no try.
        now = nextStart(now, false);
        QCOMPARE(now.tries, 2);
        QCOMPARE(now.current, std::string("2.1.0"));
        now = nextStart(now, false);
        QCOMPARE(now, state("current 2.0.3\nfailed 2.1.0\n"));
        QVERIFY(now.refuses("2.1.0") && !now.refuses("2.1.1") && !now.refuses("") && !State().refuses(""));
        QCOMPARE(nextStart(now, false), now);
        // Nothing to go back to: it goes on trying.
        QCOMPARE(nextStart(state("current 2.1.0\ntries 2\n"), false).current, std::string("2.1.0"));
        // One that has run well is not counted.
        QCOMPARE(nextStart(state("current 2.1.0\nbefore 2.0.3\n"), false), state("current 2.1.0\nbefore 2.0.3\n"));
    }

    void keepsOneThatHasRunWell()
    {
        // 2.2.0 comes before 2.1.0 has shown anything: 2.0.3 stays the spare one.
        QCOMPARE(afterInstalling(state("current 2.1.0\nbefore 2.0.3\ntries 1\n"), "2.2.0", false), state("current 2.2.0\nbefore 2.0.3\ntries 0\n"));
        // The first one ever has nothing before it, so there is nothing to try.
        QCOMPARE(afterInstalling(State(), "2.1.0", true), state("current 2.1.0\n"));
        // An older one by hand is what the user wants, so the newer one does not come back by itself.
        const State older = afterInstalling(state("current 2.1.0\nbefore 2.0.9\n"), "2.0.3", true);
        QCOMPARE(older, state("current 2.0.3\nbefore 2.1.0\nunwanted 2.1.0\ntries 0\n"));
        QVERIFY(older.refuses("2.1.0"));
        // And what failed may be tried once more by hand.
        QVERIFY(!afterInstalling(state("current 2.0.3\nfailed 2.1.0\n"), "2.1.0", true).refuses("2.1.0"));
    }

    void changesTheStateInOneStep()
    {
        QTemporaryDir folder;
        const Path root = folder.path().toStdString();
        QCOMPARE(readState(root), State());
        QVERIFY(changeState(root, [](State& now) { now.current = "2.1.0"; return true; }));
        QVERIFY(!changeState(root, [](State& now) { now.current = "2.2.0"; return false; }));
        QCOMPARE(readState(root).current, std::string("2.1.0"));
        QVERIFY(!std::filesystem::exists(root / "state.new"));
#ifndef Q_OS_WIN
        // Full or without rights: the old one stays as it is.
        if (::geteuid() == 0) { return; }
        std::filesystem::permissions(root, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
        QVERIFY(!changeState(root, [](State& now) { now.current = "2.2.0"; return true; }));
        QCOMPARE(readState(root).current, std::string("2.1.0"));
        std::filesystem::permissions(root, std::filesystem::perms::owner_all);
#endif
    }

    void listsDoNotLeadOut()
    {
        QTemporaryDir folder;
        const Path file = Path(folder.path().toStdString()) / ListFile;
        const QByteArray hash(64, 'a');
        write(file, hash + " bin/comms-hub\n" + hash + " licenses/a b.txt\n");
        QCOMPARE(readList(file)->size(), std::size_t(2));
        for (const char* bad : { "", "/etc/passwd", "../x", "a/../../x", "a//b", "a/", ".", "a/./b", "C:x", "C:/x", "a\\b", "a:stream", "\xc3\xa4", "a\tb" })
        {
            write(file, hash + " good\n" + hash + ' ' + bad + '\n');
            QVERIFY2(!readList(file), bad);
        }
        write(file, hash + " good");                        // Cut off.
        QVERIFY(!readList(file));
        write(file, QByteArray(63, 'a') + " good\n");
        QVERIFY(!readList(file));
        write(file, {});
        QVERIFY(!readList(file));
    }

    void removesOnlyWhatIsListed()
    {
        QTemporaryDir folder;
        const Path root = Path(folder.path().toStdString()) / "2.1.0";
        write(root / "comms-hub.dll", "program");
        write(root / "plugins/tls/one.dll", "one");
        list(root);
        QVERIFY(isWhole(root, digest));
        QVERIFY(!hasForeignFiles(root));
        write(root / "plugins/tls/one.dll", "ONE");
        QVERIFY(!isWhole(root, digest));
        std::filesystem::remove(root / "plugins/tls/one.dll");
        QVERIFY(!isWhole(root, digest));

        write(root / "data/mine.txt", "the user's");
        QVERIFY(hasForeignFiles(root));
        QVERIFY(!removeVersion(root, "comms-hub.dll"));     // The folder stays because of it.
        QVERIFY(std::filesystem::exists(root / "data/mine.txt") && !std::filesystem::exists(root / "plugins"));

        // Never finished. The early list knows what may be there.
        const Path part = Path(folder.path().toStdString()) / "2.2.0";
        write(part / "comms-hub.dll", "program");
        list(part);
        std::filesystem::rename(part / ListFile, part / EarlyListFile);
        QVERIFY(!isWhole(part, digest));
        QVERIFY(removeVersion(part, "comms-hub.dll"));
        QVERIFY(!std::filesystem::exists(part));
    }

#ifndef Q_OS_WIN
    /** A link in the folder leads to the user's own files, and the list names them as if they lay here. */
    void removesNothingBehindALink()
    {
        const QTemporaryDir folder;
        const Path root = Path(folder.path().toStdString()) / "2.1.0";
        const Path mine = Path(folder.path().toStdString()) / "mine";
        for (const Path& file : { mine / "keep.txt", mine / "deep/keep.txt", root / "bin/comms-hub", root / "out/keep.txt", root / "out/deep/keep.txt" })
        {
            write(file, "text");
        }
        list(root);
        std::filesystem::remove_all(root / "out");
        std::filesystem::create_directory_symlink(mine, root / "out");
        QVERIFY(!removeVersion(root, "bin/comms-hub"));
        QVERIFY(!std::filesystem::exists(root / "bin/comms-hub"));
        QVERIFY(!removeVersion(root, "out/keep.txt"));      // The one that goes first is no exception.
        QVERIFY(std::filesystem::exists(mine / "keep.txt") && std::filesystem::exists(mine / "deep/keep.txt"));
    }

    // The rest starts this test program itself, as the program of an archive. See main() for what it does there.
    void init()
    {
        m_folder = std::make_unique<QTemporaryDir>();
        m_root = Path(m_folder->path().toStdString()) / "comms-hub-native";
        m_hidden = Path(m_folder->path().toStdString()) / ".comms-hub-native.update";
    }

    void takesAPreparedVersion()
    {
        make(m_root, "archive\n");
        QCOMPARE(start(), u"old"_s);
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        QCOMPARE(start(), u"new 1"_s);                      // Already the new one, at the path of the old one.
        QCOMPARE(start(), u"new 2"_s);
        QCOMPARE(readText(m_hidden / "name"), std::string("old"));
        QCOMPARE(start(), u"old"_s);                        // Two starts without a word from it.
        QCOMPARE(readState(m_root).failed, std::string("9.1.0"));
        QCOMPARE(readText(m_hidden / "name"), std::string("new"));
        QCOMPARE(start(), u"old"_s);                        // And that one does not come again.
    }

    void staysWithOneThatRunsWell()
    {
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        QCOMPARE(start({ u"--well"_s }), u"new 1"_s);
        for (int i = 0; i < 4; ++i) { QCOMPARE(start(), u"new"_s); }
    }

    void leavesOneThatNoLongerStarts()
    {
        // It did when it was prepared. Now it could not count its own tries, so nobody would ever bring the old one back.
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        write(m_hidden / "bin/tst_core_update", "#!/bin/sh\nexit 127\n"); // As when a library is missing.
        QCOMPARE(start(), u"old"_s);
        QCOMPARE(readText(m_root / "name"), std::string("old"));
        QCOMPARE(readState(m_root).failed, std::string("9.1.0"));
        QVERIFY(readState(m_root).told.empty());            // The user hears of it, once.
        QCOMPARE(start(), u"old"_s);
    }

    void whatEndsItFromOutsideIsNotItsFault_data()
    {
        QTest::addColumn<QByteArray>("signal");
        QTest::addColumn<bool>("isItsFault");
        QTest::newRow("no memory left") << QByteArray("KILL") << false;
        QTest::newRow("the user logs out") << QByteArray("TERM") << false;
        QTest::newRow("a crash") << QByteArray("SEGV") << true;
        QTest::newRow("a failed check of its own") << QByteArray("ABRT") << true;
    }

    void whatEndsItFromOutsideIsNotItsFault()
    {
        QFETCH(const QByteArray, signal);
        QFETCH(const bool, isItsFault);
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        write(m_hidden / "bin/tst_core_update", "#!/bin/sh\nkill -" + signal + " $$\n");
        QCOMPARE(start(), u"old"_s);
        QCOMPARE(readState(m_root).failed, isItsFault ? std::string("9.1.0") : std::string());
        std::filesystem::remove_all(m_hidden);
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        QCOMPARE(start(), isItsFault ? u"old"_s : u"new 1"_s); // The next start asks it again.
    }

    void goesBackOnlyToTheVersionBefore()
    {
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        QCOMPARE(start(), u"new 1"_s);
        for (const char* other : { "", "current 9.2.0\nbefore 9.1.0\ntries 0\n" }) // Half unpacked, and one more that is prepared.
        {
            write(m_hidden / StateFile, other);
            for (int i = 0; i < 4; ++i) { QCOMPARE(start(), u"new 2"_s); }
        }
        write(m_hidden / StateFile, "current 9.0.0\n");
        QCOMPARE(start(), u"old"_s);
    }

    void triesNothingThatItCannotCount()
    {
        if (::geteuid() == 0) { QSKIP("root may write everywhere"); }
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        QCOMPARE(start(), u"new 1"_s);
        // As with a full disk: one that crashes each time would be started for ever.
        std::filesystem::permissions(m_root, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
        QCOMPARE(start(), u"old"_s);
        QCOMPARE(start(), u"old"_s);
        std::filesystem::permissions(m_hidden, std::filesystem::perms::owner_all);
    }

    void startsTheRealOneFromTheOtherFolder()
    {
        // Of two starts at once, the slower one finds itself in the folder that the other has just put aside.
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        QCOMPARE(start(), u"new 1"_s);
        QProcess late;
        late.start(QString::fromStdString((m_hidden / "bin/tst_core_update").string()), QStringList());
        QVERIFY(late.waitForFinished());
        QCOMPARE(late.readAllStandardOutput().trimmed(), QByteArray("new 2"));
    }

    void goesBackAtOnce()
    {
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        QCOMPARE(start({ u"--give-up"_s }), u"new 1"_s);
        QCOMPARE(start(), u"old"_s);
    }

    void aStartThatSaysNothingIsNoTry()
    {
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        for (int i = 0; i < 5; ++i) { QCOMPARE(start({ u"--nothing"_s }), u"new 1"_s); }
    }

    void leavesARunningOneAlone()
    {
        make(m_root, "archive\n");
        QProcess first;
        startHelper(first, program(), { u"--wait"_s });
        QVERIFY(first.waitForReadyRead());
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        QCOMPARE(start(), u"old"_s);
        first.kill();                                       // Also after a crash.
        QVERIFY(first.waitForFinished());
        QCOMPARE(start(), u"new 1"_s);
    }

    void takesNothingElse_data()
    {
        QTest::addColumn<QByteArray>("prepared");
        QTest::addColumn<QByteArray>("how");
        const QByteArray good = "current 9.1.0\nbefore 9.0.0\ntries 0\n";
        QTest::newRow("not finished") << QByteArray() << QByteArray("archive\n");
        QTest::newRow("older") << QByteArray("current 8.9.0\nbefore 9.0.0\ntries 0\n") << QByteArray("archive\n");
        QTest::newRow("for another version") << QByteArray("current 9.1.0\nbefore 8.0.0\ntries 0\n") << QByteArray("archive\n");
        QTest::newRow("tried already") << QByteArray("current 9.1.0\nbefore 9.0.0\ntries 1\n") << QByteArray("archive\n");
        QTest::newRow("no version") << QByteArray("current ..\nbefore 9.0.0\ntries 0\n") << QByteArray("archive\n");
        QTest::newRow("a package") << good << QByteArray("deb\n");
        QTest::newRow("built by somebody") << good << QByteArray();
    }

    void takesNothingElse()
    {
        QFETCH(const QByteArray, prepared);
        QFETCH(const QByteArray, how);
        make(m_root, how);
        prepare(prepared);
        QCOMPARE(start(), u"old"_s);
    }

    void takesNothingFromOthers()
    {
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        std::filesystem::permissions(m_hidden, std::filesystem::perms::all);
        QCOMPARE(start(), u"old"_s);
        std::filesystem::permissions(m_hidden, std::filesystem::perms::owner_all);
        const Path other = m_hidden.string() + "-other";
        std::filesystem::rename(m_hidden, other);
        std::filesystem::create_directory_symlink(other, m_hidden);
        QCOMPARE(start(), u"old"_s);
    }

    void doesNotTakeTheUsersFilesAway()
    {
        make(m_root, "archive\n");
        prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n");
        write(m_root / "data/settings.json", "{}");         // --profile-dir ./data, say.
        QCOMPARE(start(), u"old"_s);
        std::filesystem::remove_all(m_root / "data");
        QCOMPARE(start(), u"new 1"_s);
    }

    void startsAWholeOneAtEveryMoment()
    {
        // Two hundred starts while others exchange the folders back and forth: each finds a program that answers.
        make(m_root, "archive\n");
        QList<QProcess*> running;
        for (int i = 0; i < 60; ++i)
        {
            if (readState(m_root).current.empty()) { prepareIfMissing(); }
            auto* one = new QProcess(this);
            one->start(program(), i % 3 == 0 ? QStringList { u"--give-up"_s } : QStringList());
            running.append(one);
            if (running.size() < 4) { continue; }
            QProcess* const oldest = running.takeFirst();
            QVERIFY(oldest->waitForFinished());
            const QByteArray said = oldest->readAllStandardOutput();
            QVERIFY2(said.startsWith("old") || said.startsWith("new"), said + oldest->errorString().toUtf8());
        }
        for (QProcess* one : running) { QVERIFY(one->waitForFinished()); QVERIFY(!one->readAllStandardOutput().isEmpty()); }
        const std::string visible = readText(m_root / "name").value_or("");
        QVERIFY(visible == "old" || visible == "new");
    }

private:
    QString program() const { return QString::fromStdString((m_root / "bin/tst_core_update").string()); }

    void make(const Path& root, const QByteArray& how, const QByteArray& name = "old")
    {
        std::filesystem::create_directories(root / "bin");
        std::filesystem::permissions(root, std::filesystem::perms::owner_all);
        std::filesystem::copy_file("/proc/self/exe", root / "bin/tst_core_update");
        if (!how.isEmpty()) { write(root / "bin/package.txt", how); }
        write(root / "name", name);
        list(root);
    }

    void prepare(const QByteArray& state)
    {
        make(m_hidden, "archive\n", "new");
        write(m_hidden / StateFile, state);
    }

    void prepareIfMissing()
    {
        if (!std::filesystem::exists(m_hidden)) { prepare("current 9.1.0\nbefore 9.0.0\ntries 0\n"); }
    }

    /** What the program says that has started in the end. */
    QString start(const QStringList& arguments = {}) const
    {
        QProcess process;
        process.start(program(), arguments);
        return process.waitForFinished() ? QString::fromUtf8(process.readAllStandardOutput()).trimmed() : u"no answer: "_s + process.errorString();
    }

    std::unique_ptr<QTemporaryDir> m_folder;
    Path m_root;
    Path m_hidden;
#endif
};

#ifndef Q_OS_WIN
namespace
{

/** The program in the folder of an archive. It says which one it is, and how many tries are counted. */
int playProgram(int argc, char** argv, const Path& root)
{
    if (argc > 1 && std::string_view(argv[1]) == "--version") { return 0; }
    const std::string name = readText(root / "name").value_or("");
    startWhatCounts(argv, name == "new" ? "9.1.0" : "9.0.0");
    const State now = readState(root);
    std::printf(now.isOnTrial() ? "%s %d\n" : "%s\n", name.c_str(), now.tries);
    std::fflush(stdout);
    const std::string_view wish = argc > 1 ? argv[1] : "";
    if (wish == "--well") { ranWell(); }
    if (wish == "--give-up") { giveUp(); }
    if (wish == "--nothing") { saidNothing(); }
    if (wish == "--wait") { ::pause(); }
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    std::error_code error;
    const Path root = std::filesystem::read_symlink("/proc/self/exe", error).parent_path().parent_path();
    if (std::filesystem::exists(root / "name", error)) { return playProgram(argc, argv, root); }
    QCoreApplication app(argc, argv);
    TestCoreUpdate test;
    return QTest::qExec(&test, argc, argv);
}
#else
QTEST_GUILESS_MAIN(TestCoreUpdate)
#endif
#include "tst_core_update.moc"
