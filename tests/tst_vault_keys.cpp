/**
 * @file tst_vault_keys.cpp
 * @brief Where the key to the vault is kept: a file, a keyring in every mood, Windows' protection for the account, a passphrase.
 *
 * The rule that all of these tests are about: whatever is missing, silent, forgetful or ended in the middle, the key that has
 * encrypted something is never lost and never replaced.
 */
#include "vault/Passphrase.h"
#include "vault/PrivateFile.h"
#include "vault/Vault.h"
#ifdef COMMSHUB_DBUS
#include "PretendKeyring.h"
#endif
#ifdef Q_OS_UNIX
#include "Helper.h"
#include <csignal>
#include <sys/stat.h>
#endif

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <algorithm>
#include <optional>
#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

using namespace hub;
using namespace Qt::StringLiterals;

using State = VaultAnswer::State;

#ifdef Q_OS_LINUX
/**
 * What the program does to its files, for killedWhileItChanges(): it ends before the step with the number `lastStep`. The system's
 * own functions of these names are not asked in this program, nor by the libraries in it.
 */
static int lastStep = 0;                                    // 0: never.
static int steps = 0;

static void takeStep()
{
    if (++steps == lastStep) { ::raise(SIGKILL); }
}

extern "C" int rename(const char* from, const char* to) noexcept
{
    takeStep();
    return int(::syscall(SYS_renameat, AT_FDCWD, from, AT_FDCWD, to));
}
extern "C" int unlink(const char* path) noexcept
{
    takeStep();
    return int(::syscall(SYS_unlinkat, AT_FDCWD, path, 0));
}
extern "C" int fsync(int file)
{
    takeStep();
    return int(::syscall(SYS_fsync, file));
}
#endif

namespace
{

/** Path below the folder, and what is in it. */
using Tree = QMap<QString, QByteArray>;

Tree treeOf(const QString& folder)
{
    Tree tree;
    QDirIterator files(folder, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (files.hasNext())
    {
        QFile file(files.next());
        tree.insert(QDir(folder).relativeFilePath(file.fileName()), file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("cannot be read"));
    }
    return tree;
}

void putTree(const QString& folder, const Tree& tree)
{
    for (const QFileInfo& entry : QDir(folder).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
    {
        if (entry.isDir()) { QDir(entry.filePath()).removeRecursively(); }
        else { QFile::remove(entry.filePath()); }
    }
    for (const auto& [path, bytes] : tree.asKeyValueRange())
    {
        const QString whole = folder + u'/' + path;
        QDir().mkpath(QFileInfo(whole).path());
        QFile file(whole);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) { qFatal("Cannot write %s", qPrintable(whole)); }
    }
}

bool same(const MasterKeys& a, const MasterKeys& b)
{
    return !a.empty() && std::ranges::equal(a, b, [](const MasterKey& x, const MasterKey& y) { return x.id == y.id && x.key == y.key; });
}

/** Everything lies in one folder: the vault, a "home" for the key file, and the place for a key on trial. */
VaultPlaces placesIn(const QString& folder, KeyringPatience patience = {})
{
    return { folder + "/vault"_L1, folder + "/home/state/"_L1, folder + "/tmp/trial-"_L1, patience };
}

const KeyringPatience Short { 400, 600, 1200 };

/** On a thread of its own, because ours is the keyring. */
template <class Work>
auto aside(const Work& work)
{
    std::optional<decltype(work())> result;
    const std::unique_ptr<QThread> thread(QThread::create([&] { result = work(); }));
    QEventLoop loop;
    QObject::connect(thread.get(), &QThread::finished, &loop, &QEventLoop::quit);
    thread->start();
    loop.exec();
    thread->wait();
    return *std::move(result);
}

struct Started
{
    VaultAnswer answer;
    bool hasMoved = false;
    VaultAnswer after;                                      ///< Once everything has settled.
};

} // namespace

class TestVaultKeys final : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void aPassphrase();
    void aPassphraseInAnyLetters();
    void aPassphraseThatCannotBeTyped();
    void aChangeNeverBeginsAnew();
    void backToThisComputer();
    void whatIsLockedAsksOnly();
    void theWindowsDoNotWait();
#ifdef Q_OS_WIN
    void windowsKeepsIt();
#endif
#ifdef Q_OS_LINUX
    void killedWhileItChanges_data();
    void killedWhileItChanges();
#endif
#ifdef Q_OS_UNIX
    void noKeyringNoQuestion();
    void aKeyFileThatWasCopiedBack();
#endif
#ifdef COMMSHUB_DBUS
    void aKeyringIsOnTrialFirst();
    void nobodyIsAskedAtTheFirstStart_data();
    void nobodyIsAskedAtTheFirstStart();
    void aFileMovesOnceTheKeyringIsOpen();
    void aKeyringThatForgets_data();
    void aKeyringThatForgets();
    void theKeyringOutlivesTheFile();
    void aLockedKeyringAsksOnce_data();
    void aLockedKeyringAsksOnce();
    void theKeyringComesLater();
    void aCopyOfTheFolder_data();
    void aCopyOfTheFolder();
    void theKeyIsNotThere();
    void goneInTheMiddle_data();
    void goneInTheMiddle();
    void endedAnywhere();
    void killedAnywhere_data();
    void killedAnywhere();
    void aPassphraseTakesTheOldKeyAway();
    void whatIsTurnedOffTakesItsKeyAlong();
    void whatIsTurnedOffLeavesTheKeyOfAnother();
    void aNewVaultTakesTheOldKeysAlong();
    void aFileForTheNextStart_data();
    void aFileForTheNextStart();
    void aWalletThatSaysItIsLocked();
    void aKeyringWithoutPassword();
    void leavingInTheMiddle();
#endif

private:
    QString path(const QString& name) const { return m_folder->filePath(name); }
    VaultPlaces places() const
    {
        VaultPlaces all = placesIn(m_folder->path(), m_patience);
        all.folder = path(m_vault);
        if (m_hasOnlyHome) { all.trialKeyFile = all.keyFile; }
        return all;
    }
    /** One start of the program. */
    Started start(const QString& passphrase = {}) const;
    /** Empty: back to this computer. */
    VaultChange changed(const QString& passphrase, const QString& before = {}) const;
    bool change(const QString& passphrase, const QString& before = {}) const { return changed(passphrase, before) == VaultChange::Done; }
    QJsonObject unlock() const;
    /** From now on there is something to lose. */
    void encryptSomething() const;
    /** False: something is left, and it is to be tried again. */
    bool dissolve() const { return aside([&] { return VaultKeeper(places(), m_never).dissolve(); }); }
    void compareKeys(const MasterKeys& keys) const { QVERIFY2(same(keys, m_keys), "These are other keys"); }

    std::unique_ptr<QTemporaryDir> m_folder;
    MasterKeys m_keys;
    KeyringPatience m_patience;                             ///< As in the program. Shorter where the keyring is to say nothing.
    QString m_vault;                                        ///< The one that is opened. Another one is a copy of it.
    bool m_hasOnlyHome = false;                             ///< No other place would stay when the computer is switched off.
    std::atomic<bool> m_never = false;
};

void TestVaultKeys::init()
{
    m_folder = std::make_unique<QTemporaryDir>();
    QVERIFY(m_folder->isValid());
    m_keys.clear();
    m_patience = {};
    m_hasOnlyHome = false;
    m_vault = u"vault"_s;
}

Started TestVaultKeys::start(const QString& passphrase) const
{
    return aside([&]
    {
        VaultKeeper keeper(places(), m_never);
        Started started { keeper.open(secretFrom(passphrase)), false, {} };
        started.hasMoved = keeper.settle();
        started.after = keeper.place();
        return started;
    });
}

VaultChange TestVaultKeys::changed(const QString& passphrase, const QString& before) const
{
    return aside([&]
    {
        VaultKeeper keeper(places(), m_never);
        const SecretText old = secretFrom(before);
        return passphrase.isEmpty() ? keeper.useThisComputer(old) : keeper.usePassphrase(secretFrom(passphrase), old);
    });
}

QJsonObject TestVaultKeys::unlock() const
{
    QFile file(path(m_vault + u"/vault.json"_s));
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object().value(u"unlock"_s).toObject() : QJsonObject();
}

void TestVaultKeys::encryptSomething() const
{
    QVERIFY(QDir().mkpath(path(u"vault/profiles/gmail/data"_s)));
    QFile file(path(u"vault/profiles/gmail/data/Cookies"_s));
    QVERIFY(file.open(QIODevice::WriteOnly) && file.write("encrypted") > 0);
}

// ----------------------------------------------------------------------------------------------------------- a passphrase

void TestVaultKeys::aPassphrase()
{
    m_keys = start().answer.keys;
    encryptSomething();
    QVERIFY(change(u"Grüße 1"_s));
    QCOMPARE(unlock().value(u"by"_s).toString(), u"passphrase"_s);
    QVERIFY(!unlock().contains(u"protected"_s) && !unlock().contains(u"old"_s));
    for (const QString& file : treeOf(m_folder->path()).keys()) { QVERIFY2(!file.endsWith(".key"_L1), qPrintable(file)); }

    const Started right = start(u"Grüße 1"_s);
    QCOMPARE(right.answer.state, State::Open);
    QCOMPARE(right.answer.place, KeyPlace::Passphrase);
    compareKeys(right.answer.keys);
    // Another keyboard puts the two dots there by themselves.
    compareKeys(start(u"Gru\u0308ße 1"_s).answer.keys);
    for (const QString& wrong : { u""_s, u"grüße 1"_s, u"Grüße 1 "_s, u"Grüße"_s })
    {
        const Started answer = start(wrong);
        QCOMPARE(answer.answer.state, State::NeedsPassphrase);
        QCOMPARE(answer.answer.why, wrong.isEmpty() ? KeyAnswer::NotThere : KeyAnswer::Wrong);
        QVERIFY(answer.answer.keys.empty());
    }

    const Tree before = treeOf(m_folder->path());
    QCOMPARE(changed(u"another one"_s, u"wrong"_s), VaultChange::WrongPassphrase);
    QCOMPARE(changed(u"another one"_s), VaultChange::WrongPassphrase);
    QCOMPARE(changed({}, u"wrong"_s), VaultChange::WrongPassphrase);
    QCOMPARE(treeOf(m_folder->path()), before);
    QVERIFY(change(u"another one"_s, u"Grüße 1"_s));
    QCOMPARE(start(u"Grüße 1"_s).answer.state, State::NeedsPassphrase);
    compareKeys(start(u"another one"_s).answer.keys);
}

/** As long as it likes, and as another keyboard writes the same letters. */
void TestVaultKeys::aPassphraseInAnyLetters()
{
    m_keys = start().answer.keys;
    encryptSomething();
    const QString endless = QString(30'000, u'x') + u"y"_s; // About as much as the field takes.
    struct Way { QString set; QString typed; QString wrong; };
    QString before;
    for (const Way& way : { Way { endless, endless, endless.chopped(1) }, Way { u"правильная лошадь"_s, u"правильная лошадь"_s, u"Правильная лошадь"_s },
                            Way { u"正しい馬の電池"_s, u"正しい馬の電池"_s, u"正しい馬の電地"_s }, Way { u"حصان صحيح"_s, u"حصان صحيح"_s, u"حصانصحيح"_s },
                            Way { u"한국어 암호"_s, u"한국어 암호"_s.normalized(QString::NormalizationForm_D), u"한국어 암허"_s },
                            Way { u"１２３４ａｂｃｄ"_s, u"1234abcd"_s, u"1234abce"_s }, Way { u"🐎🔋📎🐎🔋📎🐎🔋"_s, u"🐎🔋📎🐎🔋📎🐎🔋"_s, u"🐎🔋📎🐎🔋📎🐎📎"_s },
                            Way { u"  two spaces  "_s, u"  two spaces  "_s, u"two spaces"_s } })
    {
        QVERIFY2(change(way.set, before), qPrintable(way.set.left(8)));
        const Started right = start(way.typed);
        QVERIFY2(right.answer.state == State::Open, qPrintable(way.set.left(8)));
        compareKeys(right.answer.keys);
        QCOMPARE(start(way.wrong).answer.state, State::NeedsPassphrase);
        before = way.typed;
    }
}

/** Its folder is mounted with the keys that it has now. Others would make everything that is written from here on unreadable. */
void TestVaultKeys::aChangeNeverBeginsAnew()
{
    const auto lose = [this](const char* what) { QVERIFY2(QDir(path(QString::fromLatin1(what))).removeRecursively(), what); };
    start();                                                // Nothing is encrypted yet, or this program has not seen it yet.
    const Tree made = treeOf(m_folder->path());
    QCOMPARE(changed({}), VaultChange::Done);
#ifndef Q_OS_WIN                                            // There is nothing to lose: what Windows encrypts is in vault.json itself.
    lose("home");
    const Tree before = treeOf(m_folder->path());
    QCOMPARE(changed(u"passphrase"_s), VaultChange::Failed);
    QCOMPARE(changed({}), VaultChange::Failed);
    QCOMPARE(treeOf(m_folder->path()), before);
#endif
    lose("vault");
    QCOMPARE(changed(u"passphrase"_s), VaultChange::Failed);
    QCOMPARE(treeOf(m_folder->path()), Tree());
    putTree(m_folder->path(), made);
    QCOMPARE(changed(u"passphrase"_s), VaultChange::Done);
    QCOMPARE(changed(u"another one"_s, u"wrong"_s), VaultChange::WrongPassphrase);
}

void TestVaultKeys::aPassphraseThatCannotBeTyped()
{
    m_keys = start().answer.keys;
    encryptSomething();
    std::atomic<bool> never = false;
    SecretKey key;
    QJsonObject how;
    QVERIFY(!Passphrase(u"").keep(u"id"_s, key, how));
    QVERIFY(Passphrase(u"x").keep(u"id"_s, key, how));
    // Somebody has changed the numbers. That may not take all day, nor all memory.
    QElapsedTimer clock;
    clock.start();
    for (const QString& name : { u"memoryKb"_s, u"passes"_s, u"lanes"_s, u"rounds"_s })
    {
        if (!how.contains(name)) { continue; }
        for (const QJsonValue& value : { QJsonValue(0), QJsonValue(-1), QJsonValue(4e9), QJsonValue(1e30), QJsonValue(u"many"_s) })
        {
            QJsonObject changed = how;
            changed.insert(name, value);
            SecretKey found;
            QCOMPARE(Passphrase(u"x").fetch(u"id"_s, changed, [](const SecretKey&) { return true; }, found), KeyAnswer::NoAnswer);
        }
    }
    for (const auto& [name, value] : { std::pair(u"kdf"_s, u"rot13"_s), std::pair(u"salt"_s, u"AAAA"_s) })
    {
        QJsonObject changed = how;
        changed.insert(name, value);
        SecretKey found;
        QCOMPARE(Passphrase(u"x").fetch(u"id"_s, changed, [](const SecretKey&) { return true; }, found), KeyAnswer::NoAnswer);
    }
    QVERIFY(clock.elapsed() < 5000);
}

void TestVaultKeys::backToThisComputer()
{
    m_keys = start().answer.keys;
    encryptSomething();
    QVERIFY(change(u"passphrase"_s));
    QVERIFY(change({}, u"passphrase"_s));
    const Started now = start();
    QCOMPARE(now.answer.state, State::Open);
    QVERIFY(now.answer.place != KeyPlace::Passphrase);
    compareKeys(now.answer.keys);
    QVERIFY(!unlock().contains(u"salt"_s));
    QVERIFY(change({}));                                    // It is there already.
    compareKeys(start().answer.keys);
}

void TestVaultKeys::whatIsLockedAsksOnly()
{
    // An empty vault behind a passphrase is no reason to throw the passphrase away.
    start();
    QVERIFY(change(u"passphrase"_s));
    const Tree before = treeOf(m_folder->path());
    QCOMPARE(start().answer.state, State::NeedsPassphrase);
    QCOMPARE(start(u"wrong"_s).answer.state, State::NeedsPassphrase);
    QCOMPARE(treeOf(m_folder->path()), before);
}

// ------------------------------------------------------------------------------------------- the thread of the windows

void TestVaultKeys::theWindowsDoNotWait()
{
    Vault vault(places());
    QSignalSpy opened(&vault, &Vault::opened);
    QSignalSpy changed(&vault, &Vault::changed);
    vault.open();
    QCOMPARE(opened.count(), 0);
    QVERIFY(opened.wait(20000));
    QCOMPARE(vault.answer().state, State::Open);
    m_keys = vault.answer().keys;
    QVERIFY(!m_keys.empty());
    vault.forgetKeys();
    QVERIFY(vault.answer().keys.empty());
    QCOMPARE(vault.answer().state, State::Open);

    QElapsedTimer clock;
    clock.start();
    vault.usePassphrase(u"passphrase");                     // All of these one after the other, and none of them here.
    vault.open(u"wrong");
    vault.useThisComputer(u"passphrase");
    vault.open();
    QVERIFY(clock.elapsed() < 100);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 3, 20000);
    QCOMPARE(changed.count(), 2);
    for (const QVariantList& one : changed) { QCOMPARE(one.at(0).value<VaultChange>(), VaultChange::Done); }
    QCOMPARE(vault.answer().state, State::Open);
    QVERIFY(vault.answer().place != KeyPlace::Passphrase);
    compareKeys(vault.answer().keys);
}

#ifdef Q_OS_LINUX
/** killedWhileItChanges() ends this one. */
static int runChange(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    const std::atomic<bool> never = false;
    VaultKeeper keeper(placesIn(arguments.value(2)), never);
    lastStep = arguments.value(3).toInt();
    const SecretText before = secretFrom(arguments.value(4));
    const SecretText after = secretFrom(arguments.value(5));
    return (after.empty() ? keeper.useThisComputer(before) : keeper.usePassphrase(after, before)) == VaultChange::Done ? 0 : 1;
}

void TestVaultKeys::killedWhileItChanges_data()
{
    QTest::addColumn<QString>("before");
    QTest::addColumn<QString>("after");
    QTest::addRow("set") << QString() << u"new"_s;
    QTest::addRow("change") << u"old"_s << u"new"_s;
    QTest::addRow("remove") << u"old"_s << QString();
}

/** For real, before each thing that it does to a file. What opened it so far does so still, or what is new does already. */
void TestVaultKeys::killedWhileItChanges()
{
    QFETCH(QString, before);
    QFETCH(QString, after);
    m_keys = start().answer.keys;
    encryptSomething();
    if (!before.isEmpty()) { QVERIFY(change(before)); }
    const Tree tree = treeOf(m_folder->path());
    int withNew = 0;
    for (int at = 1; at < 60; ++at)
    {
        putTree(m_folder->path(), tree);
        QProcess program;
        startSelf(program, { u"--change"_s, m_folder->path(), QString::number(at), before, after });
        QVERIFY(program.waitForFinished(60000));
        const bool wasKilled = program.exitStatus() == QProcess::CrashExit;
        Started now = start(after);
        const bool isNew = now.answer.state == State::Open && (now.after.place == KeyPlace::Passphrase) == !after.isEmpty();
        if (!isNew) { now = start(before); }
        QVERIFY2(now.answer.state == State::Open, qPrintable(QString::number(at)));
        compareKeys(now.answer.keys);
        QVERIFY(isNew || withNew == 0);                     // Once it holds, it holds.
        withNew += isNew ? 1 : 0;
        // Whichever of the two it is: at the next start both files say the same, and nothing that opens it lies beside a passphrase.
        const Tree settled = treeOf(m_folder->path());
        QCOMPARE(settled.value(u"vault/vault.json"_s), settled.value(u"vault/vault.good.json"_s));
        if (!(isNew ? after : before).isEmpty())
        {
            for (const QString& file : settled.keys()) { QVERIFY2(!file.endsWith(".key"_L1), qPrintable(QString::number(at))); }
        }
        if (!wasKilled)
        {
            QCOMPARE(program.exitCode(), 0);
            QVERIFY(isNew && at > 6 && withNew > 1);
            return;
        }
    }
    QFAIL("It never came to its end.");
}
#endif

#ifdef Q_OS_WIN
void TestVaultKeys::windowsKeepsIt()
{
    const Started first = start();
    QCOMPARE(first.answer.state, State::Open);
    QCOMPARE(first.answer.place, KeyPlace::Windows);
    QVERIFY(!first.hasMoved);
    m_keys = first.answer.keys;
    encryptSomething();
    compareKeys(start().answer.keys);
    QCOMPARE(unlock().value(u"by"_s).toString(), u"windows"_s);

    // Another account, another PC, or a new password that was set by somebody else.
    Tree tree = treeOf(m_folder->path());
    const Tree whole = tree;
    for (const QString& name : { u"vault/vault.json"_s, u"vault/vault.good.json"_s })
    {
        QJsonObject json = QJsonDocument::fromJson(tree.value(name)).object();
        QByteArray guarded = QByteArray::fromBase64(json.value(u"unlock"_s)[u"protected"_s].toString().toLatin1());
        for (char& byte : guarded) { byte = char(byte ^ 0x55); }
        json.insert(u"unlock"_s, QJsonObject { { u"by"_s, u"windows"_s }, { u"protected"_s, QString::fromLatin1(guarded.toBase64()) } });
        tree.insert(name, QJsonDocument(json).toJson());
    }
    putTree(m_folder->path(), tree);
    const Started other = start();
    QCOMPARE(other.answer.state, State::NoKey);
    QCOMPARE(other.answer.place, KeyPlace::Windows);
    QCOMPARE(treeOf(m_folder->path()), tree);
    putTree(m_folder->path(), whole);
    compareKeys(start().answer.keys);
}
#endif

#ifdef Q_OS_UNIX
void TestVaultKeys::noKeyringNoQuestion()
{
    const Started first = start();
    QCOMPARE(first.answer.state, State::Open);
    QCOMPARE(first.answer.place, KeyPlace::KeyFile);
    QVERIFY(first.answer.file.startsWith(path(u"home/state/"_s)) && first.answer.file.endsWith(".key"_L1));
    struct stat about {};
    QCOMPARE(::stat(QFile::encodeName(first.answer.file).constData(), &about), 0);
    QCOMPARE(about.st_mode & 0777u, 0600u);
    QCOMPARE(::stat(QFile::encodeName(path(u"home/state"_s)).constData(), &about), 0);
    QCOMPARE(about.st_mode & 0777u, 0700u);
    m_keys = first.answer.keys;
    encryptSomething();
    const Started second = start();
    compareKeys(second.answer.keys);
    QVERIFY(!second.hasMoved);

    // Nothing in the folder of the vault opens it.
    const QString key = QString::fromLatin1(treeOf(m_folder->path()).value(QDir(m_folder->path()).relativeFilePath(first.answer.file)));
    QCOMPARE(key.size(), 64);
    for (const QByteArray& content : treeOf(path(u"vault"_s))) { QVERIFY(!content.contains(key.toLatin1())); }
}

void TestVaultKeys::aKeyFileThatWasCopiedBack()
{
    const Started first = start();
    m_keys = first.answer.keys;
    encryptSomething();
    // Another user name, another place for such files: what vault.json remembers is not there any more.
    const VaultPlaces old = places();
    QVERIFY(QDir().rename(path(u"home"_s), path(u"new home"_s)));
    VaultPlaces now = old;
    now.keyFile = path(u"new home/state/"_s);
    const QString file = QDir(path(u"new home/state"_s)).entryInfoList(QDir::Files).value(0).filePath();
    QVERIFY(QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadOther | QFile::ReadGroup));
    const VaultAnswer moved = aside([&] { return VaultKeeper(now, m_never).open(); });
    compareKeys(moved.keys);
    struct stat about {};
    QCOMPARE(::stat(QFile::encodeName(file).constData(), &about), 0);
    QCOMPARE(about.st_mode & 0777u, 0600u);
    QCOMPARE(start().answer.state, State::NoKey);           // The other way round it is remembered: another session, another variable.
    now.keyFile = path(u"nowhere/"_s);
    QVERIFY(QDir().rename(path(u"new home"_s), path(u"home"_s)));
    compareKeys(aside([&] { return VaultKeeper(now, m_never).open(); }).keys);
}
#endif

// --------------------------------------------------------------------------------------------------------- the keyring
#ifdef COMMSHUB_DBUS

void TestVaultKeys::aKeyringIsOnTrialFirst()
{
    PretendKeyring keyring;
    const Started first = start();
    QCOMPARE(first.answer.state, State::Open);
    QCOMPARE(first.answer.place, KeyPlace::KeyFileOnTrial);
    QVERIFY(first.answer.file.startsWith(path(u"tmp/trial-"_s)));
    // Systems clear away what is older than a month there, and it may take longer until the keyring is started again.
    const auto isSafe = [&] { return QFileInfo(first.answer.file).lastModified() > QDateTime::currentDateTime().addMonths(6); };
    QVERIFY(isSafe());
    QVERIFY(!QFileInfo::exists(path(u"home"_s)));           // A copy of the home folder does not have the key.
    m_keys = first.answer.keys;
    encryptSomething();
    QCOMPARE(keyring.items.size(), 1);
    QCOMPARE(keyring.items.first().label, u"Comms Hub: key of your apps' data"_s);
    QCOMPARE(keyring.items.first().attributes.value(u"application"_s), u"com.garyyang.commshub.native"_s);
    QCOMPARE(keyring.items.first().attributes.size(), 2);
    QCOMPARE(keyring.items.first().value.size(), 64);
    QCOMPARE(keyring.questions, 0);

    // The same keyring proves nothing.
    const Started second = start();
    compareKeys(second.answer.keys);
    QVERIFY(!second.hasMoved);
    QCOMPARE(second.after.place, KeyPlace::KeyFileOnTrial);

    keyring.restart();
    const Started third = start();
    compareKeys(third.answer.keys);
    QVERIFY(third.hasMoved);
    QCOMPARE(third.after.place, KeyPlace::GnomeKeyring);
    QCOMPARE(unlock(), QJsonObject({ { u"by"_s, u"keyring"_s }, { u"service"_s, u"gnome"_s } }));
    for (const QString& file : treeOf(m_folder->path()).keys()) { QVERIFY2(!file.endsWith(".key"_L1), qPrintable(file)); }

    const Started fourth = start();
    compareKeys(fourth.answer.keys);
    QCOMPARE(fourth.answer.place, KeyPlace::GnomeKeyring);
    QVERIFY(!fourth.hasMoved);
    QCOMPARE(keyring.items.size(), 1);
    QCOMPARE(keyring.questions, 0);
}

void TestVaultKeys::nobodyIsAskedAtTheFirstStart_data()
{
    QTest::addColumn<QString>("what");
    for (const char* what : { "locked", "no default collection", "only for this session", "wants to ask before it keeps something", "says nothing",
                              "falls silent", "forgets at once", "gives back something else" })
    {
        QTest::addRow("%s", what) << QString::fromLatin1(what);
    }
}

void TestVaultKeys::nobodyIsAskedAtTheFirstStart()
{
    QFETCH(QString, what);
    PretendKeyring keyring;
    keyring.user = PretendKeyring::User::Opens;             // Would be, if anybody asked.
    if (what == "locked"_L1) { keyring.collections[u"login"_s] = true; }
    if (what == "no default collection"_L1) { keyring.standard.clear(); }
    if (what == "only for this session"_L1) { keyring.standard = u"session"_s; keyring.collections = { { u"session"_s, false } }; }
    if (what.startsWith("wants"_L1)) { keyring.asksBeforeKeeping = true; }
    if (what == "says nothing"_L1) { keyring.silentAt = u"*"_s; }
    if (what == "falls silent"_L1) { keyring.silentAt = u"CreateItem"_s; }
    keyring.forgetsAtOnce = what == "forgets at once"_L1;
    keyring.garbles = what == "gives back something else"_L1;

    if (what == "says nothing"_L1 || what == "falls silent"_L1) { m_patience = Short; }
    QElapsedTimer clock;
    clock.start();
    const Started first = start();
    QVERIFY(clock.elapsed() < 15000);
    QCOMPARE(first.answer.state, State::Open);
    QCOMPARE(first.answer.place, KeyPlace::KeyFile);
    QCOMPARE(keyring.questions, 0);
    QVERIFY(!keyring.calls.contains(u"Unlock"_s) && !keyring.calls.contains(u"Prompt"_s));
    QCOMPARE(keyring.calls.contains(u"Dismiss"_s), what.startsWith("wants"_L1));
    m_keys = first.answer.keys;
    encryptSomething();
    keyring.end();
    compareKeys(start().answer.keys);
}

void TestVaultKeys::aFileMovesOnceTheKeyringIsOpen()
{
    PretendKeyring keyring;
    keyring.collections[u"login"_s] = true;
    const Started first = start();
    QCOMPARE(first.after.place, KeyPlace::KeyFile);
    m_keys = first.answer.keys;
    encryptSomething();
    QVERIFY(!start().hasMoved);

    keyring.collections[u"login"_s] = false;
    const Started lent = start();
    QCOMPARE(lent.answer.place, KeyPlace::KeyFile);
    QVERIFY(lent.hasMoved);
    QCOMPARE(lent.after.place, KeyPlace::KeyFileOnTrial);
    QVERIFY(QFileInfo::exists(lent.answer.file));

    keyring.restart();
    keyring.collections[u"login"_s] = true;                 // Not yet open again: nothing is decided, and nobody asked.
    QVERIFY(!start().hasMoved);
    QVERIFY(QFileInfo::exists(lent.answer.file));
    keyring.collections[u"login"_s] = false;
    const Started moved = start();
    QVERIFY(moved.hasMoved);
    QCOMPARE(moved.after.place, KeyPlace::GnomeKeyring);
    QVERIFY(!QFileInfo::exists(lent.answer.file));
    compareKeys(start().answer.keys);
    QCOMPARE(keyring.questions, 0);
}

void TestVaultKeys::aKeyringThatForgets_data()
{
    QTest::addColumn<bool>("hasOnlyHome");
    QTest::newRow("a place for the trial") << false;
    QTest::newRow("no other place than the home folder") << true;
}

void TestVaultKeys::aKeyringThatForgets()
{
    QFETCH(const bool, hasOnlyHome);
    m_hasOnlyHome = hasOnlyHome;
    // It keeps everything as long as it runs, and gives it back over any connection. Whoever trusts that has lost it all.
    PretendKeyring keyring;
    keyring.forgetsWhenItEnds = true;
    const Started first = start();
    QCOMPARE(first.answer.place, KeyPlace::KeyFileOnTrial);
    m_keys = first.answer.keys;
    encryptSomething();
    keyring.restart();
    QCOMPARE(keyring.items.size(), 0);
    const Started second = start();
    QCOMPARE(second.answer.state, State::Open);
    compareKeys(second.answer.keys);
    QVERIFY(second.hasMoved);
    QCOMPARE(second.after.place, KeyPlace::KeyFile);
    QVERIFY(second.after.file.startsWith(path(u"home/state/"_s))); // Where nobody clears away what is old.
    QCOMPARE(QFileInfo::exists(first.answer.file), hasOnlyHome);

    keyring.calls.clear();
    const Started third = start();
    compareKeys(third.answer.keys);
    QVERIFY(!third.hasMoved);
    QVERIFY(keyring.calls.isEmpty());                       // It gets no second chance.
}

void TestVaultKeys::theKeyringOutlivesTheFile()
{
    PretendKeyring keyring;
    keyring.user = PretendKeyring::User::Opens;
    const Started first = start();
    m_keys = first.answer.keys;
    encryptSomething();
    // Systems clear away the folder where the file lies.
    QVERIFY(QFile::remove(first.answer.file));
    const Started second = start();
    compareKeys(second.answer.keys);
    QVERIFY(QFileInfo::exists(first.answer.file));          // Still on trial, so it is there again.
    QVERIFY(QFile::remove(first.answer.file));
    keyring.restart();
    keyring.collections[u"login"_s] = true;
    const Started third = start();
    compareKeys(third.answer.keys);
    QCOMPARE(keyring.questions, 1);
    QCOMPARE(third.after.place, KeyPlace::GnomeKeyring);
}

void TestVaultKeys::aLockedKeyringAsksOnce_data()
{
    using User = PretendKeyring::User;
    QTest::addColumn<int>("user");
    QTest::addColumn<bool>("hides");
    QTest::addColumn<State>("state");
    QTest::addColumn<KeyAnswer>("why");
    QTest::addRow("the user opens it") << int(User::Opens) << false << State::Open << KeyAnswer::Here;
    QTest::addRow("it does not say what is in it") << int(User::Opens) << true << State::Open << KeyAnswer::Here;
    QTest::addRow("the word that it is open is lost") << int(User::OpensButNoWordComes) << false << State::Open << KeyAnswer::Here;
    QTest::addRow("the user closes the question") << int(User::Refuses) << false << State::NoKey << KeyAnswer::Refused;
    QTest::addRow("the user is not there") << int(User::SaysNothing) << false << State::NoKey << KeyAnswer::NoAnswer;
}

void TestVaultKeys::aLockedKeyringAsksOnce()
{
    QFETCH(int, user);
    QFETCH(bool, hides);
    QFETCH(State, state);
    QFETCH(KeyAnswer, why);
    PretendKeyring keyring;
    m_keys = start().answer.keys;
    encryptSomething();
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    keyring.collections[u"login"_s] = true;
    keyring.user = PretendKeyring::User(user);
    keyring.hidesWhatIsLocked = hides;
    if (keyring.user == PretendKeyring::User::SaysNothing) { m_patience = Short; }
    const Tree before = treeOf(m_folder->path());
    const Started now = start();
    QCOMPARE(now.answer.state, state);
    QCOMPARE(now.answer.why, why);
    QCOMPARE(now.answer.place, KeyPlace::GnomeKeyring);
    QCOMPARE(keyring.questions, 1);
    QCOMPARE(treeOf(m_folder->path()), before);
    if (state == State::Open) { compareKeys(now.answer.keys); }
    keyring.user = PretendKeyring::User::Opens;             // "Try again".
    m_patience = {};
    compareKeys(start().answer.keys);
}

void TestVaultKeys::theKeyringComesLater()
{
    PretendKeyring keyring;
    m_keys = start().answer.keys;
    encryptSomething();
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    keyring.end();
    QTimer::singleShot(700, this, [&] { keyring.start(); });
    const Started now = start();
    QCOMPARE(now.answer.state, State::Open);
    compareKeys(now.answer.keys);

    keyring.end();                                          // Or not at all.
    m_patience = Short;
    QElapsedTimer clock;
    clock.start();
    const Started never = start();
    QCOMPARE(never.answer.state, State::NoKey);
    QCOMPARE(never.answer.why, KeyAnswer::NoAnswer);
    QVERIFY(clock.elapsed() >= 500);
    QVERIFY(clock.elapsed() < 10000);
}

void TestVaultKeys::aCopyOfTheFolder_data()
{
    QTest::addColumn<bool>("hasKeyring");
    QTest::addColumn<int>("startsBefore");
    QTest::addColumn<bool>("hasPassphrase");
    QTest::newRow("key file") << false << 1 << false;
    QTest::newRow("keyring on trial") << true << 1 << false;
    QTest::newRow("keyring") << true << 2 << false;
    QTest::newRow("passphrase") << true << 2 << true;
}

/** Somebody has made himself a second Comms Hub, or a backup that he now looks into. Both hold the same key. Whatever becomes of the key of
 *  one of them, the other one still opens. */
void TestVaultKeys::aCopyOfTheFolder()
{
    QFETCH(const bool, hasKeyring);
    QFETCH(const int, startsBefore);
    QFETCH(const bool, hasPassphrase);
    const std::unique_ptr<PretendKeyring> keyring = hasKeyring ? std::make_unique<PretendKeyring>() : nullptr;
    const auto restart = [&] { if (keyring) { keyring->restart(); } };
    for (int i = 0; i < startsBefore; ++i)
    {
        const Started one = start();
        if (i == 0) { m_keys = one.answer.keys; encryptSomething(); }
        else { QCOMPARE(one.after.place, KeyPlace::GnomeKeyring); }
        restart();
    }
    const QString first = hasPassphrase ? u"one passphrase"_s : QString();
    if (hasPassphrase) { QVERIFY(change(first)); }
    putTree(path(u"copy"_s), treeOf(path(u"vault"_s)));
    const auto use = [&](const QString& vault, const QString& passphrase)
    {
        m_vault = vault;
        const Started now = start(passphrase);
        QCOMPARE(now.answer.state, State::Open);
        compareKeys(now.answer.keys);
    };

    use(u"copy"_s, first);
    use(u"vault"_s, first);
    m_vault = u"copy"_s;
    QVERIFY(change(u"another passphrase"_s, first));
    use(u"copy"_s, u"another passphrase"_s);
    use(u"vault"_s, first);
    restart();
    use(u"vault"_s, first);
    // Back again, and now the other one.
    m_vault = u"copy"_s;
    QVERIFY(change({}, u"another passphrase"_s));
    use(u"vault"_s, first);
    if (hasPassphrase) { QVERIFY(change({}, first)); }
    else { QVERIFY(change(u"one passphrase"_s) && change({}, u"one passphrase"_s)); }
    for (int i = 0; i < 2; ++i)
    {
        restart();
        use(u"copy"_s, {});
        use(u"vault"_s, {});
    }

    // Only moved: it is the same, and there is no need for another key.
    const qsizetype keys = keyring ? keyring->items.size() : 0;
    QVERIFY(QDir(m_folder->path()).rename(u"vault"_s, u"moved"_s));
    use(u"moved"_s, {});
    if (keyring) { QCOMPARE(keyring->items.size(), keys); }
}

void TestVaultKeys::theKeyIsNotThere()
{
    PretendKeyring keyring;
    m_keys = start().answer.keys;
    encryptSomething();
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    const Tree before = treeOf(m_folder->path());
    const auto items = keyring.items;

    keyring.items.clear();                                  // The user has made a new keyring.
    Started now = start();
    QCOMPARE(now.answer.state, State::NoKey);
    QCOMPARE(now.answer.why, KeyAnswer::NotThere);
    QVERIFY(now.answer.keys.empty());

    keyring.items = items;
    keyring.items.first().value = QByteArray(64, '1');
    now = start();
    QCOMPARE(now.answer.state, State::NoKey);
    QCOMPARE(now.answer.why, KeyAnswer::Wrong);
    keyring.items.first().value = "too short";
    QCOMPARE(start().answer.why, KeyAnswer::Wrong);
    QCOMPARE(treeOf(m_folder->path()), before);

    // One that fits is enough, whatever lies beside it.
    keyring.items.insert(u"login/99"_s, items.first());
    compareKeys(start().answer.keys);
}

void TestVaultKeys::goneInTheMiddle_data()
{
    QTest::addColumn<QString>("method");
    QTest::addColumn<bool>("isSilent");
    for (const bool isSilent : { false, true })
    {
        for (const char* method : { "OpenSession", "ReadAlias", "CreateItem", "SearchItems", "GetSecret", "Get", "Unlock", "Prompt", "Delete" })
        {
            QTest::addRow("%s at %s", isSilent ? "silent" : "gone", method) << QString::fromLatin1(method) << isSilent;
        }
    }
}

void TestVaultKeys::goneInTheMiddle()
{
    QFETCH(QString, method);
    QFETCH(bool, isSilent);
    PretendKeyring keyring;
    keyring.user = PretendKeyring::User::Opens;
    const auto falter = [&](bool does)
    {
        (isSilent ? keyring.silentAt : keyring.endsAt) = does ? method : QString();
        m_patience = does ? Short : KeyringPatience();
        if (!isSilent) { m_patience.questionMs = KeyringPatience().questionMs; } // That it has gone is noticed before that.
    };

    // At the first start, on trial, and when everything depends on it.
    falter(true);
    const Started first = start();
    QCOMPARE(first.answer.state, State::Open);
    m_keys = first.answer.keys;
    encryptSomething();
    for (int round = 0; round < 3; ++round)
    {
        keyring.end();
        falter(false);
        keyring.start();
        const Started calm = start();
        QCOMPARE(calm.answer.state, State::Open);
        compareKeys(calm.answer.keys);
        keyring.end();
        falter(true);
        keyring.start();
        keyring.collections[u"login"_s] = round == 2;
        const Tree before = treeOf(m_folder->path());
        const Started now = start();
        if (now.answer.state == State::Open) { compareKeys(now.answer.keys); }
        else
        {
            QCOMPARE(now.answer.state, State::NoKey);
            QCOMPARE(now.answer.place, KeyPlace::GnomeKeyring);
            QCOMPARE(treeOf(m_folder->path()), before);
        }
        keyring.collections[u"login"_s] = false;
    }
    keyring.end();
    falter(false);
    keyring.start();
    compareKeys(start().answer.keys);
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
}

/** The program ends between two steps, in the order in which they are done: the new key is put somewhere, vault.good.json,
 *  vault.json, the old key is deleted. */
void TestVaultKeys::endedAnywhere()
{
    struct Step
    {
        const char* what;
        QString before;                                     ///< The passphrase that opens it. Mostly none.
        QString after;
        bool forgets = false;
    };
    const QString none;
    const QString some = u"passphrase"_s;
    const QString other = u"another one"_s;
    for (const Step& step : { Step { "file to trial", none, none }, Step { "trial to keyring", none, none }, Step { "trial to file", none, none, true },
                              Step { "file to passphrase", none, some }, Step { "trial to passphrase", none, some }, Step { "keyring to passphrase", none, some },
                              Step { "passphrase to another", some, other }, Step { "passphrase to this computer", some, none } })
    {
        const QByteArray what = step.what;
        PretendKeyring keyring;
        m_folder = std::make_unique<QTemporaryDir>();
        keyring.collections[u"login"_s] = what.startsWith("file");
        m_keys = start().answer.keys;
        encryptSomething();
        keyring.collections[u"login"_s] = false;
        if (what.startsWith("trial to keyring") || step.forgets) { keyring.restart(); }
        if (what.startsWith("keyring")) { keyring.restart(); start(); }
        if (what.startsWith("passphrase")) { QVERIFY(change(some)); }
        if (step.forgets) { keyring.items.clear(); }

        const Tree before = treeOf(m_folder->path());
        const auto itemsBefore = keyring.items;
        if (step.before.isEmpty() && step.after.isEmpty()) { QVERIFY(start().hasMoved); }
        else { QVERIFY(change(step.after, step.before)); }
        const Tree after = treeOf(m_folder->path());
        const auto itemsAfter = keyring.items;
        QVERIFY(before != after);

        QList<Tree> trees { before };
        Tree tree = before;
        tree.insert(after);                                 // Also what a crash leaves beside a file that is to be replaced.
        for (const char* name : { "vault/vault.json", "vault/vault.good.json" }) { tree.insert(name, before.value(name)); }
        tree.insert(u"vault/vault.good.json.new"_s, "{ \"ver");
        trees.append(tree);
        tree.remove(u"vault/vault.good.json.new"_s);
        // While the passphrase is being set, the note about the old place is still in both.
        Tree noted = after;
        if (!step.after.isEmpty() && step.before.isEmpty())
        {
            for (const char* name : { "vault/vault.json", "vault/vault.good.json" })
            {
                QJsonObject json = QJsonDocument::fromJson(after.value(name)).object();
                QJsonObject how = json.value(u"unlock"_s).toObject();
                const QJsonObject vaultBefore = QJsonDocument::fromJson(before.value(name)).object();
                QJsonObject old = vaultBefore.value(u"unlock"_s).toObject();
                old.insert(u"id"_s, vaultBefore.value(u"id"_s));
                how.insert(u"old"_s, QJsonArray { old });
                json.insert(u"unlock"_s, how);
                noted.insert(name, QJsonDocument(json).toJson());
            }
        }
        for (const char* name : { "vault/vault.good.json", "vault/vault.json" })
        {
            tree.insert(name, noted.value(name));
            trees.append(tree);
        }
        trees.append(after);

        for (qsizetype at = 0; at < trees.size(); ++at)
        {
            const QByteArray where = what + ", ended after step " + QByteArray::number(at);
            putTree(m_folder->path(), trees.at(at));
            // A key comes to the keyring before the files are written, and goes after that.
            keyring.items = at == trees.size() - 1 ? itemsAfter : itemsBefore;
            if (at > 0 && at < trees.size() - 1) { keyring.items.insert(itemsAfter); }
            const QString& passphrase = at <= 2 ? step.before : step.after; // What vault.json says counts.
            for (int again = 0; again < (passphrase.isEmpty() ? 3 : 1); ++again)
            {
                const Started now = start(passphrase);
                QVERIFY2(now.answer.state == State::Open, where.constData());
                QVERIFY2(same(now.answer.keys, m_keys), where.constData());
                keyring.restart();
            }
            const Tree settled = treeOf(m_folder->path());
            QCOMPARE(settled.value(u"vault/vault.json"_s), settled.value(u"vault/vault.good.json"_s));
            if (!passphrase.isEmpty())
            {
                for (const QString& file : settled.keys()) { QVERIFY2(!file.endsWith(".key"_L1), where.constData()); }
                if (at > 2) { QVERIFY2(keyring.items.isEmpty(), where.constData()); }
            }
        }
    }
}

void TestVaultKeys::killedAnywhere_data()
{
    QTest::addColumn<QString>("passphrase");
    QTest::addRow("a start") << QString();
    QTest::addRow("setting a passphrase") << u"passphrase"_s;
}

/** For real, at every question to the keyring. */
void TestVaultKeys::killedAnywhere()
{
    QFETCH(QString, passphrase);
    for (const bool hasStartedBefore : { false, true })
    {
        for (int at = 1; at < 200; ++at)
        {
            m_folder = std::make_unique<QTemporaryDir>();
            PretendKeyring keyring;
            if (hasStartedBefore)
            {
                m_keys = start().answer.keys;
                encryptSomething();
                keyring.restart();
            }
            QProcess program;
            int calls = 0;
            keyring.onCall = [&](const QString&) { if (++calls == at) { program.kill(); } };
            startSelf(program, { u"--start"_s, m_folder->path(), passphrase });
            QEventLoop loop;
            connect(&program, &QProcess::finished, &loop, &QEventLoop::quit);
            QTimer::singleShot(60000, &loop, &QEventLoop::quit);
            loop.exec();
            QCOMPARE(program.state(), QProcess::NotRunning);
            keyring.onCall = {};
            const bool wasKilled = program.exitStatus() == QProcess::CrashExit;
            keyring.restart();
            Started now = start();
            if (now.answer.state == State::NeedsPassphrase && !passphrase.isEmpty()) { now = start(passphrase); }
            QVERIFY2(now.answer.state == State::Open, qPrintable(QString::number(at)));
            if (hasStartedBefore) { compareKeys(now.answer.keys); }
            if (!wasKilled)
            {
                QCOMPARE(program.exitCode(), 0);
                QVERIFY(at > 3);
                break;
            }
        }
    }
}

void TestVaultKeys::aPassphraseTakesTheOldKeyAway()
{
    PretendKeyring keyring;
    m_keys = start().answer.keys;
    encryptSomething();
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    QVERIFY(change(u"passphrase"_s));
    QCOMPARE(keyring.items.size(), 0);
    QVERIFY(!unlock().contains(u"old"_s));

    QVERIFY(change({}, u"passphrase"_s));
    QCOMPARE(keyring.items.size(), 1);
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    // Closed at the wrong moment. The passphrase holds from now on, and the old key goes when that is possible.
    keyring.onCall = [&](const QString& method) { if (method == "GetSecret"_L1) { keyring.collections[u"login"_s] = true; } };
    QVERIFY(change(u"passphrase"_s));
    keyring.onCall = {};
    QCOMPARE(keyring.items.size(), 1);
    QVERIFY(unlock().contains(u"old"_s));
    QCOMPARE(start().answer.state, State::NeedsPassphrase);
    compareKeys(start(u"passphrase"_s).answer.keys);
    QCOMPARE(keyring.items.size(), 1);
    keyring.collections[u"login"_s] = false;
    compareKeys(start(u"passphrase"_s).answer.keys);
    QCOMPARE(keyring.items.size(), 0);
    QVERIFY(!unlock().contains(u"old"_s));

    // The same, and the passphrase is given up again before the old key was deleted. The new one has its name, and has to stay.
    QVERIFY(change({}, u"passphrase"_s));
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    keyring.onCall = [&](const QString& method) { if (method == "GetSecret"_L1) { keyring.collections[u"login"_s] = true; } };
    QVERIFY(change(u"passphrase"_s));
    keyring.onCall = {};
    keyring.collections[u"login"_s] = false;
    QVERIFY(unlock().contains(u"old"_s));
    QVERIFY(change({}, u"passphrase"_s));
    for (int i = 0; i < 3; ++i)
    {
        compareKeys(start().answer.keys);
        keyring.restart();
    }
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    QCOMPARE(keyring.items.size(), 1);
    QVERIFY(!unlock().contains(u"old"_s));
    QCOMPARE(keyring.questions, 0);
}

/** The encryption was turned off, and nothing is encrypted any more. */
void TestVaultKeys::whatIsTurnedOffTakesItsKeyAlong()
{
    PretendKeyring keyring;
    m_keys = start().answer.keys;
    encryptSomething();
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    const VaultFiles files(path(u"vault"_s));
    QVERIFY(!dissolve());                                   // Nobody has decided anything.
    QVERIFY(files.hasData());
    QCOMPARE(keyring.items.size(), 1);

    // The keyring is locked, or not there at all: nobody is asked, and it is tried again. What was encrypted is gone at once.
    QVERIFY(files.setLeaving(VaultFiles::Leaving::Decided));
    keyring.collections[u"login"_s] = true;
    QVERIFY(!dissolve());
    QVERIFY(files.isThere() && !files.hasData());
    QCOMPARE(files.leaving(), VaultFiles::Leaving::Decided);
    keyring.end();
    QVERIFY(!dissolve());
    QVERIFY(files.isThere());
    QCOMPARE(keyring.questions, 0);
    const Tree before = treeOf(m_folder->path());

    keyring.collections[u"login"_s] = false;
    keyring.start();
    QVERIFY(dissolve());
    QCOMPARE(keyring.items.size(), 0);
    QCOMPARE(treeOf(m_folder->path()), Tree());
    QVERIFY(!QFileInfo::exists(path(u"vault"_s)));

    // Not for ever.
    putTree(m_folder->path(), before);
    keyring.end();
    QFile note(path(u"vault/turned-off"_s));
    const auto decidedBefore = [&](int days) { return note.open(QIODevice::ReadWrite) && note.setFileTime(QDateTime::currentDateTime().addDays(-days), QFile::FileModificationTime); };
    QVERIFY(decidedBefore(30));
    note.close();
    QVERIFY(!dissolve());
    QVERIFY(decidedBefore(31));
    note.close();
    QVERIFY(dissolve());
    QCOMPARE(treeOf(m_folder->path()), Tree());
}

/** A copy of the folder, and the encryption is turned off there. The first one still has to find its key. */
void TestVaultKeys::whatIsTurnedOffLeavesTheKeyOfAnother()
{
    PretendKeyring keyring;
    m_keys = start().answer.keys;
    encryptSomething();
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    putTree(path(u"copy"_s), treeOf(path(u"vault"_s)));
    m_vault = u"copy"_s;
    const VaultFiles copy(path(u"copy"_s));
    QVERIFY(copy.setLeaving(VaultFiles::Leaving::Decided));
    QVERIFY(dissolve());
    QVERIFY(!QFileInfo::exists(path(u"copy"_s)));
    QCOMPARE(keyring.items.size(), 1);

    m_vault = u"vault"_s;
    const Started now = start();
    QCOMPARE(now.answer.state, State::Open);
    compareKeys(now.answer.keys);
}

/** Off and on again while the keyring is away. Nobody else knows of the keys of before, so the new vault sees to them. */
void TestVaultKeys::aNewVaultTakesTheOldKeysAlong()
{
    PretendKeyring keyring;
    start();
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    const auto again = [&]
    {
        QVERIFY(VaultFiles(path(u"vault"_s)).setLeaving(VaultFiles::Leaving::Decided));
        QVERIFY(!dissolve());
        const VaultAnswer made = aside([&] { return VaultKeeper(places(), m_never).makeNew(); });
        QCOMPARE(made.state, State::Open);
        m_keys = made.keys;
    };
    keyring.end();
    again();
    again();                                                // Its own key is in a file, and goes. That from before is still noted.
    QCOMPARE(unlock().value(u"old"_s).toArray().size(), 1);
    encryptSomething();
    QCOMPARE(keyring.items.size(), 1);
    QCOMPARE(treeOf(m_folder->path()).keys().filter(u".key"_s).size(), 1);

    keyring.start();
    compareKeys(start().answer.keys);
    QVERIFY(!unlock().contains(u"old"_s));
    QCOMPARE(keyring.items.size(), 1);                      // The new one, on trial.
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    QCOMPARE(keyring.items.size(), 1);
    keyring.restart();
    compareKeys(start().answer.keys);

    // The same, and a passphrase before the keyring is back. That one can have been what the new vault was given, too.
    keyring.end();
    again();
    encryptSomething();
    QVERIFY(change(u"passphrase"_s));
    QVERIFY(unlock().contains(u"old"_s));
    keyring.start();
    compareKeys(start(u"passphrase"_s).answer.keys);
    QVERIFY(!unlock().contains(u"old"_s));
    QCOMPARE(keyring.items.size(), 0);
}

void TestVaultKeys::aFileForTheNextStart_data()
{
    QTest::addColumn<QString>("meanwhile");
    QTest::newRow("nothing") << QString();
    QTest::newRow("the keyring is reset") << u"reset"_s;
    QTest::newRow("it is locked") << u"locked"_s;
    QTest::newRow("it has gone") << u"gone"_s;
}

/** What turning it off does first. From then on the keyring has no say, and asks nobody, but gets rid of its key in the end. */
void TestVaultKeys::aFileForTheNextStart()
{
    QFETCH(QString, meanwhile);
    for (const bool isProved : { false, true })
    {
        init();
        PretendKeyring keyring;
        m_keys = start().answer.keys;
        encryptSomething();
        if (isProved)
        {
            keyring.restart();
            QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
        }
        if (meanwhile == "reset"_L1) { keyring.items.clear(); }
        const auto keep = [&](const MasterKeys& keys) { return aside([&] { return VaultKeeper(places(), m_never).keepInFile(keys); }); };
        const Tree before = treeOf(m_folder->path());
        QVERIFY(!keep({}));                                 // Whoever had them does not answer.
        QCOMPARE(treeOf(m_folder->path()), before);
        QVERIFY(keep(m_keys));
        if (meanwhile == "locked"_L1) { keyring.collections[u"login"_s] = true; }
        if (meanwhile == "gone"_L1) { keyring.end(); }
        QVERIFY(VaultFiles(path(u"vault"_s)).setLeaving(VaultFiles::Leaving::Wanted));
        const Started now = start();
        QCOMPARE(now.answer.state, State::Open);
        compareKeys(now.answer.keys);
        QCOMPARE(keyring.questions, 0);
        QCOMPARE(QFileInfo(now.answer.file).permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());

        // It did not work. All goes on, and the key gets back to where it was.
        const Tree noted = treeOf(m_folder->path());
        const auto items = keyring.items;
        QVERIFY(VaultFiles(path(u"vault"_s)).setLeaving(VaultFiles::Leaving::No));
        keyring.collections[u"login"_s] = false;
        if (meanwhile == "gone"_L1) { keyring.start(); }
        compareKeys(start().answer.keys);
        keyring.restart();
        QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
        QCOMPARE(keyring.items.size(), 1);
        QVERIFY(!unlock().contains(u"old"_s));
        compareKeys(start().answer.keys);

        // It did, and nothing is left of any of them.
        putTree(m_folder->path(), noted);
        keyring.items = items;
        QVERIFY(VaultFiles(path(u"vault"_s)).setLeaving(VaultFiles::Leaving::Decided));
        QVERIFY(dissolve());
        QCOMPARE(keyring.items.size(), 0);
        QCOMPARE(treeOf(m_folder->path()), Tree());
    }
}

void TestVaultKeys::aWalletThatSaysItIsLocked()
{
    PretendKeyring keyring(false);
    keyring.isWallet = true;
    keyring.isWalletOpen = false;
    keyring.start();
    const Started closed = start();                         // Really closed: a file, and nobody is asked.
    QCOMPARE(closed.after.place, KeyPlace::KeyFile);
    m_keys = closed.answer.keys;
    encryptSomething();

    keyring.isWalletOpen = true;
    const QString folder = path(u"config"_s);
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(folder));
    putTree(folder, { { u"kwalletrc"_s, "[Wallet]\nPrompt on Open=true\n" } });
    QCOMPARE(start().after.place, KeyPlace::KeyFile);       // Here somebody would be asked.
    qunsetenv("XDG_CONFIG_HOME");
    QVERIFY(!keyring.calls.contains(u"Prompt"_s));

    QCOMPARE(start().after.place, KeyPlace::KeyFileOnTrial);
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::KWallet);
    keyring.restart();
    compareKeys(start().answer.keys);
    keyring.restart();
    QVERIFY(change(u"passphrase"_s));
    QCOMPARE(keyring.items.size(), 0);
    QCOMPARE(keyring.questions, 0);
}

void TestVaultKeys::aKeyringWithoutPassword()
{
    PretendKeyring keyring;
    keyring.collections = { { u"my_20keys"_s, false } };    // As the path of a collection called "my keys" is written.
    keyring.standard = u"my_20keys"_s;
    m_keys = start().answer.keys;
    encryptSomething();
    keyring.restart();
    const QString folder = path(u"share"_s);
    qputenv("XDG_DATA_HOME", QFile::encodeName(folder));
    const auto put = [&](const QByteArray& bytes) { putTree(folder, { { u"keyrings/my keys.keyring"_s, bytes } }); };
    put("GnomeKeyring\n\r\0\n");
    QVERIFY(!start().after.hasNoPassword);
    QVERIFY(!start().answer.hasNoPassword);
    put("[keyring]\ndisplay-name=my keys\n");
    QVERIFY(start().answer.hasNoPassword);
    qunsetenv("XDG_DATA_HOME");
}

void TestVaultKeys::leavingInTheMiddle()
{
    PretendKeyring keyring;
    m_keys = start().answer.keys;
    encryptSomething();
    keyring.restart();
    QCOMPARE(start().after.place, KeyPlace::GnomeKeyring);
    keyring.collections[u"login"_s] = true;
    const Tree before = treeOf(m_folder->path());
    for (const bool isAsked : { true, false })              // The user sees the question, or the keyring says nothing.
    {
        keyring.calls.clear();
        keyring.silentAt = isAsked ? QString() : u"*"_s;
        auto vault = std::make_unique<Vault>(places());     // As in the program, which waits for twenty seconds, or for ten minutes.
        QSignalSpy opened(vault.get(), &Vault::opened);
        vault->open();
        // Meanwhile the windows go on.
        QElapsedTimer clock;
        qint64 longest = 0;
        for (clock.start(); !keyring.calls.contains(isAsked ? u"Prompt"_s : u"OpenSession"_s) || clock.elapsed() < 300;)
        {
            const qint64 from = clock.elapsed();
            QCoreApplication::processEvents();
            longest = std::max(longest, clock.elapsed() - from);
            QVERIFY(clock.elapsed() < 20000);
        }
        QVERIFY2(longest < 100, qPrintable(QString::number(longest)));
        clock.start();
        vault.reset();
        QVERIFY2(clock.elapsed() < 1000, qPrintable(QString::number(clock.elapsed())));
        QCOMPARE(opened.count(), 0);
        QCOMPARE(treeOf(m_folder->path()), before);
    }
}

/** One start of the program, for killedAnywhere(). */
int runStart(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    const std::atomic<bool> never = false;
    VaultKeeper keeper(placesIn(arguments.value(2)), never);
    const QString passphrase = arguments.value(3);
    if (!passphrase.isEmpty())
    {
        keeper.open();
        return keeper.usePassphrase(secretFrom(passphrase)) == VaultChange::Done ? 0 : 1;
    }
    if (keeper.open().state != State::Open) { return 1; }
    keeper.settle();
    return 0;
}
#endif

int main(int argc, char** argv)
{
#ifdef Q_OS_LINUX
    if (argc >= 6 && qstrcmp(argv[1], "--change") == 0) { return runChange(argc, argv); }
#endif
#ifdef COMMSHUB_DBUS
    if (argc >= 3 && qstrcmp(argv[1], "--start") == 0) { return runStart(argc, argv); }
    // Nobody's real keyring: a bus of our own, or none.
    QProcess bus;
    startHelper(bus, u"dbus-daemon"_s, { u"--session"_s, u"--nofork"_s, u"--print-address"_s });
    const QByteArray address = bus.waitForReadyRead(5000) ? bus.readLine().trimmed() : "unix:path=/nonexistent"_ba;
    qputenv("DBUS_SESSION_BUS_ADDRESS", address);
#endif
    int result = 0;
    {
        QCoreApplication app(argc, argv);
        TestVaultKeys test;
        result = QTest::qExec(&test, argc, argv);
    }
#ifdef COMMSHUB_DBUS
    bus.kill();
    bus.waitForFinished(5000);
#endif
    return result;
}

#include "tst_vault_keys.moc"
