/**
 * @file tst_vault_sealed.cpp
 * @brief A profile that is one encrypted file while its app sleeps: whatever ends the program or the PC on the way, all of it comes back.
 *
 * The program that is ended is this one, once more. It ends itself right at the step it is told, with all of its threads. What a
 * PC that goes off leaves behind is made by hand: Windows had the names, times and lengths on the disk by then, but not yet the contents.
 */
#include "Helper.h"
#include "InTheWay.h"
#include "vault/SealedProfile.h"
#include "vault/VaultFile.h"

#include <QDirIterator>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtTest>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <thread>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace hub;
using namespace Qt::StringLiterals;
using Outcome = SealedProfile::Outcome;
using Step = SealedProfile::Step;

namespace
{

#ifdef Q_OS_WIN
constexpr auto WorkSwitch = "--work"_L1;
constexpr auto HoldSwitch = "--hold"_L1;
#endif
constexpr int Killed = 77;

constexpr auto Marker = "sign-in-of-somebody"_L1;
const QString Cookies = u"Network/Cookies"_s;
const QString Cached = u"Cache/Cache_Data/f_00000"_s;
const QString Store = u"Service Worker/CacheStorage/0d39ef674af08aa557586a7c2e2cd2c8aa3cd4e0/47cfa48a-d2c5-42f3-861b-e124eb7595b7"_s;
const QString Compiled = u"Code Cache/js/c1cc6f066e2892fc_0"_s;

struct Thing
{
    QByteArray bytes;
    disk::Time changed = 0;
    bool isFolder = false;
    bool operator==(const Thing&) const = default;
};
/** Everything below a folder, by name. */
using Tree = QMap<QString, Thing>;

disk::Path pathOf(const QString& path) { return disk::Path(QFileInfo(path).filesystemFilePath()); }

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

Tree treeOf(const QString& folder)
{
    std::vector<disk::Entry> found;
    Tree tree;
    if (disk::list(pathOf(folder), found) != 0) { return tree; }
    for (const disk::Entry& entry : found)
    {
        const QString name = QString::fromStdU16String(entry.name.generic_u16string());
        tree.insert(name, { entry.isFolder ? QByteArray() : read(folder + u'/' + name), entry.changed, entry.isFolder });
    }
    return tree;
}

/** Without what Edge makes anew. */
Tree lasting(Tree tree)
{
    tree.removeIf([](Tree::iterator it) { return SealedProfile::isCode(pathOf(it.key())); });
    return tree;
}

QByteArray noise(qsizetype bytes, quint32 seed)
{
    std::vector<quint32> numbers(std::size_t(bytes / 4 + 1));
    QRandomGenerator(seed).fillRange(numbers.data(), qsizetype(numbers.size()));
    return QByteArray(reinterpret_cast<const char*>(numbers.data()), bytes);
}

/** The host of our cookie. What the browser has made by itself has none. */
const QByteArray Mark(MarkHost.data(), MarkHost.size());

/** As Edge leaves it, in small. */
QMap<QString, QByteArray> someFiles(const QByteArray& account, bool isSmall)
{
    const QByteArray secret = QByteArray(Marker.data(), Marker.size()) + ' ' + account;
    QMap<QString, QByteArray> files {
        { Cookies, "SQLite format 3 " + secret + noise(9000, 1) + Mark }, { u"Network/Cookies-journal"_s, {} }, { u"Preferences"_s, "{}" },
        { u"Local Storage/leveldb/CURRENT"_s, "MANIFEST-000001\n" }, { u"Local Storage/leveldb/000003.log"_s, secret + noise(40'000, 2) },
        { u"Cache/Cache_Data/index"_s, noise(3000, 3) }, { Cached + u"1"_s, secret + noise(20'000, 4) }, { Cached + u"2"_s, noise(1'300'000, 5) },
        { Store + u"/821ac2799954061e_0"_s, secret + noise(5000, 6) }, { Store + u"/index-dir/the-real-index"_s, noise(200, 7) },
        { u"Service Worker/ScriptCache/f1cdccba37924bda_0"_s, noise(700, 8) }, { Compiled, noise(8000, 9) },
    };
    if (isSmall) { return files; }
    for (int i = 0; i < 60; ++i) { files.insert(Cached + u"%1"_s.arg(100 + i), noise(i * 811, quint32(100 + i))); }
    for (int i = 0; i < 6; ++i)
    {
        files.insert(u"IndexedDB/https_a_0.indexeddb.leveldb/00000%1.ldb"_s.arg(i), noise(SealedFile::PieceBytes - 3 + i, quint32(i)));
    }
    files.insert(u"IndexedDB/https_a_0.indexeddb.blob/1/00/3"_s, noise(5 * 1024 * 1024 + 17, 10));
    files.insert(u"GPUCache/data_0"_s, noise(900, 11));
    files.insert(u"Ünïcode ✓/файл"_s, secret);
    files.insert(u"deep/"_s + QString(120, u'd') + u'/' + QString(120, u'e') + u"/file"_s, secret); // Past the 260 letters of Windows.
    return files;
}

bool lay(const QString& folder, const QByteArray& account, bool isSmall = false)
{
    const auto files = someFiles(account, isSmall);
    for (const auto& [path, bytes] : files.asKeyValueRange()) { if (!write(folder + u'/' + path, bytes)) { return false; } }
    if (!QDir().mkpath(folder + u"/blob_storage/empty"_s)) { return false; }
    // Long ago, each at another time.
    std::vector<disk::Entry> found;
    if (disk::list(pathOf(folder), found) != 0) { return false; }
    const disk::Time now = found.front().changed;
    disk::Time ago = now / 100;
    for (const disk::Entry& entry : found) { if (disk::setTime(pathOf(folder) / entry.name, now - (ago += 10'000)) != 0) { return false; } }
    return true;
}

MasterKeys keysOf(int byte, std::uint32_t id = 1)
{
    MasterKeys keys(1);
    keys[0].id = id;
    std::memset(keys[0].key.data(), byte, SecretKey::Bytes);
    return keys;
}

[[noreturn]] void endAtOnce(int code)
{
#ifdef Q_OS_WIN
    TerminateProcess(GetCurrentProcess(), UINT(code));
    std::abort();                                           // It does not come back.
#else
    ::_exit(code);
#endif
}

#ifdef Q_OS_WIN
bool isWine() { return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr; }
#endif

bool hasLinks()
{
#ifdef Q_OS_WIN
    return !isWine();
#else
    return true;
#endif
}

/** Anybody may make one of a folder, on Windows as a junction. */
bool link(const QString& place, const QString& target)
{
#ifdef Q_OS_WIN
    QProcess shell;
    shell.setNativeArguments(u"/c mklink /J \"%1\" \"%2\""_s.arg(QDir::toNativeSeparators(place), QDir::toNativeSeparators(target)));
    shell.start(u"cmd.exe"_s);
    return shell.waitForFinished() && shell.exitCode() == 0;
#else
    return QFile::link(target, place);
#endif
}

SealedProfile::Places placesIn(const QString& folder) { return { folder + u"/profiles/mail"_s, folder + u"/vault/mail"_s }; }

/** The cookies of a profile that the browser has made anew. */
bool makeEmpty(const QString& folder) { return write(folder + u'/' + Cookies, "SQLite format 3 " + noise(9000, 20)); }

/** Has a file for himself alone, wherever it is moved to meanwhile: nobody else can even read it. Not root. */
class Alone
{
public:
#ifdef Q_OS_WIN
    explicit Alone(const QString& path) : m_file(CreateFileW(pathOf(path).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr)) {}
    ~Alone() { CloseHandle(m_file); }
    bool isThere() const { return m_file != INVALID_HANDLE_VALUE; }

private:
    const HANDLE m_file;
#else
    explicit Alone(const QString& path) : m_file(::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC)) { ::fchmod(m_file, 0); }
    ~Alone() { ::fchmod(m_file, 0600); ::close(m_file); }
    bool isThere() const { return m_file != -1; }

private:
    const int m_file;
#endif
    Q_DISABLE_COPY_MOVE(Alone)
};

} // namespace

class tst_vault_sealed : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void comesBackAsItWas();
    void leavesNothingToFind();
    void canEndAnywhere_data();
    void canEndAnywhere();
    void neverTakesHalfAFolder();
    void canEndAgainAndAgain();
    void canBeStoppedAnywhere();
    void readsWhatItHasWritten();
    void notWrittenYetWhenThePcWentOff_data();
    void notWrittenYetWhenThePcWentOff();
    void leavesTheChangesOfTheBrowserAlone();
    void prefersWhatAnOlderVersionHasLeft();
    void aFolderWithoutCookiesHidesNothing();
    void whatTheBrowserMakesByItselfHidesNothing_data();
    void whatTheBrowserMakesByItselfHidesNothing();
    void neverPutsAnEmptyOneInThePlaceOfTheRightOne_data();
    void neverPutsAnEmptyOneInThePlaceOfTheRightOne();
    void norWhenSomebodyLetsGoInBetween_data();
    void norWhenSomebodyLetsGoInBetween();
    void norWhenNobodyCanTell_data();
    void norWhenNobodyCanTell();
    void anOldRestNeverTakesThePlaceOfANewerOne_data();
    void anOldRestNeverTakesThePlaceOfANewerOne();
    void neverGoesBackFromANewerOne();
    void goesBackWhereverItIsEnded_data();
    void goesBackWhereverItIsEnded();
    void whatAnEarlierOneHasLeftCounts();
    void goesOnWhereItCouldNotGoBack_data();
    void goesOnWhereItCouldNotGoBack();
    void aNewSignInDoesNotLoseToTheOldOne();
    void saysThatSomethingIsLeft();
    void seesOurCookieWhereverItLies_data();
    void seesOurCookieWhereverItLies();
    void whoeverReadsTheCookiesIsWaitedFor();
    void anOldFileNeverWins();
    void somebodyElseHasIt();
    void refusesWhatWasChanged();
    void knowsItsEnd();
    void neverTouchesWhatNeedsAnotherKey();
    void noRoom();
    void whatCannotBeKeptStays();
    void linksLeadNowhere_data();
    void linksLeadNowhere();
    void neverWritesThroughALink();
    void aProfileElsewhereStaysThere();
    void theProfilesAreOnAnotherDisk();
    void aBrokenDiskIsNoReasonToWait();
    void aFileThatMayNotBeWritten();
    void waitsForAVirusScanner();
    void goesBackToTheOneBefore();
    void goesBackAgainOnceItHasWorked();
    void goesBackLaterWhateverIsInTheWay();
    void settlesOnlyWhatIsInTheFile();
    void whateverIsLeftIsSaidAndGoes_data();
    void whateverIsLeftIsSaidAndGoes();
    void whatNeverGotItsPlaceIsSaid();
    void anEmptyFolderIsNoReasonToWarn();
    void saysThatItWasWrittenForNothing();
    void remembersWhatTakesLong();
    void forgetsEverything();
    void needsNoKeyForWhatIsClear();
    void knowsWhatIsWrittenOnce();
    void isGivenBack();
    void isNotGivenBackWhenItIsNotTheSame();
    void whatWasInTheClearIsNotUndone();
    void comesBackThoughTheFolderAroundItIsGone();

private:
    QString live(const QString& name = {}) const { return placesIn(m_folder->path()).folder + (name.isEmpty() ? name : u'/' + name); }
    QString beside(const char* ending) const { return placesIn(m_folder->path()).beside + QLatin1StringView(ending); }
    QStringList namesBeside() const
    {
        QStringList names = QDir(m_folder->filePath(u"vault"_s)).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
        names.removeAll(u"mail.slow"_s);                    // That is up to the machine.
        return names;
    }
    SealedProfile profile() const { return SealedProfile(placesIn(m_folder->path()), keysOf(5)); }
    /** As the next start of the program does it. */
    void startAgain(const Tree& expected);
    /** Starts this program once more, which ends itself at the given step. 0: it got through. */
    int work(const QString& role, int last) const;

    std::unique_ptr<QTemporaryDir> m_folder;
};

/** In the program that is ended. */
static int workIt(const QStringList& words)
{
    const int last = words.value(2).toInt();
    std::atomic<int> count = 0;
    SealedProfile one(placesIn(words.value(0)), keysOf(5));
    if (words.value(1) == "empty"_L1 && (one.getBack().outcome != Outcome::Done || !makeEmpty(placesIn(words.value(0)).folder))) { return 1; }
    one.reached = [&](Step) { if (++count == last) { endAtOnce(Killed); } };
    if (words.value(1) == "tidy"_L1) { one.tidy(); return 0; }
    if (words.value(1) == "settle"_L1)
    {
        const Outcome outcome = one.getBack().outcome;
        one.settle();
        return outcome == Outcome::Done ? 0 : 1;
    }
    if (words.value(1) == "goback"_L1) { return one.goBack() == Outcome::Done ? 0 : 1; }
    if (words.value(1) == "give"_L1) { return one.giveBack().outcome == Outcome::Done ? 0 : 1; }
    if (words.value(1) == "undo"_L1)
    {
        const Outcome outcome = one.giveBack().outcome;
        one.undoGiveBack();
        return outcome == Outcome::Done ? 0 : 1;
    }
    return (words.value(1) == "back"_L1 ? one.getBack() : one.putAway()).outcome == Outcome::Done ? 0 : 1;
}

int tst_vault_sealed::work(const QString& role, int last) const
{
    const QStringList words { m_folder->path(), role, QString::number(last) };
#ifdef Q_OS_WIN
    // Not a QProcess: in Wine, one in a few hundred crashes Qt when its program ends, and here are hundreds.
    const QStringList all = QStringList { QDir::toNativeSeparators(QCoreApplication::applicationFilePath()), WorkSwitch } + words;
    std::wstring line = u"\"%1\""_s.arg(all.join("\" \""_L1)).toStdWString();
    STARTUPINFOW how {};
    how.cb = sizeof how;
    PROCESS_INFORMATION child {};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &how, &child)) { return -1; }
    DWORD code = DWORD(-1);
    const bool hasEnded = WaitForSingleObject(child.hProcess, 60'000) == WAIT_OBJECT_0 && GetExitCodeProcess(child.hProcess, &code);
    if (!hasEnded) { TerminateProcess(child.hProcess, 1); }
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return hasEnded ? int(code) : -1;
#else
    const pid_t child = ::fork();                           // Far quicker than a new program, and there are hundreds of them.
    if (child == 0) { ::_exit(workIt(words)); }
    int status = 0;
    return child > 0 && ::waitpid(child, &status, 0) == child && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

void tst_vault_sealed::init()
{
    m_folder = std::make_unique<QTemporaryDir>();
    QVERIFY(m_folder->isValid() && QDir().mkpath(m_folder->filePath(u"vault"_s)) && QDir().mkpath(m_folder->filePath(u"profiles"_s)));
}

void tst_vault_sealed::startAgain(const Tree& expected)
{
    SealedProfile next = profile();
    next.tidy();
    const SealedProfile::Result result = next.getBack();
    QVERIFY2(result.outcome == Outcome::Done, qPrintable(result.why));
    QVERIFY(!next.needsGettingBack());
    const Tree now = lasting(treeOf(live()));
    QCOMPARE(now.keys(), expected.keys());
    for (const auto& [name, thing] : expected.asKeyValueRange()) { QVERIFY2(now[name] == thing, qPrintable(name)); }
    next.settle();
    QVERIFY(next.isSettled());
    QVERIFY2(namesBeside().isEmpty(), qPrintable(namesBeside().join(u' ')));
}

void tst_vault_sealed::comesBackAsItWas()
{
    QVERIFY(lay(live(), "mail"));
    const Tree before = treeOf(live());
    QCOMPARE(before.size(), 107);
    using Flush = SealedProfile::Flush;
    // The first one is what the program does.
    const std::vector<SealedProfile::Way> ways { {}, { 1, Flush::Lasting }, { 1, Flush::Nothing }, { 16, Flush::Everything } };
    for (const SealedProfile::Way& way : ways)
    {
        SealedProfile one = profile();
        one.way = way;
        QVERIFY(!one.needsGettingBack() && one.isInTheClear() && !one.isSealed());
        QCOMPARE(one.putAway().outcome, Outcome::Done);
        QVERIFY(!QFileInfo::exists(live()));
        QVERIFY(one.needsGettingBack() && !one.isInTheClear() && one.isSealed());
        QCOMPARE(namesBeside(), QStringList({ u"mail.code"_s, u"mail.sealed"_s }));

        QCOMPARE(one.getBack().outcome, Outcome::Done);
        QVERIFY(!one.needsGettingBack() && one.isInTheClear() && !one.isSealed() && !one.isSettled());
        QCOMPARE(treeOf(live()), before);                   // The times of the folders, too: Chromium looks at them.
        QCOMPARE(namesBeside(), QStringList { u"mail.open"_s });
        QCOMPARE(one.cost().files, 80);
        QVERIFY(one.cost().all > 0 && one.cost().bytes > 11'000'000);
        QCOMPARE(one.cost().handingOver > 0, way.flush != Flush::Nothing);
        QCOMPARE(one.getBack().outcome, Outcome::Done);     // Once more does no harm.
        one.settle();
        QCOMPARE(namesBeside(), QStringList());
        QCOMPARE(treeOf(live()), before);
    }

    // One that was never opened.
    SealedProfile none({ m_folder->filePath(u"profiles/none"_s), m_folder->filePath(u"vault/none"_s) }, keysOf(5));
    QVERIFY(!none.needsGettingBack());
    none.tidy();
    QCOMPARE(none.putAway().outcome, Outcome::NotNow);
    QCOMPARE(none.getBack().outcome, Outcome::Done);
    none.settle();
    QCOMPARE(namesBeside(), QStringList());
}

void tst_vault_sealed::leavesNothingToFind()
{
    const auto finds = [this](const QByteArray& text)
    {
        int files = 0;
        QDirIterator it(m_folder->path(), QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
        while (it.hasNext()) { files += read(it.next()).contains(text) ? 1 : 0; }
        return files;
    };
    QVERIFY(lay(live(), "mail"));
    const QByteArray marker(Marker.data(), Marker.size());
    QCOMPARE(finds(marker), 6);
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QCOMPARE(finds(marker), 0);
    QCOMPARE(finds("CacheStorage"), 0);                     // The names are encrypted as well.
    // Twice the same makes two different files.
    const QByteArray first = read(beside(".sealed"));
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    const QByteArray second = read(beside(".sealed"));
    QCOMPARE(first.size(), second.size());
    qsizetype equal = 0;
    for (qsizetype i = 16; i < first.size(); ++i) { equal += first[i] == second[i] ? 1 : 0; }
    QVERIFY(equal < first.size() / 128);
}

void tst_vault_sealed::canEndAnywhere_data()
{
    QTest::addColumn<QString>("role");
    QTest::addColumn<int>("least");                         // Steps. Fewer: the test does not do what it says.
    QTest::newRow("putting away") << u"away"_s << 40;
    QTest::newRow("putting away one that is not settled yet") << u"again"_s << 40;
    QTest::newRow("putting away one that has become empty") << u"empty"_s << 5;
    QTest::newRow("getting back") << u"back"_s << 16;
    QTest::newRow("getting back beside what Edge has made anew") << u"beside"_s << 18;
    QTest::newRow("getting back after the PC went off") << u"repair"_s << 2;
    QTest::newRow("putting away after the PC went off") << u"repair away"_s << 42;
    QTest::newRow("giving back for good") << u"give"_s << 17;
    QTest::newRow("giving back for good one that is not settled yet") << u"give again"_s << 1;
    QTest::newRow("giving back, and undoing that") << u"undo"_s << 34;
}

/** Ended at every step, and then once more at the same one: whatever was left, the next start brings all of it back. */
void tst_vault_sealed::canEndAnywhere()
{
    QFETCH(QString, role);
    QFETCH(int, least);
    const bool isSealed = QStringList({ u"back"_s, u"beside"_s, u"give"_s, u"undo"_s, u"empty"_s }).contains(role);
    int step = 1;
    for (;; ++step)
    {
        QVERIFY(step < 200);
        init();
        QVERIFY(lay(live(), "mail", true));
        if (role != "away"_L1)
        {
            SealedProfile one = profile();
            QCOMPARE(one.putAway().outcome, Outcome::Done);
            if (!isSealed) { QCOMPARE(one.getBack().outcome, Outcome::Done); }
        }
        const bool isRepair = role.startsWith("repair"_L1);
        if (role.endsWith("again"_L1) || isRepair) { QVERIFY(write(live(Cookies), "a newer sign-in " + Mark)); }
        const Tree before = lasting(isSealed ? Tree() : treeOf(live()));
        if (role == "beside"_L1) { QVERIFY(write(live(u"History-journal"_s), "rest")); }
        if (isRepair)
        {
            for (const QString& name : { Cached + u"1"_s, Cached + u"2"_s })
            {
                QVERIFY(write(live(name), QByteArray(before[name].bytes.size(), '\0')));
                QCOMPARE(disk::setTime(pathOf(live(name)), before[name].changed), 0);
            }
        }
        const bool isAway = role.endsWith("away"_L1) || role == "again"_L1;
        const int code = work(isAway ? u"away"_s : role == "undo"_L1 || role == "empty"_L1 ? role : role.startsWith("give"_L1) ? u"give"_s : u"back"_s, step);
        if (code == 0) { break; }
        QCOMPARE(code, Killed);
        if (step % 3 == 0) { work(u"tidy"_s, 1 + step % 5); }
        const int again = step % 2 == 0 ? work(u"back"_s, step % 4 == 0 ? step : 0) : 0;
        QVERIFY2(again == 0 || again == Killed, qPrintable(u"step %1: %2"_s.arg(step).arg(again))); // Not even one try is in vain.
        if (before.isEmpty())
        {
            // What was put away before is known from the way it was laid.
            SealedProfile next = profile();
            next.tidy();
            QCOMPARE(next.getBack().outcome, Outcome::Done);
            const auto files = someFiles("mail", true);
            for (const auto& [name, bytes] : files.asKeyValueRange())
            {
                if (!name.startsWith("Code Cache"_L1)) { QVERIFY2(read(live(name)) == bytes, qPrintable(u"step %1, %2"_s.arg(step).arg(name))); }
            }
            QVERIFY(!QFileInfo::exists(live(u"History-journal"_s)));
            next.settle();
            QCOMPARE(namesBeside(), QStringList());
            continue;
        }
        startAgain(before);
        if (QTest::currentTestFailed()) { qWarning("at step %d", step); return; }
    }
    QVERIFY2(step - 1 >= least, qPrintable(QString::number(step - 1)));
    qInfo("%d steps", step - 1);
}

/** `.rest` was only deleted in part, and then the encrypted file has become `.open`. */
void tst_vault_sealed::neverTakesHalfAFolder()
{
    int halves = 0;
    for (int step = 40; step > 25; --step)
    {
        init();
        QVERIFY(lay(live(), "mail", true));
        const Tree before = lasting(treeOf(live()));
        QCOMPARE(work(u"away"_s, step), Killed);
        if (!QFileInfo::exists(beside(".sealed"))) { break; }
        halves += QFileInfo::exists(beside(".rest")) ? 1 : 0;
        SealedProfile one = profile();
        const qsizetype rest = treeOf(beside(".rest")).size();
        one.clearAway([] { return false; });
        QCOMPARE_GE(treeOf(beside(".rest")).size(), rest - 1); // The cookies always go.
        QVERIFY(QFile::rename(beside(".sealed"), beside(".open")));
        QCOMPARE(one.getBack().outcome, Outcome::Done);
        QVERIFY2(lasting(treeOf(live())) == before, qPrintable(QString::number(step)));
    }
    QVERIFY(halves > 10);
}

/** Many starts in a row, each ended somewhere, with a browser that changes something whenever it gets the profile. */
void tst_vault_sealed::canEndAgainAndAgain()
{
    const quint32 seed = qEnvironmentVariableIsSet("COMMSHUB_TEST_SEED") ? qEnvironmentVariableIntValue("COMMSHUB_TEST_SEED")
                                                                         : QRandomGenerator::global()->bounded(1'000'000);
    qInfo("COMMSHUB_TEST_SEED=%u", seed);
    QRandomGenerator random(seed);
    QVERIFY(lay(live(), "mail", true));
    Tree expected = lasting(treeOf(live()));
    int killed = 0;
    for (int round = 0; round < 40 || (killed <= 8 && round < 200); ++round) // Some seeds end it seldom.
    {
        const QString role = QStringList({ u"away"_s, u"away"_s, u"back"_s, u"back"_s, u"settle"_s, u"tidy"_s })[random.bounded(6)];
        const int code = work(role, 1 + random.bounded(45));
        QVERIFY2(code == 0 || code == Killed || code == 1, qPrintable(u"%1: %2"_s.arg(role).arg(code)));
        killed += code == Killed ? 1 : 0;
        if (random.bounded(3) != 0) { continue; }
        SealedProfile one = profile();
        if (random.bounded(2) == 0) { one.tidy(); }
        const SealedProfile::Result result = one.getBack();
        QVERIFY2(result.outcome == Outcome::Done, qPrintable(result.why));
        const Tree now = lasting(treeOf(live()));
        QVERIFY2(now == expected, qPrintable(u"round %1, %2"_s.arg(round).arg(namesBeside().join(u' '))));
        if (random.bounded(2) == 0)
        {
            const QByteArray news = QByteArray::number(round);
            QVERIFY(write(live(Cookies), "sign-in " + news + ' ' + Mark));
            QVERIFY(write(live(Cached + u'2'), "answer " + news) && write(live(u"Local Storage/leveldb/%1.log"_s.arg(round)), news));
            QVERIFY(round % 4 != 0 || QFile::remove(live(Cached + u'1')) || !expected.contains(Cached + u'1'));
            expected = lasting(treeOf(live()));
        }
        if (random.bounded(3) == 0) { one.settle(); }
    }
    QVERIFY(killed > 8);
    startAgain(expected);
}

/** Somebody wants the app while it is being put away. */
void tst_vault_sealed::canBeStoppedAnywhere()
{
    QVERIFY(lay(live(), "mail", true));
    const Tree before = treeOf(live());
    int stopped = 0;
    for (int last = 1;; ++last)
    {
        int asked = 0;
        SealedProfile one = profile();
        const SealedProfile::Result result = one.putAway([&] { return ++asked < last; });
        const bool isDone = result.outcome == Outcome::Done;
        QVERIFY(isDone || result.outcome == Outcome::Stopped);
        QCOMPARE(one.isSealed(), isDone);
        if (!isDone)
        {
            ++stopped;
            QVERIFY(one.isInTheClear());                    // At once, without getBack().
            QCOMPARE(treeOf(live()), before);
            QCOMPARE(namesBeside(), QStringList());
            continue;
        }
        const bool isAllGone = !QFileInfo::exists(beside(".rest"));
        QCOMPARE(one.getBack().outcome, Outcome::Done);     // Whether it was all deleted or not.
        QCOMPARE(treeOf(live()), before);
        one.settle();
        QCOMPARE(namesBeside(), QStringList());
        if (isAllGone) { break; }
    }
    QVERIFY(stopped > 20);
}

/** Before anything is deleted. */
void tst_vault_sealed::readsWhatItHasWritten()
{
    QVERIFY(lay(live(), "mail", true));
    const Tree before = treeOf(live());
    SealedProfile one = profile();
    one.reached = [this](Step step)
    {
        if (step != Step::Written) { return; }
        QByteArray bytes = read(beside(".new"));
        bytes[bytes.size() / 2] = char(bytes[bytes.size() / 2] ^ 1);
        QVERIFY(write(beside(".new"), bytes));
    };
    QCOMPARE(one.putAway().outcome, Outcome::Failed);
    QCOMPARE(treeOf(live()), before);
    QCOMPARE(namesBeside(), QStringList());
}

void tst_vault_sealed::notWrittenYetWhenThePcWentOff_data()
{
    QTest::addColumn<QString>("damage");
    QTest::addColumn<bool>("isUsed");
    for (const char* const damage : { "zeroed", "cut", "half zeroed", "missing", "none" })
    {
        QTest::addRow("%s, the browser had begun", damage) << QString::fromLatin1(damage) << true;
        QTest::addRow("%s, the browser had not begun", damage) << QString::fromLatin1(damage) << false;
    }
}

void tst_vault_sealed::notWrittenYetWhenThePcWentOff()
{
    QFETCH(QString, damage);
    QFETCH(bool, isUsed);
    QVERIFY(lay(live(), "mail"));
    {
        SealedProfile one = profile();
        QCOMPARE(one.putAway().outcome, Outcome::Done);
        QCOMPARE(one.getBack().outcome, Outcome::Done);
    }
    if (isUsed)
    {
        QVERIFY(write(live(Cookies), "a newer sign-in " + Mark));
        QVERIFY(write(live(u"Cache/Cache_Data/index"_s), "changed"));
        QVERIFY(write(live(Store + u"/index-dir/the-real-index"_s), "changed"));
    }
    const Tree expected = lasting(treeOf(live()));

    // Everything else was on the disk before the browser got the profile.
    int hurt = 0;
    for (const auto& [name, thing] : expected.asKeyValueRange())
    {
        if (thing.isFolder || damage == "none"_L1 || !SealedProfile::isWrittenOnce(pathOf(name)) || thing.bytes.isEmpty()) { continue; }
        QByteArray bytes = thing.bytes;
        if (damage == "zeroed"_L1) { bytes.fill('\0'); }
        if (damage == "cut"_L1) { bytes.truncate(bytes.size() / 2); }
        if (damage == "half zeroed"_L1) { bytes = bytes.first(bytes.size() / 2).leftJustified(bytes.size(), '\0'); }
        if (damage == "missing"_L1) { QVERIFY(QFile::remove(live(name))); }
        else { QVERIFY(write(live(name), bytes)); }
        ++hurt;
    }
    for (const auto& [name, thing] : expected.asKeyValueRange())
    {
        if (QFileInfo::exists(live(name))) { QCOMPARE(disk::setTime(pathOf(live(name)), thing.changed), 0); }
    }
    QVERIFY(damage == "none"_L1 || hurt == 63);
    QVERIFY((lasting(treeOf(live())) == expected) == (damage == "none"_L1));
    startAgain(expected);
}

/** Those in the same folders, too, and while others beside them are written again. */
void tst_vault_sealed::leavesTheChangesOfTheBrowserAlone()
{
    for (const bool isPutAwayFirst : { false, true })
    {
        init();
        QVERIFY(lay(live(), "mail"));
        {
            SealedProfile one = profile();
            QCOMPARE(one.putAway().outcome, Outcome::Done);
            QCOMPARE(one.getBack().outcome, Outcome::Done);
        }
        QVERIFY(write(live(Cached + u"101"_s), "another answer"));
        QVERIFY(write(live(Cached + u"999"_s), "a new answer"));
        QVERIFY(QFile::remove(live(Cached + u"102"_s)));
        QVERIFY(write(live(Store + u"/0123456789abcdef_0"_s), "one more"));
        // Changed through memory: Windows may tell nobody the time of that.
        const QString index = u"Cache/Cache_Data/index"_s;
        const disk::Time changed = treeOf(live())[index].changed;
        QVERIFY(write(live(index), "changed") && disk::setTime(pathOf(live(index)), changed) == 0);
        const Tree expected = lasting(treeOf(live()));
        QVERIFY(write(live(Cached + u"105"_s), {}));
        QCOMPARE(disk::setTime(pathOf(live(Cached + u"105"_s)), expected[Cached + u"105"_s].changed), 0);

        SealedProfile next = profile();
        if (isPutAwayFirst) { QCOMPARE(next.putAway().outcome, Outcome::Done); }
        QCOMPARE(next.getBack().outcome, Outcome::Done);
        QCOMPARE(next.cost().repaired, isPutAwayFirst ? 0 : 1);
        const Tree now = lasting(treeOf(live()));
        for (const auto& [name, thing] : expected.asKeyValueRange()) { if (!thing.isFolder) { QVERIFY2(now[name] == thing, qPrintable(name)); } }
        QCOMPARE(now.keys(), expected.keys());
    }
}

/** It knows nothing of the encrypted file and makes the profile anew, and somebody signs in there. */
void tst_vault_sealed::prefersWhatAnOlderVersionHasLeft()
{
    for (const bool isPutAwayFirst : { false, true })
    {
        init();
        QVERIFY(lay(live(), "before"));
        QCOMPARE(profile().putAway().outcome, Outcome::Done);
        QVERIFY(lay(live(), "after"));
        const Tree after = lasting(treeOf(live()));
        if (isPutAwayFirst)
        {
            SealedProfile next = profile();
            next.tidy();
            QCOMPARE(next.putAway().outcome, Outcome::Done);
        }
        startAgain(after);
    }
}

/** What Edge may write once its last page has gone. */
void tst_vault_sealed::aFolderWithoutCookiesHidesNothing()
{
    QVERIFY(lay(live(), "mail"));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QVERIFY(write(live(u"History-journal"_s), "rest"));
    QVERIFY(one.isSealed() && one.needsGettingBack());
    QCOMPARE(one.putAway().outcome, Outcome::Done);         // It is away already.
    startAgain(before);
}

void tst_vault_sealed::whatTheBrowserMakesByItselfHidesNothing_data()
{
    QTest::addColumn<int>("endedAt");                       // While it was put away. 0: it got through.
    QTest::newRow("encrypted") << 0;
    QTest::newRow("on its way into the file") << 4;
}

/** A new Edge opens what was open when the last one was ended by force. The profile is encrypted, so Edge makes its folder anew, cookies and all. */
void tst_vault_sealed::whatTheBrowserMakesByItselfHidesNothing()
{
    QFETCH(int, endedAt);
    for (const auto* const first : { "get back", "put away", "tidy", "give back" })
    {
        init();
        QVERIFY(lay(live(), "mail"));
        const Tree before = lasting(treeOf(live()));
        QCOMPARE(work(u"away"_s, endedAt), endedAt == 0 ? 0 : Killed);
        QVERIFY(!QFileInfo::exists(live()) && QFileInfo::exists(beside(endedAt == 0 ? ".sealed" : ".rest")));
        QVERIFY(write(live(Cookies), "SQLite format 3 " + noise(9000, 20)) && write(live(u"Preferences"_s), "{}"));
        SealedProfile one = profile();
        QVERIFY(!one.isInTheClear() && one.isOnlyHere() && one.needsGettingBack());
        if (first == "put away"_L1) { QCOMPARE(one.putAway().outcome, Outcome::Done); }
        if (first == "tidy"_L1) { one.tidy(); }
        if (first == "give back"_L1) { QCOMPARE(one.giveBack().outcome, Outcome::Done); }
        if (first == "get back"_L1) { QCOMPARE(one.getBack().outcome, Outcome::Done); }
        startAgain(before);
        if (QTest::currentTestFailed()) { qWarning("%s", first); return; }
        // And again, although an empty one has been thrown away before.
        QCOMPARE(one.putAway().outcome, Outcome::Done);
        QVERIFY(write(beside(".failed/Preferences"), "{}") && write(live(Cookies), "SQLite format 3 " + noise(9000, 20)));
        SealedProfile next = profile();
        QCOMPARE(next.putAway().outcome, Outcome::Done);
        QVERIFY(next.isSealed());
        startAgain(before);
        if (QTest::currentTestFailed()) { qWarning("again, %s", first); return; }
    }
}

void tst_vault_sealed::neverPutsAnEmptyOneInThePlaceOfTheRightOne_data()
{
    QTest::addColumn<bool>("isNextStart");
    QTest::newRow("in the same run") << false;
    QTest::newRow("at the next start") << true;
}

/** It came back, and then it had to go away while the browser still held an empty one. What is encrypted next must not be that. */
void tst_vault_sealed::neverPutsAnEmptyOneInThePlaceOfTheRightOne()
{
    QFETCH(bool, isNextStart);
    for (const bool isGivenBack : { false, true })
    {
        init();
        QVERIFY(lay(live(), "mail"));
        const Tree before = lasting(treeOf(live()));
        auto one = std::make_unique<SealedProfile>(placesIn(m_folder->path()), keysOf(5));
        QCOMPARE(one->putAway().outcome, Outcome::Done);
        QCOMPARE(one->getBack().outcome, Outcome::Done);
        QVERIFY(!one->isSettled());
        QVERIFY(write(live(Cookies), "SQLite format 3 " + noise(9000, 20)));
        if (isNextStart)
        {
            one = std::make_unique<SealedProfile>(placesIn(m_folder->path()), keysOf(5));
            one->tidy();
        }
        QCOMPARE((isGivenBack && isNextStart ? one->giveBack() : one->putAway()).outcome, Outcome::Done);
        if (!isGivenBack) { QVERIFY(one->isSealed()); }
        QVERIFY(QFileInfo(beside(".failed")).isDir() && QDir(beside(".failed")).isEmpty()); // Nobody needs what was in it.
        startAgain(before);
        if (QTest::currentTestFailed()) { return; }
    }

    // Our cookie never stays there, for whatever reason: then all that was done since would be thrown away each time.
    init();
    QVERIFY(lay(live(), "mail"));
    auto one = std::make_unique<SealedProfile>(placesIn(m_folder->path()), keysOf(5));
    QCOMPARE(one->putAway().outcome, Outcome::Done);
    for (const auto* const next : { "first", "second" })
    {
        if (isNextStart)
        {
            one = std::make_unique<SealedProfile>(placesIn(m_folder->path()), keysOf(5));
            one->tidy();
        }
        QCOMPARE(one->getBack().outcome, Outcome::Done);
        QVERIFY(write(live(Cookies), next));
        QCOMPARE(one->putAway().outcome, Outcome::Done);
    }
    QCOMPARE(one->getBack().outcome, Outcome::Done);
    QCOMPARE(read(live(Cookies)), "second");
}

void tst_vault_sealed::norWhenSomebodyLetsGoInBetween_data()
{
    QTest::addColumn<bool>("isNextStart");
    QTest::addColumn<bool>("isGivenBack");
    QTest::addColumn<QList<int>>("times");                  // One renaming is tried for 0.6 s, and the next one may be another.
    QTest::newRow("in the same run") << false << false << QList { 800, 1'000 };
    QTest::newRow("at the next start") << true << false << QList { 900, 1'500, 1'700 };
    QTest::newRow("given back for good") << true << true << QList { 300, 900 };
}

/** The empty one has a file that somebody is reading, so for a while it cannot make room for the right one. */
void tst_vault_sealed::norWhenSomebodyLetsGoInBetween()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QFETCH(bool, isNextStart);
    QFETCH(bool, isGivenBack);
    QFETCH(QList<int>, times);
    for (const int time : std::as_const(times))
    {
        init();
        QVERIFY(lay(live(), "mail", true));
        const Tree before = lasting(treeOf(live()));
        auto one = std::make_unique<SealedProfile>(placesIn(m_folder->path()), keysOf(5));
        QCOMPARE(one->putAway().outcome, Outcome::Done);
        QCOMPARE(one->getBack().outcome, Outcome::Done);
        QVERIFY(makeEmpty(live()));
        if (isNextStart)
        {
            one = std::make_unique<SealedProfile>(placesIn(m_folder->path()), keysOf(5));
            one->tidy();
        }
        InTheWay somebody(live(u"Preferences"_s));
        QVERIFY(somebody.isThere());
        somebody.letGoAfter(std::chrono::milliseconds(time));
        std::optional<Outcome> outcome;
        for (int n = 0; n < 10 && outcome.value_or(Outcome::NotNow) == Outcome::NotNow; ++n) { outcome = (isGivenBack ? one->giveBack() : one->putAway()).outcome; }
        QCOMPARE(outcome, Outcome::Done);
        if (isGivenBack) { QVERIFY(QDir(m_folder->filePath(u"vault"_s)).removeRecursively()); } // As soon as all are given back.
        startAgain(before);
        if (QTest::currentTestFailed()) { qWarning("He had it for %d ms", time); return; }
    }
}

void tst_vault_sealed::norWhenNobodyCanTell_data()
{
    QTest::addColumn<bool>("isTheOther");                   // What the folder was made of, or else what lies beside the cookies.
    QTest::addColumn<bool>("isLater");
    QTest::newRow("the folder, until it is taken") << false << false;
    QTest::newRow("the folder, once it is taken") << false << true;
    QTest::newRow("what it was made of, until it is taken") << true << false;
    QTest::newRow("what it was made of, once it is taken") << true << true;
}

/** Whether the sign-in is in there, because somebody has a file for himself alone. */
void tst_vault_sealed::norWhenNobodyCanTell()
{
#ifndef Q_OS_WIN
    if (::geteuid() == 0) { QSKIP("Everybody lets root read"); }
#endif
    QFETCH(bool, isTheOther);
    QFETCH(bool, isLater);
    const QString journal = u"Network/Cookies-journal"_s;
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QVERIFY(makeEmpty(live()));
    auto somebody = isLater ? nullptr : std::make_unique<Alone>(isTheOther ? beside(".open") : live(journal));
    std::unique_ptr<InTheWay> alsoInTheWay;                 // On Windows he is that anyway.
    one.reached = [&](Step step)
    {
        if (step != Step::Taken) { return; }
        somebody.reset();
        if (!isLater) { return; }
        const QString file = isTheOther ? beside(".open") : beside(".rest/") + journal;
        somebody = std::make_unique<Alone>(file);
#ifndef Q_OS_WIN
        alsoInTheWay = std::make_unique<InTheWay>(file);
#endif
    };
    const SealedProfile::Result result = one.putAway();
    one.reached = {};
    if (isLater)
    {
        QVERIFY(somebody && somebody->isThere());
        QVERIFY(result.outcome != Outcome::Done && !result.why.isEmpty());
        // Whoever has a file of the folder keeps that from getting its name back. Then it lies beside, and may not count as encrypted there either.
        const bool isBack = isTheOther || !InTheWay::isPossible();
        QCOMPARE(one.isInTheClear(), isBack);
        QVERIFY(one.isReadable() && !one.isSealed());
        QCOMPARE(namesBeside(), isBack ? QStringList { u"mail.open"_s } : QStringList({ u"mail.open"_s, u"mail.rest"_s }));
    }
    alsoInTheWay.reset();
    somebody.reset();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    startAgain(before);
}

void tst_vault_sealed::anOldRestNeverTakesThePlaceOfANewerOne_data()
{
    QTest::addColumn<QString>("first");
    for (const auto* const first : { "put away", "tidy", "get back", "give back" }) { QTest::newRow(first) << QString::fromLatin1(first); }
}

/** What was the folder could not be deleted and is still there, and a browser that is ending has the cookies of the newer one for itself. */
void tst_vault_sealed::anOldRestNeverTakesThePlaceOfANewerOne()
{
#ifndef Q_OS_WIN
    if (::geteuid() == 0) { QSKIP("Everybody lets root read"); }
#endif
    QFETCH(QString, first);
    QVERIFY(lay(live(), "before", true));
    QCOMPARE(profile().putAway().outcome, Outcome::Done);
    QVERIFY(QFile::rename(beside(".sealed"), beside(".open")));
    QVERIFY(lay(beside(".rest"), "before", true) && lay(live(), "after", true));
    const Tree after = lasting(treeOf(live()));
    auto browser = std::make_unique<Alone>(live(Cookies));
    QVERIFY(browser->isThere());
    SealedProfile next = profile();
    if (first == "tidy"_L1) { next.tidy(); }
    else
    {
        const SealedProfile::Result result = first == "put away"_L1 ? next.putAway() : first == "get back"_L1 ? next.getBack() : next.giveBack();
        QVERIFY2(result.outcome == (first == "get back"_L1 ? Outcome::Failed : Outcome::NotNow) && !result.why.isEmpty(), qPrintable(result.why));
    }
    browser.reset();
    QVERIFY(lasting(treeOf(live())) == after);
    QCOMPARE(next.putAway().outcome, Outcome::Done);
    QCOMPARE(namesBeside(), QStringList({ u"mail.code"_s, u"mail.sealed"_s }));
    startAgain(after);
}

/** The page found no cookie of ours, and the file has it: the browser did not get at the file. What was signed in since is in there. */
void tst_vault_sealed::neverGoesBackFromANewerOne()
{
    QVERIFY(lay(live(), "before", true));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QVERIFY(write(live(Cookies), "a newer sign-in " + Mark));
    const Tree after = lasting(treeOf(live()));
    QCOMPARE(one.goBack(), Outcome::Failed);
    QCOMPARE(lasting(treeOf(live())), after);
#ifndef Q_OS_WIN
    if (::geteuid() != 0)
#endif
    {
        const Alone browser(live(Cookies));
        QCOMPARE(one.goBack(), Outcome::NotNow);
        QVERIFY(!one.isSealed() && one.isInTheClear());
    }
    QCOMPARE(lasting(treeOf(live())), after);
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    startAgain(after);
}

void tst_vault_sealed::goesBackWhereverItIsEnded_data()
{
    QTest::addColumn<bool>("isMadeAnew");
    QTest::newRow("nobody has touched it since") << false;
    QTest::newRow("the browser has made an empty one") << true;
}

/** And the next one comes only after the browser. */
void tst_vault_sealed::goesBackWhereverItIsEnded()
{
    QFETCH(bool, isMadeAnew);
    int code = Killed;
    for (int last = 1; code == Killed; ++last)
    {
        QVERIFY(last < 100);
        init();
        QVERIFY(lay(live(), "mail", true));
        const Tree before = lasting(treeOf(live()));
        QVERIFY(profile().putAway().outcome == Outcome::Done && profile().getBack().outcome == Outcome::Done && makeEmpty(live()));
        code = work(u"goback"_s, last);
        QVERIFY(code == 0 || code == Killed);
        if (isMadeAnew) { QVERIFY(makeEmpty(live())); }
        QCOMPARE(profile().putAway().outcome, Outcome::Done);
        startAgain(before);
        if (QTest::currentTestFailed()) { qWarning("Ended at step %d", last); return; }
    }
}

/** Until December 2026 going back moved the broken folder away first, all of it, and was ended right after that. */
void tst_vault_sealed::whatAnEarlierOneHasLeftCounts()
{
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    QCOMPARE(profile().putAway().outcome, Outcome::Done);
    QVERIFY(QFile::rename(beside(".sealed"), beside(".open")) && makeEmpty(beside(".failed")) && write(beside(".failed/Preferences"), "{}"));
    SealedProfile next = profile();
    next.tidy();
    QVERIFY(makeEmpty(live()));
    QCOMPARE(next.putAway().outcome, Outcome::Done);
    startAgain(before);
}

void tst_vault_sealed::goesOnWhereItCouldNotGoBack_data()
{
    QTest::addColumn<bool>("isMadeAnew");
    QTest::newRow("nobody has touched it since") << false;
    QTest::newRow("the browser has made an empty one") << true;
}

/** It was taken and could not be encrypted, and somebody was in the way when it was to go back. All that there is lies in `.rest` then. */
void tst_vault_sealed::goesOnWhereItCouldNotGoBack()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QFETCH(bool, isMadeAnew);
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    std::unique_ptr<InTheWay> somebody;
    one.reached = [&](Step step)
    {
        if (step != Step::Written) { return; }
        somebody = std::make_unique<InTheWay>(beside(".rest/Preferences"));
        QByteArray bytes = read(beside(".new"));
        bytes[bytes.size() / 2] = char(bytes[bytes.size() / 2] ^ 1);
        QVERIFY(write(beside(".new"), bytes));
    };
    QCOMPARE(one.putAway().outcome, Outcome::Failed);
    one.reached = {};
    QVERIFY(somebody && somebody->isThere());
    QVERIFY(!one.isInTheClear() && !one.isSealed() && one.isReadable() && one.needsGettingBack());
    const SealedProfile::Result second = one.putAway();
    QVERIFY2(second.outcome == Outcome::NotNow && !second.why.isEmpty(), qPrintable(second.why));
    somebody.reset();
    if (isMadeAnew) { QVERIFY(makeEmpty(live())); }
    QVERIFY(!one.isInTheClear());
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QVERIFY(one.isSealed() && !one.isReadable());
    startAgain(before);
}

/** Without our cookie, which the browser may have refused, only what lies beside a folder says whether it counts. */
void tst_vault_sealed::aNewSignInDoesNotLoseToTheOldOne()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(live(), "mail", true) && makeEmpty(live()));
    const QByteArray before = read(live(Cookies));
    QCOMPARE(profile().putAway().outcome, Outcome::Done);
    {
        const InTheWay somebody(beside(".sealed"));
        QVERIFY(somebody.isThere());
        SealedProfile one = profile();
        if (one.getBack().outcome == Outcome::Done) { QVERIFY(write(live(Cookies), "signed in anew")); }
        else { QVERIFY(!QFileInfo::exists(live()) && !one.isReadable()); }
    }
    // The program was ended by force.
    const QByteArray newest = QFileInfo::exists(live()) ? read(live(Cookies)) : before;
    SealedProfile next = profile();
    next.tidy();
    QCOMPARE(next.getBack().outcome, Outcome::Done);
    QCOMPARE(read(live(Cookies)), newest);
}

/** It is encrypted, and what it was made of can still be read. */
void tst_vault_sealed::saysThatSomethingIsLeft()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    std::unique_ptr<InTheWay> somebody;
    one.reached = [&](Step step) { if (step == Step::Sealed) { somebody = std::make_unique<InTheWay>(beside(".rest/") + Cookies); } };
    for (int n = 0; n < 2; ++n)
    {
        const SealedProfile::Result result = one.putAway();
        QVERIFY(somebody && somebody->isThere());
        QVERIFY(result.outcome == Outcome::Done && result.isRestLeft);
        QVERIFY(one.isSealed() && one.isReadable() && !one.isInTheClear());
    }
    somebody.reset();
    const SealedProfile::Result result = one.putAway();
    QVERIFY(result.outcome == Outcome::Done && !result.isRestLeft);
    QVERIFY(one.isSealed() && !one.isReadable());
    QCOMPARE(namesBeside(), QStringList({ u"mail.code"_s, u"mail.sealed"_s }));
    startAgain(before);
}

/** It may be in what SQLite keeps beside its file, or lie across two of the pieces that are read. Overlooked, the sign-ins would count as nothing. */
void tst_vault_sealed::seesOurCookieWhereverItLies_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("before");
    QTest::newRow("the journal") << u"Network/Cookies-journal"_s << 100;
    QTest::newRow("the log") << u"Network/Cookies-wal"_s << 100;
    for (const int pieceKb : { 256, 1024 })
    {
        for (const int inFront : { 1, 12, 23 }) { QTest::addRow("%d KB and %d", pieceKb, inFront) << Cookies << pieceKb * 1024 - inFront; }
    }
}
void tst_vault_sealed::seesOurCookieWhereverItLies()
{
    QFETCH(QString, file);
    QFETCH(int, before);
    const auto change = [&](quint32 seed)
    {
        return write(live(Cookies), "SQLite format 3 " + noise(9000, seed)) && write(live(file), noise(before, seed + 1) + Mark + noise(5000, seed + 2));
    };
    QVERIFY(lay(live(), "mail"));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    // Signed in since: what is there now is the right one.
    QVERIFY(change(30));
    const Tree now = lasting(treeOf(live()));
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    startAgain(now);
    if (QTest::currentTestFailed()) { return; }
    // And in the encrypted one, when the browser has made an empty one in its place.
    SealedProfile next = profile();
    QCOMPARE(next.putAway().outcome, Outcome::Done);
    QCOMPARE(next.getBack().outcome, Outcome::Done);
    QVERIFY(!next.isSettled());
    for (const QString& name : { Cookies, u"Network/Cookies-journal"_s, u"Network/Cookies-wal"_s }) { QFile::remove(live(name)); }
    QVERIFY(write(live(Cookies), "SQLite format 3 " + noise(9000, 40)));
    QCOMPARE(next.putAway().outcome, Outcome::Done);
    startAgain(now);
}

/** Until then nobody knows whether an older Comms Hub has made them, or the browser by itself. */
void tst_vault_sealed::whoeverReadsTheCookiesIsWaitedFor()
{
#ifdef Q_OS_WIN
    const auto hold = [this] { return CreateFileW(live(Cookies).toStdWString().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr); };
    const auto letGo = [](HANDLE file) { CloseHandle(file); };
#else
    if (::geteuid() == 0) { QSKIP("Everybody lets root read"); }
    const auto hold = [this] { return QFile::setPermissions(live(Cookies), {}); };
    const auto letGo = [this](bool) { QFile::setPermissions(live(Cookies), QFile::ReadOwner | QFile::WriteOwner); };
#endif
    QVERIFY(lay(live(), "before"));
    QCOMPARE(profile().putAway().outcome, Outcome::Done);
    QVERIFY(lay(live(), "after"));
    const Tree after = lasting(treeOf(live()));
    const auto held = hold();
    const SealedProfile::Result result = profile().getBack();
    QVERIFY(result.outcome == Outcome::Failed && !result.why.isEmpty());
    letGo(held);
    startAgain(after);
}

/** The encrypted file could not become `.open`, so it lies beside the folder that was made of it. */
void tst_vault_sealed::anOldFileNeverWins()
{
    QVERIFY(lay(live(), "mail", true));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QVERIFY(QDir().mkpath(beside(".open/in the way")));
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QVERIFY(QFileInfo::exists(beside(".sealed")) && !one.isSettled());
    QVERIFY(QDir(beside(".open")).removeRecursively());
    QVERIFY(write(live(Cookies), "a newer sign-in " + Mark));
    const Tree before = lasting(treeOf(live()));
    bool isAsked = false;
    one.reached = [&](Step step)
    {
        if (step != Step::Taken) { return; }
        isAsked = true;
        QVERIFY(!QFileInfo::exists(beside(".sealed")));     // Whoever starts now would take it.
    };
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QVERIFY(isAsked);
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(lasting(treeOf(live())), before);

    one.reached = {};
    QVERIFY(QFile::rename(beside(".open"), beside(".sealed"))); // The same again, and nobody sleeps before settle().
    QVERIFY(!one.isSettled());
    one.settle();
    QCOMPARE(namesBeside(), QStringList());
    QCOMPARE(lasting(treeOf(live())), before);
}

void tst_vault_sealed::somebodyElseHasIt()
{
#ifdef Q_OS_WIN
    if (isWine()) { QSKIP("Wine renames folders of open files, and does not say who has them open."); }
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    const auto isTaken = [&](const QString& name) { return disk::isTaken(QFileInfo(live(name)).filesystemFilePath()); };
    for (const QString& how : { u"alone"_s, u"reading"_s, u"sharing"_s })
    {
        QProcess other;
        startSelf(other, { HoldSwitch, live(Cached + u'1'), how });
        QVERIFY(other.waitForReadyRead(20'000));
        SealedProfile one = profile();
        QVERIFY2(isTaken(Cached + u'1') && !isTaken(Cached + u'2'), qPrintable(how));
        const SealedProfile::Result result = one.putAway();
        QVERIFY2(result.outcome == Outcome::NotNow && !result.why.isEmpty(), qPrintable(how + u": "_s + result.why));
        QVERIFY(one.isInTheClear());
        QCOMPARE(namesBeside(), QStringList());
        other.kill();
        QVERIFY(other.waitForFinished());
        QCOMPARE(lasting(treeOf(live())), before);
        QVERIFY(!isTaken(Cached + u'1'));
    }
    // The cookies would be read before the renaming, and whoever has them may not notice that.
    {
        QVERIFY(profile().putAway().outcome == Outcome::Done && profile().getBack().outcome == Outcome::Done);
        SealedProfile one = profile();                      // The next start.
        QVERIFY(one.isInTheClear() && !one.isSettled());
        QProcess other;
        startSelf(other, { HoldSwitch, live(u"Network/Cookies"_s), u"sharing"_s });
        QVERIFY(other.waitForReadyRead(20'000));
        QList<Step> steps;
        one.reached = [&](Step step) { steps.append(step); };
        const SealedProfile::Result result = one.putAway();
        QVERIFY2(result.outcome == Outcome::NotNow && result.why.contains("Cookies"_L1), qPrintable(result.why));
        QCOMPARE(steps, QList { Step::Asked });
        other.kill();
        QVERIFY(other.waitForFinished());
        QCOMPARE(one.putAway().outcome, Outcome::Done);
        QCOMPARE(one.getBack().outcome, Outcome::Done);
        one.settle();
    }
    startAgain(before);
#else
    QSKIP("Only Windows refuses to rename the folder of an open file.");
#endif
}

/** By a disk, or by somebody. Cut off, another order and more behind it as well. */
void tst_vault_sealed::refusesWhatWasChanged()
{
    QVERIFY(lay(live(), "mail", true));
    QVERIFY(write(live(u"large"_s), QByteArray(4 * SealedFile::PieceBytes, 'x'))); // Some pieces hold nothing but this.
    const Tree before = lasting(treeOf(live()));
    QCOMPARE(profile().putAway().outcome, Outcome::Done);
    const QByteArray whole = read(beside(".sealed"));
    constexpr qsizetype Piece = 4 + SealedFile::PieceBytes + crypto::TagBytes;
    QVERIFY(whole.size() > 5 * Piece);

    int tries = 0;
    const auto isRefused = [&](const QByteArray& bytes, Outcome as = Outcome::Damaged)
    {
        ++tries;
        SealedProfile one = profile();
        return write(beside(".sealed"), bytes) && one.getBack().outcome == as && !QFileInfo::exists(live()) && one.isSealed()
            && namesBeside() == QStringList({ u"mail.code"_s, u"mail.sealed"_s });
    };
    for (qsizetype at = 0; at < whole.size(); at += at < 80 ? 1 : whole.size() / 40)
    {
        QByteArray changed = whole;
        changed[at] = char(changed[at] ^ 1);
        // The number of the version and of the key say something else: hands off. '2' becomes '3'.
        const bool isNumber = at == 7 || (at >= 12 && at < 16);
        QVERIFY2(isRefused(changed, isNumber ? Outcome::NoKey : Outcome::Damaged), qPrintable(QString::number(at)));
    }
    for (int n = 0; n < 20; ++n) { QVERIFY2(isRefused(whole.first(whole.size() / 20 * n)), qPrintable(QString::number(n))); }
    QVERIFY(isRefused(whole + 'x'));
    QVERIFY(isRefused(whole.chopped(1)));
    int swapped = 0;
    for (qsizetype at = SealedFile::HeaderBytes; at + 2 * Piece < whole.size() && swapped < 3; at += Piece)
    {
        const QByteArray one = whole.sliced(at, Piece);
        const QByteArray two = whole.sliced(at + Piece, Piece);
        const quint32 full = SealedFile::PieceBytes;
        if (std::memcmp(one.constData(), &full, 4) != 0 || std::memcmp(two.constData(), &full, 4) != 0) { break; }
        QVERIFY(isRefused(whole.first(at) + two + one + whole.sliced(at + 2 * Piece)));
        QVERIFY(isRefused(whole.first(at) + whole.sliced(at + Piece))); // One is missing.
        ++swapped;
    }
    QVERIFY(tries > 130);

    // The user goes on without it, and it stays.
    SealedProfile one = profile();
    QVERIFY(isRefused(whole.chopped(1)) && one.setAside());
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QVERIFY(!one.needsGettingBack());
    QCOMPARE(read(beside(".damaged")), whole.chopped(1));
    one.tidy();
    QVERIFY(QFileInfo::exists(beside(".damaged")) && QFile::remove(beside(".damaged")));
    QVERIFY(write(beside(".sealed"), whole));
    startAgain(before);
}

/** Also if somebody cuts it off between two pieces and marks the one before as the last. */
void tst_vault_sealed::knowsItsEnd()
{
    const QString path = m_folder->filePath(u"file"_s);
    SealedWriter writer(pathOf(path), keysOf(5)[0]);
    const QByteArray text = noise(SealedFile::PieceBytes + 10, 1);
    QVERIFY(writer.add(text.constData(), std::size_t(text.size())) && writer.finish());
    QByteArray part(SealedFile::PieceBytes, '\0');
    QByteArray rest(10, '\0');
    {
        SealedReader whole(pathOf(path), keysOf(5));
        QVERIFY(whole.take(part.data(), std::size_t(part.size())) && !whole.isAtEnd());
        QVERIFY(whole.take(rest.data(), std::size_t(rest.size())) && whole.isAtEnd());
        QCOMPARE(part + rest, text);
        QVERIFY(!whole.take(rest.data(), 1));
    }
    QByteArray cut = read(path).first(SealedFile::HeaderBytes + 4 + SealedFile::PieceBytes + crypto::TagBytes);
    constexpr qsizetype MarkAt = SealedFile::HeaderBytes + 3;
    cut[MarkAt] = char(cut[MarkAt] ^ 0x80);
    QVERIFY(write(path, cut));
    SealedReader reader(pathOf(path), keysOf(5));
    QVERIFY(!reader.take(rest.data(), 1));
    QVERIFY(reader.problem() == SealedReader::Problem::Damaged);
}

void tst_vault_sealed::neverTouchesWhatNeedsAnotherKey()
{
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    QCOMPARE(profile().putAway().outcome, Outcome::Done);
    const QByteArray whole = read(beside(".sealed"));
    for (const MasterKeys& keys : { MasterKeys(), keysOf(5, 2), keysOf(6) })
    {
        SealedProfile one(placesIn(m_folder->path()), keys);
        one.tidy();
        const bool isKnown = !keys.empty() && keys[0].id == 1; // The number fits and the key does not.
        QCOMPARE(one.getBack().outcome, isKnown ? Outcome::Damaged : Outcome::NoKey);
        QCOMPARE(read(beside(".sealed")), whole);
        QVERIFY(!QFileInfo::exists(live()));
    }
    // Of several keys the last one is for new files, and each finds its own.
    MasterKeys both = keysOf(5);
    both.push_back(keysOf(9, 2)[0]);
    SealedProfile one(placesIn(m_folder->path()), both);
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QCOMPARE(read(beside(".sealed")).at(12), char(2));
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(lasting(treeOf(live())), before);

    QCOMPARE(SealedProfile(placesIn(m_folder->path()), {}).putAway().outcome, Outcome::NoKey);
    QCOMPARE(lasting(treeOf(live())), before);
}

void tst_vault_sealed::noRoom()
{
#ifdef Q_OS_WIN
    QSKIP("Windows has no limit for one program, and files with holes are not made that easily.");
#else
    QVERIFY(lay(live(), "mail"));
    // A file with a hole has its length but takes no room, so this works on every disk.
    QVERIFY(write(live(u"large"_s), "x") && QFile::resize(live(u"large"_s), qint64(1) << 43));
    SealedProfile one = profile();
    const SealedProfile::Result result = one.putAway();
    QCOMPARE(result.outcome, Outcome::NoRoom);
    QVERIFY(result.needed > (quint64(1) << 43) && one.isInTheClear());
    QVERIFY(QFile::remove(live(u"large"_s)));
    const Tree before = lasting(treeOf(live()));

    const auto withLess = [](rlim_t most, const auto& work)
    {
        const auto old = std::signal(SIGXFSZ, SIG_IGN);
        rlimit limit {};
        ::getrlimit(RLIMIT_FSIZE, &limit);
        const rlimit less { most, limit.rlim_max };
        ::setrlimit(RLIMIT_FSIZE, &less);
        const Outcome outcome = work().outcome;
        ::setrlimit(RLIMIT_FSIZE, &limit);
        std::signal(SIGXFSZ, old);
        return outcome;
    };
    for (const rlim_t most : { 10, 10'000, 3'000'000, 11'000'000 })
    {
        QCOMPARE(withLess(most, [&] { return one.putAway(); }), Outcome::Failed);
        QCOMPARE(lasting(treeOf(live())), before);
        QCOMPARE(namesBeside(), QStringList());
    }
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    const QByteArray sealed = read(beside(".sealed"));
    for (const rlim_t most : { 10, 10'000, 1'200'000, 5'000'000 })
    {
        QCOMPARE(withLess(most, [&] { return one.getBack(); }), Outcome::Failed);
        QVERIFY(!QFileInfo::exists(live()) && read(beside(".sealed")) == sealed);
        QCOMPARE(namesBeside(), QStringList({ u"mail.code"_s, u"mail.sealed"_s }));
    }
    startAgain(before);
#endif
}

/** Links, and what may not be read. It stays in the clear rather than being lost. */
void tst_vault_sealed::whatCannotBeKeptStays()
{
#ifdef Q_OS_WIN
    QSKIP("Links need a right on Windows that users do not have.");
#else
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QVERIFY(QFile::link(m_folder->path(), live(u"Network/link"_s)));
    QCOMPARE(one.putAway().outcome, Outcome::Failed);
    QVERIFY(one.isInTheClear() && QFile::remove(live(u"Network/link"_s)));
    QCOMPARE(namesBeside(), QStringList());

    const QByteArray odd = QFile::encodeName(live()) + "/no\xfftext";
    QVERIFY(::mkdir(odd.constData(), 0700) == 0);
    QCOMPARE(one.putAway().outcome, Outcome::Failed);
    QVERIFY(one.isInTheClear() && ::rmdir(odd.constData()) == 0);

    if (::geteuid() != 0)                                   // Root can read everything.
    {
        const QByteArray locked = QFile::encodeName(live(u"Preferences"_s));
        QCOMPARE(::chmod(locked.constData(), 0), 0);
        const SealedProfile::Result result = one.putAway();
        QCOMPARE(result.outcome, Outcome::Failed);
        QVERIFY2(result.why.contains(u"Preferences: Permission denied"_s), qPrintable(result.why));
        QCOMPARE(::chmod(locked.constData(), 0600), 0);
    }
    const Tree now = lasting(treeOf(live()));               // The link and the folder have come and gone, which their folders remember.
    QCOMPARE(now.keys(), before.keys());
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    startAgain(now);
#endif
}

/** Another program has put a link where ours deletes. What it leads to is somebody else's. */
void tst_vault_sealed::linksLeadNowhere_data()
{
    QTest::addColumn<QString>("place");
    QTest::addColumn<QString>("target");
    for (const char* const ending : { ".rest", ".coming", ".over", ".failed", ".code" })
    {
        QTest::addRow("%s", ending) << u"vault/mail"_s + QLatin1StringView(ending) << QString();
        QTest::addRow("Network in %s", ending) << u"vault/mail%1/Network"_s.arg(QLatin1StringView(ending)) << u"/Network"_s;
        QTest::addRow("deep in %s", ending) << u"vault/mail%1/Cache/Cache_Data"_s.arg(QLatin1StringView(ending)) << QString();
    }
    QTest::addRow("beside the profile") << u"profiles/mail.coming"_s << QString();
}

void tst_vault_sealed::linksLeadNowhere()
{
    if (!hasLinks()) { QSKIP("Wine makes none."); }
    QFETCH(const QString, place);
    QFETCH(const QString, target);
    const QString outside = m_folder->filePath(u"outside"_s);
    QVERIFY(lay(outside, "somebody else", true));
    const Tree others = treeOf(outside);
    const auto plant = [&]
    {
        const QString path = m_folder->filePath(place);
        return QDir().mkpath(QFileInfo(path).path()) && link(path, outside + target);
    };
    const auto isGone = [&] { return !disk::exists(pathOf(m_folder->filePath(place))); };

    // An app that was never opened does not get somebody else's sign-in.
    QVERIFY(plant());
    {
        SealedProfile none = profile();
        none.tidy();
        QCOMPARE(none.getBack().outcome, Outcome::Done);
        QVERIFY(!disk::exists(pathOf(live())));
        QCOMPARE(treeOf(outside), others);
    }
    // At the start, with nothing but a profile in the clear.
    if (isGone()) { QVERIFY(plant()); }
    QVERIFY(lay(live(), "mail", true));
    QVERIFY(QDir(live(u"Code Cache"_s)).removeRecursively()); // Or that of the others would not be wanted anyway.
    const Tree before = lasting(treeOf(live()));
    profile().tidy();
    QVERIFY(isGone());
    QCOMPARE(namesBeside(), QStringList());
    QCOMPARE(treeOf(outside), others);
    // While it is put away, while it comes back, and once it has settled.
    SealedProfile one = profile();
    QVERIFY(plant());
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QCOMPARE(treeOf(outside), others);
    if (isGone()) { QVERIFY(plant()); }
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(lasting(treeOf(live())), before);
    QCOMPARE(treeOf(outside), others);
    if (isGone()) { QVERIFY(plant()); }
    one.settle();
    QCOMPARE(treeOf(outside), others);
    QVERIFY(one.forget());
    QVERIFY(isGone());
    QCOMPARE(treeOf(outside), others);
    QCOMPARE(lasting(treeOf(live())), before);
}

/** It was put there after ours had cleaned up. */
void tst_vault_sealed::neverWritesThroughALink()
{
    if (!hasLinks()) { QSKIP("Wine makes none."); }
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    const QString outside = m_folder->filePath(u"outside"_s);
    QVERIFY(QDir().mkpath(outside));
    bool isPlanted = false;
    one.reached = [&](Step step) { if (step == Step::Begun) { isPlanted = link(beside(".coming"), outside); } };
    const Outcome outcome = one.getBack().outcome;
    QVERIFY(isPlanted);
    QCOMPARE(outcome, Outcome::Failed);
    QVERIFY(treeOf(outside).isEmpty());
    startAgain(before);
}

/** Somebody has moved it to a larger disk. If only the link were put away, all of it would stay readable there. */
void tst_vault_sealed::aProfileElsewhereStaysThere()
{
    if (!hasLinks()) { QSKIP("Wine makes none."); }
    const QString outside = m_folder->filePath(u"larger"_s);
    QVERIFY(lay(outside, "mail", true));
    const Tree before = treeOf(outside);
    QVERIFY(link(live(), outside));
    SealedProfile one = profile();
    one.tidy();
    QCOMPARE(one.putAway().outcome, Outcome::Failed);
    QVERIFY(one.isInTheClear() && !one.needsGettingBack());
    QCOMPARE(namesBeside(), QStringList());
    QCOMPARE(treeOf(outside), before);
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(treeOf(live()), before);
}

/** Moved there while the app slept. Nothing can be renamed from one disk to the other, and still the app has to wake. */
void tst_vault_sealed::theProfilesAreOnAnotherDisk()
{
#ifdef Q_OS_WIN
    QSKIP("Not every PC has a second disk.");
#else
    const QTemporaryDir other(u"/dev/shm/tst_vault_sealed-XXXXXX"_s);
    struct stat here {};
    struct stat there {};
    if (!other.isValid() || ::stat(QFile::encodeName(m_folder->path()).constData(), &here) != 0
        || ::stat(QFile::encodeName(other.path()).constData(), &there) != 0 || here.st_dev == there.st_dev)
    {
        QSKIP("There is no second disk here.");
    }
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QVERIFY(QDir().rmdir(m_folder->filePath(u"profiles"_s)) && QFile::link(other.path(), m_folder->filePath(u"profiles"_s)));
    QVERIFY(write(live(u"History-journal"_s), "rest"));     // Of the browser, after the end.
    QVERIFY(write(other.filePath(u"mail.coming/Network/Cookies"_s), "half")); // Of a program that was ended.
    one.tidy();
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(lasting(treeOf(live())), before);
    QCOMPARE(QDir(other.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList { u"mail"_s });
    // From now on it can't be put away any more, and is used as it is.
    QCOMPARE(one.putAway().outcome, Outcome::Failed);
    QVERIFY(one.isInTheClear());
    QCOMPARE(lasting(treeOf(live())), before);
    one.settle();
    startAgain(before);
#endif
}

/** A sector that can't be read any more will not come back, and the user has to get on. */
void tst_vault_sealed::aBrokenDiskIsNoReasonToWait()
{
#ifdef Q_OS_WIN
    QSKIP("There is no such file on Windows.");
#else
    const QString broken = u"/proc/self/mem"_s;             // Nothing is at its beginning: EIO, as from a disk.
    QVERIFY(QFile::link(broken, beside(".sealed")));
    SealedProfile one = profile();
    QCOMPARE(one.getBack().outcome, Outcome::Damaged);
    QVERIFY(one.setAside());
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(namesBeside(), QStringList { u"mail.damaged"_s });
#endif
}

/** Marked by somebody, or by the program that has brought it back from a backup. */
void tst_vault_sealed::aFileThatMayNotBeWritten()
{
    QVERIFY(lay(live(), "mail", true));
    SealedProfile one = profile();
    const auto forbid = [](const QString& path) { return QFile::setPermissions(path, QFile::ReadOwner | QFile::ReadUser); };
    for (const QString& name : { Cookies, u"Preferences"_s, Cached + u'1' }) { QVERIFY(forbid(live(name))); }
    const Tree before = lasting(treeOf(live()));
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QVERIFY(namesBeside().contains(u"mail.sealed"_s) && !namesBeside().contains(u"mail.rest"_s));
    QVERIFY(forbid(beside(".sealed")));
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(lasting(treeOf(live())), before);
    one.settle();
    QCOMPARE(namesBeside(), QStringList());
}

/** It reads each file that is new. Whoever gave up at once would write all of them again, and it would read all of them again. */
void tst_vault_sealed::waitsForAVirusScanner()
{
#ifdef Q_OS_WIN
    if (isWine()) { QSKIP("Wine renames folders of open files."); }
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    std::thread scanner;
    one.reached = [&](Step step)
    {
        if (step != Step::HandedOver) { return; }
        const disk::Path path = pathOf(beside(".coming")) / pathOf(Cookies);
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) { return; }
        scanner = std::thread([file] { Sleep(1500); CloseHandle(file); });
    };
    const Outcome outcome = one.getBack().outcome;
    QVERIFY(scanner.joinable());
    scanner.join();
    QCOMPARE(outcome, Outcome::Done);
    startAgain(before);
#else
    QSKIP("Only Windows refuses to rename the folder of an open file.");
#endif
}

/** The knock has found no sign-in in the folder, although there was one. */
void tst_vault_sealed::goesBackToTheOneBefore()
{
    QVERIFY(lay(live(), "mail", true));
    const Tree before = treeOf(live());
    SealedProfile one = profile();
    QCOMPARE(one.goBack(), Outcome::Failed);                // There is none before it.
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    // Whatever is wrong with it, down to a disk that has said "written" of everything and has written nothing.
    for (const auto& [name, thing] : before.asKeyValueRange())
    {
        if (!thing.isFolder) { QVERIFY(write(live(name), QByteArray(thing.bytes.size(), '\0'))); }
    }
    QCOMPARE(one.goBack(), Outcome::Done);
    QVERIFY(one.needsGettingBack());
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(treeOf(live()), lasting(before));             // Compiled scripts of a folder that did not work are not wanted either.
    QVERIFY(QFileInfo(beside(".failed")).isDir() && QDir(beside(".failed")).isEmpty()); // Nobody needs what was in it.
    QCOMPARE(one.goBack(), Outcome::Failed);                // Once is enough.
    QCOMPARE(read(live(Cookies)), before[Cookies].bytes);
    one.settle();
    QCOMPARE(namesBeside(), QStringList());
    QCOMPARE(one.goBack(), Outcome::Failed);
}

/** The browser has found our cookie again, and then it was ended by force and has made its files anew once more. */
void tst_vault_sealed::goesBackAgainOnceItHasWorked()
{
    for (const bool hasWorked : { true, false })
    {
        init();
        QVERIFY(lay(live(), "mail", true));
        const Tree before = lasting(treeOf(live()));
        {
            SealedProfile one = profile();
            QCOMPARE(one.putAway().outcome, Outcome::Done);
            QCOMPARE(one.getBack().outcome, Outcome::Done);
            QVERIFY(makeEmpty(live()));
            QCOMPARE(one.goBack(), Outcome::Done);
            QCOMPARE(one.getBack().outcome, Outcome::Done);
            if (hasWorked) { one.proved(); }
            QVERIFY(makeEmpty(live()));
        }
        SealedProfile next = profile();
        next.tidy();
        QCOMPARE(next.putAway().outcome, Outcome::Done);
        if (hasWorked) { startAgain(before); continue; }
        // Twice in a row: should it be a browser that does not keep our cookie, everything would be thrown away again and again.
        QCOMPARE(next.getBack().outcome, Outcome::Done);
        QCOMPARE(read(live(Cookies)).size(), 9016);
    }
}

/** Nobody holds a file, and still it is refused. "There is nothing to go back to" would let somebody sign in to the empty one. */
void tst_vault_sealed::goesBackLaterWhateverIsInTheWay()
{
#ifndef Q_OS_WIN
    if (::geteuid() == 0) { QSKIP("Root may write everywhere"); }
#endif
    for (const bool isBeside : { false, true })
    {
        init();
        const QString folder = QFileInfo(isBeside ? beside("") : live()).path();
        QVERIFY(lay(live(), "mail", true));
        const Tree before = lasting(treeOf(live()));
        SealedProfile one = profile();
        QCOMPARE(one.putAway().outcome, Outcome::Done);
        QCOMPARE(one.getBack().outcome, Outcome::Done);
        QVERIFY(makeEmpty(live()));
        const QFile::Permissions usual = QFile::permissions(folder);
        QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner));
        const bool isRefused = !QFile(folder + u"/new"_s).open(QIODevice::WriteOnly);
        const Outcome refused = one.goBack();
        QVERIFY(QFile::setPermissions(folder, usual));      // Else nobody could delete it.
        if (!isRefused) { QSKIP("Windows lets one write there all the same."); }
        QCOMPARE(refused, Outcome::NotNow);
        QCOMPARE(one.goBack(), Outcome::Done);
        QCOMPARE(one.getBack().outcome, Outcome::Done);
        QVERIFY(lasting(treeOf(live())) == before);
    }
}

/** The browser has lost everything while a page was open, and still shows it what is in its memory. */
void tst_vault_sealed::settlesOnlyWhatIsInTheFile()
{
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QVERIFY(makeEmpty(live()));
    one.settle();
    QVERIFY(!one.isSettled());
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    startAgain(before);
}

/** What comes out of the file lies in the clear, also if it never gets its place. The same goes for whatever else could not be deleted. */
void tst_vault_sealed::whateverIsLeftIsSaidAndGoes_data()
{
    QTest::addColumn<QString>("place");
    QTest::addColumn<bool>("isSaid");
    for (const auto* const ending : { ".rest", ".coming", ".over", ".failed" }) { QTest::newRow(ending) << u"vault/mail"_s + QLatin1StringView(ending) << true; }
    QTest::newRow("beside the profile") << u"profiles/mail.coming"_s << true;
    QTest::newRow("in its place") << u"profiles/mail"_s << true;
    QTest::newRow("in its place, with cookies") << u"profiles/mail"_s << false; // Mostly the browser has made those.
}

void tst_vault_sealed::whateverIsLeftIsSaidAndGoes()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QFETCH(QString, place);
    QFETCH(bool, isSaid);
    const QString folder = m_folder->filePath(place);
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    QCOMPARE(profile().putAway().outcome, Outcome::Done);
    QVERIFY(QDir().mkpath(folder + u"/empty"_s));
    QVERIFY(!profile().isReadable());                       // There is nothing in it.
    QVERIFY(write(folder + u"/Preferences"_s, "somebody") && (isSaid || makeEmpty(folder)));
    {
        const InTheWay somebody(folder + u"/Preferences"_s);
        SealedProfile one = profile();
        one.tidy();
        QCOMPARE(one.isReadable(), isSaid);
        QVERIFY(one.isUntidy() && one.isSealed());
        const SealedProfile::Result result = one.putAway();
        QCOMPARE(result.outcome, Outcome::Done);
        QCOMPARE(result.isRestLeft, isSaid);
    }
    SealedProfile one = profile();
    QVERIFY(one.isUntidy());
    const SealedProfile::Result result = one.putAway();
    QVERIFY(result.outcome == Outcome::Done && !result.isRestLeft);
    QVERIFY(!one.isUntidy());
    QVERIFY(!QFileInfo::exists(folder + u"/Preferences"_s));
    QVERIFY(!QFileInfo::exists(live()));
    startAgain(before);
}

/** The app could not be woken, because somebody was reading what had just been written. */
void tst_vault_sealed::whatNeverGotItsPlaceIsSaid()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    QVERIFY(!one.isReadable());
    std::unique_ptr<InTheWay> somebody;
    one.reached = [&](Step step) { if (step == Step::HandedOver) { somebody = std::make_unique<InTheWay>(beside(".coming/") + Cookies); } };
    QCOMPARE(one.getBack().outcome, Outcome::Failed);
    one.reached = {};
    QVERIFY(somebody && somebody->isThere());
    QVERIFY(one.isReadable());
    QVERIFY(one.putAway().isRestLeft);
    somebody.reset();
    QVERIFY(!one.putAway().isRestLeft && !one.isReadable());
    startAgain(before);
}

/** The folder itself is a name and nothing more. */
void tst_vault_sealed::anEmptyFolderIsNoReasonToWarn()
{
    QVERIFY(lay(live(), "mail", true));
    SealedProfile one = profile();
    one.reached = [&](Step step) { if (step == Step::FileDeleted) { static_cast<void>(QDir().mkpath(beside(".rest/new"))); } };
    const SealedProfile::Result result = one.putAway();
    QVERIFY(QFileInfo::exists(beside(".rest")));
    QVERIFY(result.outcome == Outcome::Done && !result.isRestLeft && !one.isReadable());
}

/** It is written again in a while, and not every few seconds. */
void tst_vault_sealed::saysThatItWasWrittenForNothing()
{
    if (!InTheWay::isPossible()) { QSKIP("Here nobody can be in the way."); }
    QVERIFY(lay(live(), "mail", true));
    SealedProfile one = profile();
    {
        const InTheWay somebody(live(u"Preferences"_s));
        const SealedProfile::Result result = one.putAway();
        QVERIFY(result.outcome == Outcome::NotNow && !result.hasWritten);
    }
#ifndef Q_OS_WIN
    if (::geteuid() == 0) { QSKIP("Everybody lets root read"); }
#endif
    std::unique_ptr<Alone> somebody;
    one.reached = [&](Step step) { if (step == Step::CodeMoved) { somebody = std::make_unique<Alone>(beside(".rest/Preferences")); } };
    const SealedProfile::Result result = one.putAway();
    QVERIFY(result.outcome != Outcome::Done && result.hasWritten);
}

/** Only waking counts. Right after the start of the PC everything takes long. */
void tst_vault_sealed::remembersWhatTakesLong()
{
    QVERIFY(lay(live(), "mail", true));
    bool isSlow = true;
    const auto takesLong = [&](Step step) { if (step == Step::Begun && isSlow) { QThread::msleep(SealedProfile::SlowMs + 50); } };
    QCOMPARE(profile().putAway().outcome, Outcome::Done);
    {
        SealedProfile first = profile();
        first.reached = takesLong;
        QCOMPARE(first.getBack().outcome, Outcome::Done);
        QVERIFY(!first.isSlow());
        QCOMPARE(first.putAway().outcome, Outcome::Done);
        QCOMPARE(first.getBack().outcome, Outcome::Done);
        QVERIFY(first.isSlow());
        QVERIFY(read(beside(".slow")).toDouble() == 0 && read(beside(".slow")).endsWith(" ms\n"));
        QCOMPARE(first.putAway().outcome, Outcome::Done);   // At "Quit".
    }
    SealedProfile next = profile();
    next.reached = takesLong;
    next.tidy();
    QCOMPARE(next.getBack().outcome, Outcome::Done);
    QVERIFY(next.isSlow());                                 // Still.
    QCOMPARE(next.putAway().outcome, Outcome::Done);
    isSlow = false;
    QCOMPARE(next.getBack().outcome, Outcome::Done);
    QVERIFY(!next.isSlow());
}

void tst_vault_sealed::forgetsEverything()
{
    QVERIFY(lay(live(), "mail", true));
    QVERIFY(lay(m_folder->filePath(u"vault/mail2.rest"_s), "other", true));
    for (const char* const folder : { ".rest", ".coming", ".over", ".code", ".failed" }) { QVERIFY(lay(beside(folder), "mail", true)); }
    for (const char* const file : { ".sealed", ".open", ".new", ".slow", ".damaged" }) { QVERIFY(write(beside(file), "mail")); }
    QVERIFY(profile().forget());
    QCOMPARE(namesBeside(), QStringList { u"mail2.rest"_s });
    QVERIFY(QFileInfo::exists(live(Cookies)));              // That one is the browser's.
    QVERIFY(QDir(live()).removeRecursively());
    QVERIFY(!profile().needsGettingBack());
}

/** With vault.json lost, nobody may be kept from the program by files that need no key. */
void tst_vault_sealed::needsNoKeyForWhatIsClear()
{
    const VaultFiles files(m_folder->filePath(u"vault"_s));
    for (const char* const ending : { ".rest", ".coming", ".new", ".code", ".over", ".slow", ".failed", ".damaged" })
    {
        QVERIFY(write(beside(ending), "x"));
    }
    for (const char* const name : { "vault/not-encrypted", "vault/not-encrypted.new" }) { QVERIFY(write(m_folder->filePath(QLatin1StringView(name)), "x")); }
    QVERIFY(!files.hasData());
    for (const char* const ending : { ".sealed", ".open" })
    {
        QVERIFY(write(beside(ending), "x"));
        QVERIFY(files.hasData());
        QVERIFY(QFile::remove(beside(ending)));
    }
}

void tst_vault_sealed::knowsWhatIsWrittenOnce()
{
    for (const char* const name : { "Cache/Cache_Data/f_000001", "f_0a1b2c3", "x/0123456789abcdef_0", "0123456789abcdef_1" })
    {
        QVERIFY2(SealedProfile::isWrittenOnce(name), name);
    }
    for (const char* const name : { "Cache/Cache_Data/index", "data_1", "f_00001", "f_00000g", "0123456789abcdef_s", "0123456789abcdef_01",
                                    "0123456789abcde_0", "todelete_0123456789abcdef_0", "Network/Cookies", "000003.ldb", "f_000001/x", "" })
    {
        QVERIFY2(!SealedProfile::isWrittenOnce(name), name);
    }
}

#ifdef Q_OS_WIN
/** Another program that has a file open, until it is ended. */
static int hold(const QString& path, const QString& how)
{
    const DWORD share = how == "alone"_L1 ? 0 : how == "reading"_L1 ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    const std::wstring name = QDir::toNativeSeparators(path).toStdWString();
    const HANDLE file = CreateFileW(name.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr);
    std::puts(file == INVALID_HANDLE_VALUE ? "no" : "held");
    std::fflush(stdout);
    Sleep(60'000);
    return 0;
}
#endif

void tst_vault_sealed::isGivenBack()
{
    QVERIFY(lay(live(), "mail"));
    const Tree before = treeOf(live());
    SealedProfile one = profile();
    QCOMPARE(one.encryptedBytes(), quint64(0));
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    const QByteArray sealed = read(beside(".sealed"));
    QCOMPARE(one.encryptedBytes(), quint64(sealed.size()));

    QCOMPARE(one.giveBack().outcome, Outcome::Done);
    QCOMPARE(treeOf(live()), before);
    QCOMPARE(namesBeside(), QStringList { u"mail.open"_s }); // Until the whole vault goes.
    QCOMPARE(one.giveBack().outcome, Outcome::Done);        // By the next start, once more.
    QCOMPARE(treeOf(live()), before);
    QCOMPARE(one.encryptedBytes(), quint64(0));

    one.undoGiveBack();
    QVERIFY(!QFileInfo::exists(live()) && one.isSealed());
    QCOMPARE(read(beside(".sealed")), sealed);
    QCOMPARE(namesBeside(), QStringList({ u"mail.code"_s, u"mail.sealed"_s }));
    one.undoGiveBack();
    QVERIFY(one.isSealed());
    QCOMPARE(one.getBack().outcome, Outcome::Done);
    QCOMPARE(treeOf(live()), before);
}

/** What is on the disk is read again before it counts. */
void tst_vault_sealed::isNotGivenBackWhenItIsNotTheSame()
{
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QCOMPARE(one.putAway().outcome, Outcome::Done);
    const QByteArray sealed = read(beside(".sealed"));
    for (const QString& name : { Cookies, Cached + u'1' })
    {
        one.reached = [&](Step step)
        {
            if (step != Step::Unpacked) { return; }
            QByteArray bytes = read(beside(".coming/") + name);
            QVERIFY(!bytes.isEmpty());
            bytes[bytes.size() / 2] = char(bytes[bytes.size() / 2] ^ 1);
            QVERIFY(write(beside(".coming/") + name, bytes));
        };
        QCOMPARE(one.giveBack().outcome, Outcome::Failed);
        QVERIFY(!QFileInfo::exists(live()) && one.isSealed());
        QCOMPARE(read(beside(".sealed")), sealed);
        QCOMPARE(namesBeside(), QStringList({ u"mail.code"_s, u"mail.sealed"_s }));
    }
    one.reached = {};
    QCOMPARE(one.giveBack().outcome, Outcome::Done);
    startAgain(before);
}

/** It may be newer than the file beside it. */
void tst_vault_sealed::whatWasInTheClearIsNotUndone()
{
    QVERIFY(lay(live(), "mail", true));
    {
        SealedProfile one = profile();
        QCOMPARE(one.putAway().outcome, Outcome::Done);
        QCOMPARE(one.getBack().outcome, Outcome::Done);
    }
    QVERIFY(write(live(Cookies), "a newer sign-in " + Mark));
    const Tree before = lasting(treeOf(live()));
    SealedProfile one = profile();
    QCOMPARE(one.giveBack().outcome, Outcome::Done);
    one.undoGiveBack();
    QCOMPARE(lasting(treeOf(live())), before);
    startAgain(before);
}

void tst_vault_sealed::comesBackThoughTheFolderAroundItIsGone()
{
    QVERIFY(lay(live(), "mail", true));
    const Tree before = lasting(treeOf(live()));
    QCOMPARE(profile().putAway().outcome, Outcome::Done);
    QVERIFY(QDir(m_folder->path()).rmdir(u"profiles"_s));
    startAgain(before);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList arguments = app.arguments();
#ifdef Q_OS_WIN
    if (arguments.value(1) == WorkSwitch) { return workIt(arguments.sliced(2)); }
    if (arguments.value(1) == HoldSwitch) { return hold(arguments.value(2), arguments.value(3)); }
#endif
    tst_vault_sealed test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_vault_sealed.moc"
