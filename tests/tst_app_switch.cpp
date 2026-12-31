/**
 * @file tst_app_switch.cpp
 * @brief "Encrypt sign-ins" is turned on and off again, by the user and by what may happen to a PC meanwhile. No sign-in is ever lost, and
 *        nothing stays behind.
 *
 * On both systems, and with real processes: `--life` makes this program live through what the test wants, until it is killed. On Linux it
 * needs fuse3. How a single profile gets out of the vault is in tst_vault_giveback and tst_vault_sealed.
 */
#include "FakeWebView.h"
#include "Helper.h"
#include "app/HubApp.h"
#include "app/ProfileVault.h"
#include "app/VaultQuestion.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "engine/Engine.h"
#include "ui/ThemeHost.h"
#include "ui/Windows.h"
#include "ui/Words.h"
#include "ui/window/Messages.h"
#include "vault/Passphrase.h"
#include "vault/ProfileStore.h"
#include "vault/VaultKeeper.h"
#include "vault/VaultMount.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <csignal>

#include <unistd.h>
#endif

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

using Stage = VaultState::Stage;
using InClear = VaultState::InClear;
using Leaving = VaultFiles::Leaving;
using Tree = QMap<QString, QByteArray>;

constexpr auto LifeSwitch = "--life"_L1;
constexpr int Unexpected = 3;                               ///< It has ended by itself, and something was wrong.
constexpr int LongMs = 20000;

const QString Mail = u"mail"_s;
const QString Chat = u"chat"_s;

// ------------------------------------------------------------------------------------------------------------------ a disk

QByteArray contentOf(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("cannot be opened");
}

void put(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) { qFatal("Cannot write %s", qPrintable(path)); }
}

Tree filesIn(const QString& folder)
{
    Tree all;
    QDirIterator it(folder, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString path = it.next();
        all.insert(QDir(folder).relativeFilePath(path), contentOf(path));
    }
    return all;
}

QStringList namesIn(const QString& folder)
{
    return QDir(folder).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
}

void copyAll(const QString& from, const QString& to)
{
    QDir().mkpath(to);
    for (const auto& [path, bytes] : filesIn(from).asKeyValueRange()) { put(to + u'/' + path, bytes); }
}

// Where the browser of this system has a profile, and its cookies in it.
#ifdef Q_OS_WIN
const QString Cookies = u"Network/Cookies"_s;
QString folderOf(const QString& app) { return u"profiles/EBWebView/WV2Profile_"_s + ProfileVault::folderOf(app); }
QString encryptedOf(const QString& app) { return u"vault/%1.sealed"_s.arg(ProfileVault::folderOf(app)); }
#else
const QString Cookies = u"data/Cookies"_s;
QString folderOf(const QString& app) { return u"profiles/"_s + ProfileVault::folderOf(app); }
QString encryptedOf(const QString& app) { return u"vault/profiles/%1/data/Cookies"_s.arg(ProfileVault::folderOf(app)); }
#endif

Tree someProfile(const QByteArray& account)
{
    const QString data = Cookies.section(u'/', 0, 0) + u'/';
    // On Windows the folder of a profile is ours only with our own cookie in it, see SealedProfile.h.
    const QByteArray cookies = "cookies of " + account + ' ' + QByteArray(MarkHost.data(), qsizetype(MarkHost.size()));
    return { { Cookies, cookies }, { data + u"Preferences"_s, "{}" }, { data + u"Local Storage/leveldb/CURRENT"_s, "MANIFEST-000001\n" },
             { data + u"Local Storage/leveldb/000003.log"_s, account + QByteArray(90000, 'l') } };
}

VaultPlaces placesIn(const QString& data)
{
    VaultPlaces places = VaultPlaces::standard(data);
    places.patience = { 200, 200, 200 };
#ifdef Q_OS_LINUX
    places.keyFile = data + u"/../state/"_s;
    places.trialKeyFile = data + u"/../trial-"_s;
#endif
    return places;
}

// -------------------------------------------------------------------------------------------------------------- a program

std::atomic<int> stepsLeft = 0;                             ///< 0: it is not to be killed.
std::function<void()> atStep;                               ///< Something else happens there.
std::atomic<int> pauseMs = 0;                               ///< For whoever wants to see it at work.
double textScale = 1.0;

void step()
{
    if (pauseMs > 0) { QThread::msleep(static_cast<unsigned long>(pauseMs)); }
    if (atStep) { atStep(); }
    if (stepsLeft == 0 || --stepsLeft != 0) { return; }
#ifdef Q_OS_WIN
    TerminateProcess(GetCurrentProcess(), 77);
#else
    ::kill(::getpid(), SIGKILL);
    for (;;) { ::pause(); }
#endif
}

/** One start of Comms Hub, as far as the encryption goes, on this data folder. */
class Program
{
public:
    explicit Program(QString data, [[maybe_unused]] SealedProfiles::Times times = {}) : m_data(std::move(data))
    {
        VaultPlaces places = placesIn(m_data);
        places.reached = step;
#ifdef Q_OS_LINUX
        vault = std::make_unique<ProfileVault>(m_data + u"/profiles"_s, std::move(places), &m_mount);
#else
        vault = std::make_unique<ProfileVault>(m_data + u"/profiles"_s, std::move(places), nullptr);
        vault->tryWith(times, [](SealedProfile::Step) { step(); });
#endif
    }
    ~Program()
    {
        vault.reset();
#ifdef Q_OS_LINUX
        m_mount.end();
        if (!m_mount.waitForEnd(LongMs)) { qFatal("The helper stays."); }
#endif
    }

    ProfileVault* operator->() const { return vault.get(); }
    const VaultState& now() const { return vault->state(); }

    /** As main() does it. */
    bool open(const QString& passphrase = {})
    {
        if (vault->isThere() || !passphrase.isEmpty())
        {
            QEventLoop loop;
            QObject::connect(vault.get(), &ProfileVault::opened, &loop, &QEventLoop::quit);
            vault->open(secretFrom(passphrase));
            loop.exec();
        }
        return now().stage == Stage::Ready;
    }
    /** On Linux the next start goes on from there. */
    bool turnOn()
    {
        QEventLoop loop;
        bool isDone = false;
        QObject::connect(vault.get(), &ProfileVault::turnedOn, &loop, [&](bool done) { isDone = done; loop.quit(); });
        vault->turnOn();
        loop.exec();
        return isDone;
    }
    /** False: there is nothing for the next start to do. */
    bool turnOff()
    {
        QEventLoop loop;
        bool needsStart = false;
        QObject::connect(vault.get(), &ProfileVault::turnedOff, &loop, [&](bool needs) { needsStart = needs; loop.quit(); });
        vault->turnOff();
        loop.exec();
        return needsStart;
    }
    /** Every app has been opened and sleeps again. False: something still lies in the clear. */
    bool encryptAll()
    {
#ifdef Q_OS_LINUX
        QElapsedTimer clock;
        clock.start();
        vault->takeOver({});
        while (!now().waiting.isEmpty() && !clock.hasExpired(LongMs)) { QCoreApplication::processEvents(QEventLoop::AllEvents, 10); }
        return now().waiting.isEmpty() && now().leftInClear.isEmpty();
#else
        vault->end(std::chrono::milliseconds(LongMs));
        const QStringList left = namesIn(m_data + u"/profiles/EBWebView"_s);
        if (!left.isEmpty()) { qWarning() << "Still in the clear:" << left << "beside" << namesIn(m_data + u"/vault"_s) << now().leftInClear << int(now().inClear) << int(now().key.state) << now().isLeaving << filesIn(m_data + u"/profiles/EBWebView"_s).keys(); }
        return left.isEmpty();
#endif
    }
    /** What the pages of this app find, wherever it lies. */
    Tree filesOf(const QString& app)
    {
        return needs(app) ? filesIn(place(app)) : Tree { { u"it did not come back"_s, {} } };
    }
    void change(const QString& app, const QByteArray& account)
    {
        if (!needs(app)) { qFatal("It did not come back."); }
        for (const auto& [path, bytes] : someProfile(account).asKeyValueRange()) { put(place(app) + u'/' + path, bytes); }
    }
    /** What is left of a vault that nobody wants any more goes in the background. */
    bool waitUntilGone() const { return QTest::qWaitFor([this] { return !QFileInfo::exists(m_data + u"/vault"_s); }, LongMs); }

    std::unique_ptr<ProfileVault> vault;

private:
    QString place(const QString& app) const
    {
#ifdef Q_OS_LINUX
        const QString folder = ProfileVault::folderOf(app);
        return vault->rootOf(folder) + u'/' + folder;
#else
        return m_data + u'/' + folderOf(app);
#endif
    }
    /** As the engine does before a page opens. */
    bool needs([[maybe_unused]] const QString& app)
    {
        ProfileStore* const store = vault->store();
        if (!store) { return true; }
        QEventLoop loop;
        auto outcome = StoreResult::Outcome::Failed;
        store->run(ProfileStore::Task::GetBack, ProfileVault::folderOf(app), [&](const StoreResult& result) { outcome = result.outcome; loop.quit(); });
        loop.exec();
        return outcome == StoreResult::Outcome::Done;
    }

    QString m_data;
#ifdef Q_OS_LINUX
    VaultMount m_mount;
#endif
};

/** `--life <data> <step> <wish>`: killed after so many steps from there on, or 0 for never. */
int live(const QStringList& arguments)
{
    const QString data = arguments.value(0);
    const int last = arguments.value(1).toInt();
    const QString wish = arguments.value(2);
    if (wish == "start"_L1) { stepsLeft = last; }
    std::optional<Program> program(std::in_place, data);
    if (!program->open()) { return Unexpected; }
    const bool isOn = program->now().inClear != InClear::Off;
    if (wish != "start"_L1) { stepsLeft = last; }
    if ((wish == "on"_L1 || wish == "turn"_L1) && !isOn)
    {
        if (!program->turnOn()) { return Unexpected; }
#ifdef Q_OS_LINUX
        program.reset();
        program.emplace(data);
        if (!program->open()) { return Unexpected; }
#endif
        if (!program->encryptAll()) { return Unexpected; }
    }
    if ((wish == "off"_L1 || wish == "turn"_L1) && isOn)
    {
        if (!program->turnOff()) { return Unexpected; }
        program.reset();
        program.emplace(data);
        if (!program->open() || program->now().inClear != InClear::Off) { return Unexpected; }
    }
    return program->now().inClear != InClear::Off || program->waitUntilGone() ? 0 : Unexpected;
}

/** What it has ended with, or 77 when it was killed. `killAfterMs`: by us. */
int lifeOf(const QString& data, int last, const QString& wish, int killAfterMs = LongMs * 3)
{
    QProcess program;
    startSelf(program, { LifeSwitch, data, QString::number(last), wish });
    QEventLoop loop;
    QObject::connect(&program, &QProcess::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(killAfterMs, &loop, [&program] { program.kill(); });
    if (program.state() != QProcess::NotRunning) { loop.exec(); }
    if (program.exitStatus() == QProcess::CrashExit) { return 77; }
    if (program.exitCode() == Unexpected) { qWarning().noquote() << QString::fromLocal8Bit(program.readAllStandardError()); }
    return program.exitCode() == 0 || program.exitCode() == Unexpected ? program.exitCode() : 77;
}

// ----------------------------------------------------------------------------------------------------------- its window

class PageEngine final : public Engine
{
public:
    explicit PageEngine(QList<ProfileStore*>& stores, bool hasDraft) : m_stores(stores), m_hasDraft(hasDraft) {}
    QString description() const override { return u"Test engine"_s; }
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate&) override
    {
        auto page = std::make_unique<Page>(m_views, service);
        page->guest = { true, m_hasDraft, 0, false };
        return page;
    }
    void releaseProfile(const QString&) override {}
    void deleteProfileData(const QString&, std::function<void(bool)> done) override { done(true); }
    void keepWith(ProfileStore& store) override { m_stores.append(&store); }
    QList<qint64> sharedProcessIds() const override { return {}; }

private:
    class Page final : public test::FakeWebView
    {
    public:
        using FakeWebView::FakeWebView;
        ~Page() override { delete m_widget; }
        QWidget* widget() override
        {
            if (!m_widget) { m_widget = new QWidget; }
            return m_widget;
        }

    private:
        QPointer<QWidget> m_widget;
    };

    test::FakeWebViews m_views;
    QList<ProfileStore*>& m_stores;
    const bool m_hasDraft;
};

Box* boxInFront()
{
    if (auto* box = qobject_cast<Box*>(QApplication::activeModalWidget())) { return box; }
    for (QWidget* window : QApplication::topLevelWidgets())
    {
        for (Box* box : window->findChildren<Box*>()) { if (box->isVisible()) { return box; } }
        if (auto* box = qobject_cast<Box*>(window); box && box->isVisible()) { return box; }
    }
    return nullptr;
}

/** The whole text of the next box, whose button is then pressed. Empty: none has come, or it has no such button. */
QString press(const QString& name)
{
    if (!QTest::qWaitFor([] { return boxInFront() != nullptr; }, 5000)) { return {}; }
    Box* const box = boxInFront();
    const QString said = box->text() + u'\n' + box->detail();
    for (QPushButton* button : box->buttons()) { if (button->text() == name) { button->click(); return said; } }
    qWarning().noquote() << "No button" << name << "in:" << said;
    return {};
}

/** The program with its window. */
class Hub
{
public:
    Hub(Program& program, const QString& data, bool hasDraft = false)
    {
        HubOptions options;
        options.dataFolder = data;
        options.downloadFolder = data;
        options.desktopIntegration = false;
        options.vault = program.vault.get();
        app = std::make_unique<HubApp>(std::move(options), std::make_unique<PageEngine>(stores, hasDraft));
        QObject::connect(app.get(), &HubApp::restartRequested, app.get(), [this](bool hidden) { ++restarts; wasHidden = hidden; });
        app->start();
    }
    DiskProtection now() const { return app->snapshot().protection; }
    QString message() const { return app->mainWindow()->findChild<Messages*>()->text(); }

    QList<ProfileStore*> stores;                            ///< That the engine was given while it ran.
    int restarts = 0;
    bool wasHidden = false;
    std::unique_ptr<HubApp> app;
};

} // namespace

class TestAppSwitch : public QObject
{
    Q_OBJECT

private:
    QString data(const QString& path = {}) const { return m_folder->path() + u"/data"_s + (path.isEmpty() ? path : u'/' + path); }
    void signIn(const QString& app, const QByteArray& account) const
    {
        for (const auto& [path, bytes] : someProfile(account).asKeyValueRange()) { put(data(folderOf(app) + u'/' + path), bytes); }
    }
    Leaving leaving() const { return VaultFiles(data(u"vault"_s)).leaving(); }
    /** Turned on, and everything is encrypted. */
    void encrypt() const
    {
        std::optional<Program> program(std::in_place, data());
        QVERIFY(program->open() && program->turnOn());
#ifdef Q_OS_LINUX
        program.reset();
        program.emplace(data());
        QVERIFY(program->open());
#endif
        QVERIFY(program->encryptAll());
        QVERIFY(QFile::exists(data(encryptedOf(Mail))));
        QVERIFY(!QFile::exists(data(folderOf(Mail) + u'/' + Cookies)));
    }
    /** As if there had never been a vault. */
    void verifyInTheClear(const QByteArray& mail, const QByteArray& chat) const
    {
        QCOMPARE(filesIn(data(folderOf(Mail))), someProfile(mail));
        QCOMPARE(filesIn(data(folderOf(Chat))), someProfile(chat));
        QStringList names = namesIn(data());
        names.removeIf([](const QString& name) { return name.startsWith("hub-config"_L1) || name == "icons"_L1; }); // Of the tests with a window.
        QCOMPARE(names.join(u' '), u"profiles"_s);
        QStringList profiles { folderOf(Chat).section(u'/', -1), folderOf(Mail).section(u'/', -1) };
        QCOMPARE(namesIn(data(folderOf(Mail).section(u'/', 0, -2))), profiles);
        QCOMPARE(namesIn(m_folder->path()), QStringList({ u"data"_s, u"runtime"_s })); // Neither a key nor its folder,
        QCOMPARE(namesIn(m_folder->path() + u"/runtime"_s), QStringList());     // and no place where it was shown.
    }
    /** A start at which it is on, and everything is there. */
    void verifyEncrypted(const QByteArray& mail, const QByteArray& chat) const
    {
        Program program(data());
        QVERIFY(program.open());
        QVERIFY(program.now().inClear == InClear::No || program.now().inClear == InClear::WhileAwake);
        QVERIFY(program.encryptAll());
        QCOMPARE(program.filesOf(Mail), someProfile(mail));
        QCOMPARE(program.filesOf(Chat), someProfile(chat));
        QVERIFY(program.encryptAll());
    }

    std::unique_ptr<QTemporaryDir> m_folder;

private slots:
    void initTestCase()
    {
#ifdef Q_OS_LINUX
        if (VaultMount::foreseen().problem != VaultMount::Problem::None) { QSKIP("This system has no fuse3."); }
#endif
    }
    void init()
    {
        m_folder = std::make_unique<QTemporaryDir>();
        QVERIFY(QDir().mkpath(m_folder->path() + u"/runtime"_s));
#ifdef Q_OS_LINUX
        qputenv("XDG_RUNTIME_DIR", QFile::encodeName(m_folder->path() + u"/runtime"_s));
#endif
        signIn(Mail, "mail");
        signIn(Chat, "chat");
    }

    /** Whoever has not asked for it gets what there was before there was a vault. */
    void offNothingOfItRuns()
    {
        const Tree before = filesIn(m_folder->path());
        Program program(data());
        QVERIFY(!program->isThere());
        QVERIFY(program.now().stage == Stage::Ready && program.now().inClear == InClear::Off); // Without open().
        QVERIFY(program->isPossible() && program->mayChange());
        QVERIFY(!program->store());
        QCOMPARE(program->helperProcess(), 0);
        QCOMPARE(QDir(program->root()), QDir(data(u"profiles"_s)));
        QCOMPARE(program->rootOf(ProfileVault::folderOf(Mail)), program->root());
        program->takeOver({ ProfileVault::folderOf(Mail) });
        program->goOn();
        program->end(std::chrono::milliseconds(1000));
        int calls = 0;
        program->forget(ProfileVault::folderOf(Mail), [&calls] { ++calls; });
        QCOMPARE(calls, 1);
        QTest::qWait(300);
        QCOMPARE(filesIn(m_folder->path()), before);

        Hub hub(program, data());
        QCOMPARE(hub.now().state, DiskProtection::State::Off);
        QVERIFY(!hub.now().isOn() && !hub.now().isWanted() && !hub.now().isChanging && !hub.now().isOnTrial);
        QCOMPARE(hub.message(), QString());
        QVERIFY(!boxInFront() && hub.stores.isEmpty());
        hub.app->askForPassphrase(PassphraseStep::Set);     // There is no key that it could be for. The settings do not offer it either.
        QTest::qWait(300);
        QVERIFY(!QFile::exists(data(u"vault"_s)));
        QCOMPARE(filesIn(data(folderOf(Mail))), someProfile("mail"));
    }

    void onAndOffAgainAndAgain()
    {
        QByteArray mail = "mail";
        for (int round = 0; round < 3; ++round)
        {
            encrypt();
            if (QTest::currentTestFailed()) { return; }
            verifyEncrypted(mail, "chat");
            if (QTest::currentTestFailed()) { return; }
            {
                // Signed in anew while it was encrypted, or the test would find what never went away.
                Program program(data());
                QVERIFY(program.open());
                program.change(Mail, mail = "mail, round " + QByteArray::number(round));
                QVERIFY(program.encryptAll());
                QCOMPARE(program.now().isLeaving, false);
                QVERIFY(program.turnOff());
                QVERIFY(program.now().isLeaving && program.now().inClear != InClear::Off); // Nothing has happened to it yet.
                QCOMPARE(leaving(), Leaving::Wanted);
            }
            {
                Program program(data());
                QVERIFY(program.open());
                QCOMPARE(program.now().inClear, InClear::Off);
                QVERIFY(program.now().hasLeft && !program.now().notGiven && !program->store());
                QCOMPARE(program->helperProcess(), 0);
                QCOMPARE(program.filesOf(Mail), someProfile(mail)); // The engine may have them from here on.
                QVERIFY(program.waitUntilGone());
            }
            verifyInTheClear(mail, "chat");
            if (QTest::currentTestFailed()) { return; }
            Program program(data());
            QVERIFY(!program->isThere() && !program.now().hasLeft);
        }
    }

    /** Changed one's mind before anything was encrypted. */
    void onAndOffAtOnce()
    {
        std::optional<Program> program(std::in_place, data());
        QVERIFY(program->turnOn());
        QVERIFY((*program)->isThere());
        (*program)->turnOn();                               // It is.
        const bool needsRestart = program->turnOff();
#ifdef Q_OS_LINUX
        QVERIFY(!needsRestart);
        QCOMPARE(program->now().inClear, InClear::Off);
#else
        QVERIFY(needsRestart);
        program.reset();
        program.emplace(data());
        QVERIFY(program->open());
#endif
        QVERIFY(program->waitUntilGone());
        program.reset();
        verifyInTheClear("mail", "chat");
    }

    void killedWhileItIsTurnedOff_data()
    {
        QTest::addColumn<int>("then");
        QTest::newRow("the next start goes on") << 0;
        QTest::newRow("the next start is killed as well") << 1;
        QTest::newRow("the wish is taken back") << 2;
    }

    /** From the click to the end of the vault, at every step that anything takes on the disk. */
    void killedWhileItIsTurnedOff()
    {
        QFETCH(int, then);
        int last = 1;
        for (;; ++last)
        {
            QVERIFY(last < 200);
            init();
            encrypt();
            if (QTest::currentTestFailed()) { return; }
            const int code = lifeOf(data(), last, u"off"_s);
            QVERIFY(code != Unexpected);
            if (code == 0) { break; }                       // There are no more steps.

            const Leaving at = leaving();
            const auto where = qScopeGuard([&] { if (QTest::currentTestFailed()) { qWarning() << "Killed at step" << last << "with the wish" << int(at); } });
            if (then == 1)
            {
                // As far as it comes, again and again.
                for (int once : { 1 + last * 7 % 11, 2, 1 + last * 5 % 7 }) { QVERIFY(lifeOf(data(), once, u"start"_s) != Unexpected); }
            }
            if (then == 2 && at == Leaving::Wanted)
            {
                QVERIFY(QFile::remove(data(u"vault/turn-off"_s)));
                verifyEncrypted("mail", "chat");
                if (QTest::currentTestFailed()) { return; }
            }
            {
                Program program(data());
                QVERIFY(program.open());
                QCOMPARE(program.filesOf(Mail), someProfile("mail"));
                QCOMPARE(program.filesOf(Chat), someProfile("chat"));
                if (then == 0) { QCOMPARE(program.now().inClear == InClear::Off, at != Leaving::No || !QFile::exists(data(u"vault"_s))); }
                if (program.now().inClear != InClear::Off) { QVERIFY(program.turnOff()); }
            }
            {
                Program program(data());
                QVERIFY(program.open());
                QCOMPARE(program.now().inClear, InClear::Off);
                QVERIFY(program.waitUntilGone());
            }
            verifyInTheClear("mail", "chat");
            if (QTest::currentTestFailed()) { return; }
        }
        qInfo("Killed at each of %d steps.", last - 1);
        QVERIFY(last > 12);
        verifyInTheClear("mail", "chat");
    }

    /** By the clock and not by our own steps, on the way in as on the way out. After each time somebody signs in to another account. */
    void killedAtAnyMoment()
    {
        const quint32 seed = QRandomGenerator::global()->generate();
        qInfo("Seed %u", seed);
        QRandomGenerator random(seed);
        QByteArray mail = "mail";
        int longest = 0;                                    // On, and off again.
        for (int i = 0; i < 2; ++i)
        {
            QElapsedTimer clock;
            clock.start();
            QCOMPARE(lifeOf(data(), 0, u"turn"_s), 0);
            longest = std::max(longest, int(clock.elapsed()));
        }
        int kills = 0;
        for (int round = 0; round < 30; ++round)
        {
            const int code = lifeOf(data(), 0, u"turn"_s, random.bounded(longest / 5, longest + longest / 5));
            QVERIFY(code != Unexpected);
            kills += code == 0 ? 0 : 1;
            Program program(data());
            QVERIFY(program.open());
            QVERIFY(program.now().inClear == InClear::Off || program.encryptAll()); // Apps wait for that where it has begun.
            QVERIFY2(program.filesOf(Mail) == someProfile(mail), "Seed " + QByteArray::number(seed) + ", round " + QByteArray::number(round));
            QCOMPARE(program.filesOf(Chat), someProfile("chat"));
            program.change(Mail, mail = "account " + QByteArray::number(round));
        }
        qInfo("Killed %d of 30 times, within %d ms.", kills, longest);
        QVERIFY(kills > 5);
        lifeOf(data(), 0, u"off"_s);
        // Whoever is ended between a new key and the note of its name leaves the key behind. It opens nothing. And nobody deletes a key that he
        // does not know: it could be that of a vault put aside.
        const QString keys = m_folder->path() + u"/state"_s;
        for (const QString& name : namesIn(keys))
        {
            QVERIFY2(name.endsWith(".key"_L1) || name.endsWith(".key.new"_L1), qPrintable(name));
            QVERIFY(QFile::remove(keys + u'/' + name));
        }
        QDir().rmdir(keys);
        verifyInTheClear(mail, "chat");
    }

    /** With a passphrase nothing begins before it has been typed. Quitting in front of the box changes nothing. */
    void withAPassphrase()
    {
        encrypt();
        const std::atomic<bool> never = false;
        QCOMPARE(VaultKeeper(placesIn(data()), never).usePassphrase(secretFrom(u"right"_s), {}), VaultChange::Done);
        {
            Program program(data());
            QVERIFY(!program.open() && program.now().stage == Stage::NeedsPassphrase);
            QVERIFY(program.open(u"right"_s));
            QVERIFY(program.turnOff());
        }
        {
            Program program(data());
            QVERIFY(!program.open());
            QVERIFY(program.now().stage == Stage::NeedsPassphrase && program.now().isLeaving);
            QVERIFY(!program.open(u"wrong"_s) && program.now().isLeaving);
        }
        QCOMPARE(leaving(), Leaving::Wanted);
        QVERIFY(QFile::exists(data(encryptedOf(Mail))));
        {
            // As the user sees it.
            Program program(data());
            VaultQuestion question(*program.vault, false);
            QString said;
            QTimer person;
            person.callOnTimeout([&]
            {
                Box* const box = boxInFront();
                if (!box || !said.isEmpty()) { return; }
                said = box->text() + u'\n' + box->detail();
                box->findChild<QLineEdit*>()->setText(u"right"_s);
                box->accept();
            });
            person.start(20);
            QVERIFY(question.open());
            QVERIFY2(said.contains("Type it a last time. Comms Hub then decrypts your sign-ins"_L1), qPrintable(said));
            QVERIFY(program.now().inClear == InClear::Off && program.now().hasLeft);
            QVERIFY(program.waitUntilGone());
        }
        verifyInTheClear("mail", "chat");
    }

    /** One of them is damaged. Then all stay encrypted and usable, and the user hears which one it was. */
    void oneThatCanNotBeGivenBack()
    {
        {
            ConfigStore store(data(), {});
            store.load();
            store.update([](HubConfig& config) { for (Service& one : config.services) { one.enabled = one.id == u"slack"_s || one.id == u"teams"_s; } config.settings.activeServiceId = u"teams"_s; });
            store.flush();
        }
        const QString slack = ProfileVault::folderOf(u"slack"_s);
        signIn(u"slack"_s, "slack");
        encrypt();
        if (QTest::currentTestFailed()) { return; }
#ifdef Q_OS_WIN
        const QString file = data(encryptedOf(u"slack"_s));
#else
        const QString file = data(u"vault/profiles/%1/data/Local Storage/leveldb/000003.log"_s.arg(slack));
#endif
        const QByteArray whole = contentOf(file);
#ifdef Q_OS_WIN
        QByteArray damaged = whole;
        damaged[damaged.size() / 2] = char(damaged[damaged.size() / 2] ^ 1);
        put(file, damaged);
#else
        if (::geteuid() == 0) { QSKIP("Root can read everything."); }
        QVERIFY(QFile::setPermissions(file, QFile::Permissions()));
#endif
        for (int start = 0; start < 2; ++start)
        {
            {
                Program program(data());
                QVERIFY(program.open());
                QVERIFY(program.turnOff());
            }
            Program program(data());
            QVERIFY(program.open());
            QVERIFY(program.now().inClear == InClear::No || program.now().inClear == InClear::WhileAwake);
            QVERIFY(program.now().notGiven && !program.now().isLeaving && !program.now().hasLeft);
            QCOMPARE(program.now().notGiven->folder, slack);
            QCOMPARE(program.now().notGiven->neededBytes, 0);
            QCOMPARE(leaving(), Leaving::No);
            QCOMPARE(program.filesOf(Mail), someProfile("mail"));
            QCOMPARE(program.filesOf(Chat), someProfile("chat"));
#ifdef Q_OS_LINUX
            QCOMPARE(namesIn(data(u"profiles"_s)), QStringList()); // Nothing lies about in the clear.
#endif
            Hub hub(program, data());
            QVERIFY(hub.now().isOn() && !hub.now().isLeaving);
            QTRY_COMPARE(hub.message(), words::notDecryptedBriefly());
            QCOMPARE(hub.now().hindrance, words::notReadable({ u"Slack"_s }, false));
            hub.app.reset();
            program.encryptAll();
        }
        verifyEncrypted("mail", "chat");                    // The next start says nothing of it, and all goes on.
#ifdef Q_OS_WIN
        put(file, whole);
#else
        QVERIFY(QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner));
#endif
        QCOMPARE(lifeOf(data(), 0, u"off"_s), 0);
        QCOMPARE(filesIn(data(folderOf(u"slack"_s))), someProfile("slack"));
        QCOMPARE(filesIn(data(folderOf(Mail))), someProfile("mail"));
        QVERIFY(!QFile::exists(data(u"vault"_s)));
    }

#ifdef Q_OS_LINUX
    /** The same, and the program is killed at every step. Wherever that is: what the settings call encrypted lies nowhere in the clear. */
    void killedWhileItCanNotBeGivenBack()
    {
        if (::geteuid() == 0) { QSKIP("Root can read everything."); }
        const QString file = u"vault/profiles/%1/data/Local Storage/leveldb/000003.log"_s.arg(ProfileVault::folderOf(Chat));
        int last = 1;
        for (int code = 77; code == 77; ++last)
        {
            QVERIFY(last < 50);
            init();
            encrypt();
            if (QTest::currentTestFailed()) { return; }
            QVERIFY(QFile::setPermissions(data(file), QFile::Permissions()));
            code = lifeOf(data(), last, u"off"_s);
            QVERIFY(leaving() != Leaving::Decided);
            if (leaving() == Leaving::No) { QVERIFY2(namesIn(data(u"profiles"_s)).isEmpty(), "In the clear after step " + QByteArray::number(last)); }
        }
        qInfo("Killed at each of %d steps.", last - 2);
        QVERIFY(last > 4);
        QVERIFY(QFile::setPermissions(data(file), QFile::ReadOwner | QFile::WriteOwner));
        verifyEncrypted("mail", "chat");
    }

    /** What an end at the wrong moment has left goes at the next start, although nobody wants to stop any more. */
    void copiesInTheClearDoNotStay()
    {
        encrypt();
        for (const auto& [path, bytes] : someProfile("mail").asKeyValueRange()) { put(data(u"profiles/.back/mail/"_s + path), bytes); }
        verifyEncrypted("mail", "chat");
        QCOMPARE(namesIn(data(u"profiles"_s)), QStringList());
    }

    void theHelperEndsWhileItIsTurnedOff_data()
    {
        QTest::addColumn<bool>("isKilled");
        QTest::newRow("killed") << true;
        QTest::newRow("its folder is taken away") << false;
    }

    /** At each step. Either all are back, or all are still encrypted and the apps go on with them at this very start. */
    void theHelperEndsWhileItIsTurnedOff()
    {
        QFETCH(bool, isKilled);
        int failures = 0;
        for (int last = 1, isOver = 0; !isOver; ++last)
        {
            QVERIFY(last < 50);
            init();
            encrypt();
            {
                Program program(data());
                QVERIFY(program.open() && program.turnOff());
            }
            if (QTest::currentTestFailed()) { return; }
            Program program(data());
            int count = 0;
            atStep = [&]
            {
                if (++count != last) { return; }
                const qint64 helper = program->helperProcess();
                const QStringList places = namesIn(m_folder->path() + u"/runtime/comms-hub-native"_s);
                if (helper == 0 || places.size() != 1) { return; }
                if (isKilled) { ::kill(pid_t(helper), SIGKILL); }
                QProcess::execute(u"/usr/bin/fusermount3"_s, { u"-u"_s, u"-z"_s, m_folder->path() + u"/runtime/comms-hub-native/"_s + places.constFirst() });
            };
            const auto end = qScopeGuard([] { atStep = {}; });
            QVERIFY(program.open());
            const auto where = qScopeGuard([&] { if (QTest::currentTestFailed()) { qWarning() << "At step" << last; } });
            const bool isOff = program.now().inClear == InClear::Off;
            QVERIFY(isOff || program.now().inClear == InClear::No);
            QCOMPARE(program.filesOf(Mail), someProfile("mail"));
            QCOMPARE(program.filesOf(Chat), someProfile("chat"));
            if (isOff) { QVERIFY(program.waitUntilGone()); isOver = count < last; continue; }
            ++failures;
            QVERIFY(program.now().notGiven && program.now().notGiven->folder.isEmpty()); // It was no profile's fault.
            QCOMPARE(program.now().notGiven->why, u"comms-hub-vault has stopped"_s);
            QVERIFY(!program->hasStopped() && program->helperProcess() != 0);
            QCOMPARE(leaving(), Leaving::No);
            QCOMPARE(namesIn(data(u"profiles"_s)), QStringList());
        }
        qInfo("It could not go on %d times.", failures);
        QVERIFY(failures > 3);
    }

    /** One that can't be looked at is not the same as none. */
    void oneThatCanNotBeLookedAt()
    {
        if (::geteuid() == 0) { QSKIP("Root can read everything."); }
        encrypt();
        const QString closed = data(u"vault/profiles/"_s + ProfileVault::folderOf(Mail));
        {
            Program program(data());
            QVERIFY(program.open() && program.turnOff());
        }
        QVERIFY(QFile::setPermissions(closed, QFile::Permissions()));
        {
            Program program(data());
            QVERIFY(program.open());
            QCOMPARE(program.now().inClear, InClear::No);
            QVERIFY(program.now().notGiven && program.now().notGiven->folder == ProfileVault::folderOf(Mail));
        }
        QVERIFY(QFile::setPermissions(closed, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        verifyEncrypted("mail", "chat");
    }
#endif

    /** A version that may still have to give way to the one before brings nothing back, or that one would find two of each. */
    void notWhileAVersionIsOnTrial()
    {
        encrypt();
        {
            Program program(data());
            program->leaveForNextTime();
            QVERIFY(program.open());
            QVERIFY(!program->mayChange() && !program.turnOff());
            QCOMPARE(leaving(), Leaving::No);
            Hub hub(program, data());
            QVERIFY(hub.now().isOnTrial);
            hub.app->encryptSignIns(false);
            hub.app->askForPassphrase(PassphraseStep::Set);
            QTest::qWait(300);
            QVERIFY(!boxInFront());
            program->goOn();
            QVERIFY(!hub.now().isOnTrial);
            QVERIFY(program.turnOff());
        }
        // The new version comes with the start that was to do it.
        {
            Program program(data());
            program->leaveForNextTime();
            QVERIFY(program.open());
            QVERIFY(program.now().inClear != InClear::Off && program.now().isLeaving);
            QCOMPARE(program.filesOf(Mail), someProfile("mail"));
            program->goOn();
            program->end(std::chrono::milliseconds(LongMs));
#ifdef Q_OS_WIN
            QVERIFY(QFile::exists(data(folderOf(Mail) + u'/' + Cookies))); // What is about to be decrypted is not encrypted again.
#endif
            QCOMPARE(leaving(), Leaving::Wanted);
        }
        {
            Program program(data());
            QVERIFY(program.open());
            QVERIFY(program.now().hasLeft);
            QVERIFY(program.waitUntilGone());
        }
        verifyInTheClear("mail", "chat");

        // Off, and a new version comes.
        Program program(data());
        program->leaveForNextTime();
        Hub hub(program, data());
        hub.app->encryptSignIns(true);
        QTest::qWait(300);
        QVERIFY(!boxInFront() && !program->isThere());
    }

    /** It knows nothing of the wish, and makes new profiles where it expects them. */
    void anOlderVersionInBetween()
    {
        encrypt();
        {
            Program program(data());
            QVERIFY(program.open());
            QVERIFY(program.turnOff());
        }
        signIn(Mail, "somebody who has only looked");
        QVERIFY(lifeOf(data(), 0, u"start"_s) == 0);
#ifdef Q_OS_WIN
        verifyInTheClear("somebody who has only looked", "chat"); // There a folder with cookies always counts, see SealedProfile.h.
#else
        verifyInTheClear("mail", "chat");
#endif
    }

    /** Both are turned off, one after the other, and each has its own. The key of the first one is not deleted with the second. */
    void aCopyOfTheFolder()
    {
        encrypt();
        copyAll(data(), m_folder->path() + u"/copy"_s);
        QDir().mkpath(m_folder->path() + u"/copy/profiles"_s); // The program always makes this one.
        QCOMPARE(lifeOf(m_folder->path() + u"/copy"_s, 0, u"off"_s), 0);
        QCOMPARE(filesIn(m_folder->path() + u"/copy/"_s + folderOf(Mail)), someProfile("mail"));
        QVERIFY(!QFile::exists(m_folder->path() + u"/copy/vault"_s));
        verifyEncrypted("mail", "chat");
        if (QTest::currentTestFailed()) { return; }
        QCOMPARE(lifeOf(data(), 0, u"off"_s), 0);
        QVERIFY(QDir(m_folder->path() + u"/copy"_s).removeRecursively());
        verifyInTheClear("mail", "chat");
    }

    /** What lies on the disk counts. The settings may be lost, or come from another copy. */
    void theSettingsHaveNoSay()
    {
        encrypt();
        put(data(u"hub-config.json"_s), "{ \"version\": 1, \"settings\": { \"encrypt\": false } }");
        verifyEncrypted("mail", "chat");
        if (QTest::currentTestFailed()) { return; }
        QVERIFY(QFile::remove(data(u"hub-config.json"_s)));
        verifyEncrypted("mail", "chat");
    }

    // ------------------------------------------------------------------------------------------------- what the user sees

    void theUserTurnsItOn()
    {
        Program program(data());
        Hub hub(program, data(), true);
        hub.app->encryptSignIns(false);                     // It is off.
        hub.app->encryptSignIns(true);
        hub.app->encryptSignIns(true);                      // Clicked twice.
        const QString said = press(u"Cancel"_s);
        QVERIFY2(said.startsWith("Encrypt your sign-ins?\n"_L1), qPrintable(said));
        for (const QString& part : words::beforeEncrypting()) { QVERIFY(said.contains(part)); }
#ifdef Q_OS_WIN
        QVERIFY(!said.contains("starts again"_L1) && !said.contains("unsent"_L1));
#else
        QVERIFY2(said.contains("starts again"_L1) && said.contains(words::holds(u"Gmail"_s, Protection::Draft)), qPrintable(said));
#endif
        QTRY_VERIFY(!boxInFront());
        QTest::qWait(200);
        QVERIFY(!program->isThere() && hub.restarts == 0);

        hub.app->encryptSignIns(true);
        QVERIFY(!press(u"Encrypt"_s).isEmpty());
        QTRY_VERIFY(program->isThere());
#ifdef Q_OS_WIN
        QTRY_COMPARE(hub.stores, QList<ProfileStore*> { program->store() });
        QVERIFY(program->store());
        QCOMPARE(hub.now().state, DiskProtection::State::WhileAsleep);
        QCOMPARE(hub.restarts, 0);
        hub.app.reset();
#else
        QTRY_COMPARE(hub.restarts, 1);
        QVERIFY(!hub.wasHidden && hub.stores.isEmpty());
        QCOMPARE(hub.now().state, DiskProtection::State::NextTime);
        hub.app.reset();
#endif
        // Asked once and never again.
        program.vault->end(std::chrono::milliseconds(LongMs));
    }

    /** A keyring can take its time. Until then the switch stands where the user has put it, and a box that comes later says what it is about. */
    void saysWhatItWaitsFor()
    {
        using Doing = DiskProtection::Doing;
        std::optional<Program> program(std::in_place, data());
        std::optional<Hub> hub(std::in_place, *program, data());
        constexpr int SlowMs = 1600;                        // Longer than HubApp takes a restart for what was just asked for.
        QCOMPARE(hub->now().doing, Doing::Nothing);
        hub->app->encryptSignIns(true);
        QVERIFY(!press(u"Encrypt"_s).isEmpty());
        QCOMPARE(hub->now().doing, Doing::SavesKey);
        QCOMPARE(hub->now().state, DiskProtection::State::Off);
        QThread::msleep(SlowMs);
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(program->now().inClear == InClear::WhileAwake, LongMs);
        QCOMPARE(hub->now().doing, Doing::Nothing);
#else
        QVERIFY(QTest::qWaitFor([] { return boxInFront() != nullptr; }, LongMs));
        QCOMPARE(hub->now().doing, Doing::Nothing);
        QString said = press(u"Restart"_s);
        QVERIFY2(said.startsWith("Restart Comms Hub?\nThen it encrypts your sign-ins."_L1), qPrintable(said));
        QTRY_COMPARE(hub->restarts, 1);
        hub.reset();
        program.reset();
        program.emplace(data());
        QVERIFY(program->open());
        hub.emplace(*program, data());
        hub->app->encryptSignIns(false);
        QCOMPARE(hub->now().doing, Doing::LooksForRoom);
        QVERIFY(!press(u"Stop encrypting"_s).isEmpty());
        QCOMPARE(hub->now().doing, Doing::SavesKey);
        QThread::msleep(SlowMs);
        QVERIFY(QTest::qWaitFor([] { return boxInFront() != nullptr; }, LongMs));
        said = press(u"Restart"_s);
        QVERIFY2(said.startsWith("Restart Comms Hub?\nThen it decrypts your sign-ins."_L1), qPrintable(said));
        QTRY_COMPARE(hub->restarts, 1);
#endif
    }

#ifdef Q_OS_WIN
    /** That is no reason to clear anything: it only takes another moment. */
    void anotherProgramHoldsIt()
    {
        signIn(u"slack"_s, "slack");
        encrypt();
        if (QTest::currentTestFailed()) { return; }
        {
            Program program(data());
            QVERIFY(program.open());
            QCOMPARE(program.filesOf(u"slack"_s), someProfile("slack")); // It is awake,
            QVERIFY(program.turnOff());                                  // and "Quit" does not encrypt it again, nor has to say so.
            program->end(std::chrono::milliseconds(LongMs));
        }
        const HANDLE file = CreateFileW(QDir::toNativeSeparators(data(folderOf(u"slack"_s) + u'/' + Cookies)).toStdWString().c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                        OPEN_EXISTING, 0, nullptr);
        QVERIFY(file != INVALID_HANDLE_VALUE);
        Program program(data(), { .edgeTakesMs = 300 });
        QVERIFY(program.open());
        QVERIFY(program.now().notGiven && program.now().notGiven->isInUse);
        Hub hub(program, data());
        QTRY_COMPARE(hub.message(), words::notDecryptedBriefly());
        QCOMPARE(hub.now().hindrance, words::inUse({ u"Slack"_s }));
        CloseHandle(file);
    }

    /** At "Quit" nobody sees the settings any more. */
    void theNextStartNamesWhatStayedInTheClear()
    {
        for (const QString& app : { u"slack"_s, u"gmail"_s }) { signIn(app, "somebody"); }
        encrypt();
        if (QTest::currentTestFailed()) { return; }
        {
            Program program(data(), { .giveUpAfterMs = 500 });
            QVERIFY(program.open() && program.now().leftAtEnd.isEmpty());
            for (const QString& app : { u"slack"_s, u"gmail"_s }) { QCOMPARE(program.filesOf(app), someProfile("somebody")); }
            const HANDLE file = CreateFileW(QDir::toNativeSeparators(data(folderOf(u"slack"_s) + u"/Network/Preferences"_s)).toStdWString().c_str(), GENERIC_READ,
                                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            QVERIFY(file != INVALID_HANDLE_VALUE);
            program->end(std::chrono::milliseconds(LongMs));
            CloseHandle(file);
        }
        {
            Program program(data());
            QVERIFY(program.open());
            Hub hub(program, data());
            QTRY_COMPARE(hub.message(), words::leftAtQuitBriefly());
            QCOMPARE(hub.now().hindrance, words::leftAtQuit({ u"Slack"_s }));
            hub.app.reset();
            QVERIFY(program.encryptAll());
        }
        Program program(data());
        QVERIFY(program.open() && program.now().leftAtEnd.isEmpty());
        QCOMPARE(program.filesOf(u"slack"_s), someProfile("somebody"));
    }

    /** It was kept in case somebody can read it after all, and nobody else will say that it goes. */
    void saysThatADamagedFileGoes()
    {
        encrypt();
        put(data(u"vault/%1.damaged"_s.arg(ProfileVault::folderOf(u"slack"_s))), "nobody can read this");
        Program program(data());
        QVERIFY(program.open());
        Hub hub(program, data());
        hub.app->encryptSignIns(false);
        const QString said = press(u"Cancel"_s);
        QVERIFY2(said.contains("The damaged file of Slack is deleted."_L1), qPrintable(said));
    }
#endif

    void theUserTurnsItOff()
    {
        encrypt();
        {
            Program program(data());
            QVERIFY(program.open());
            QCOMPARE(program.filesOf(Mail), someProfile("mail"));
            Hub hub(program, data(), true);
            QVERIFY(hub.now().isOn());
            hub.app->encryptSignIns(true);                  // It is on.
            hub.app->encryptSignIns(false);
            hub.app->encryptSignIns(false);
            const QString said = press(u"Cancel"_s);
            QVERIFY2(said.startsWith("Stop encrypting your sign-ins?\n"_L1) && said.contains("starts again"_L1), qPrintable(said));
            QVERIFY2(said.contains(words::holds(u"Gmail"_s, Protection::Draft)) && !said.contains("passphrase"_L1), qPrintable(said));
            QTRY_VERIFY(!boxInFront());
            QTest::qWait(200);
            QVERIFY(leaving() == Leaving::No && hub.restarts == 0 && !hub.now().isChanging);

            hub.app->encryptSignIns(false);
            QVERIFY(!press(u"Stop encrypting"_s).isEmpty());
            QTRY_COMPARE(hub.restarts, 1);
            QVERIFY(leaving() == Leaving::Wanted && hub.now().isLeaving && hub.now().isChanging);
            hub.app->encryptSignIns(false);
            QTest::qWait(200);
            QVERIFY(!boxInFront());
            hub.app.reset();
            program->end(std::chrono::milliseconds(LongMs));
#ifdef Q_OS_WIN
            QVERIFY(QFile::exists(data(folderOf(Mail) + u'/' + Cookies)));
#endif
        }
        Program program(data());
        QVERIFY(program.open());
        Hub hub(program, data());
        QCOMPARE(hub.now().state, DiskProtection::State::Off);
        QTRY_COMPARE(hub.message(), words::decrypted());
        QVERIFY(program.waitUntilGone());
    }

    /** The disk takes nothing. It is said, and nothing has changed. */
    void nothingCanBeWritten()
    {
#ifdef Q_OS_WIN
        QSKIP("There the owner can always write into a folder.");
#else
        if (::geteuid() == 0) { QSKIP("Root can write everywhere."); }
        encrypt();
        Program program(data());
        QVERIFY(program.open());
        Hub hub(program, data());
        QVERIFY(QFile::setPermissions(data(u"vault"_s), QFile::ReadOwner | QFile::ExeOwner));
        hub.app->encryptSignIns(false);
        QVERIFY(!press(u"Stop encrypting"_s).isEmpty());
        QTRY_COMPARE(hub.message(), words::notDecryptedBriefly());
        QVERIFY2(hub.now().hindrance.startsWith("Not turned off: the folder can't be written."_L1), qPrintable(hub.now().hindrance));
        QVERIFY(QFile::setPermissions(data(u"vault"_s), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        hub.app->encryptSignIns(false);
        QCOMPARE(hub.now().hindrance, QString());           // From the next try on nothing is said of the last one.
        QVERIFY(!press(u"Cancel"_s).isEmpty());
        QVERIFY(leaving() == Leaving::No && hub.restarts == 0 && !hub.now().isLeaving);
#endif
    }

    /** What lies in the vault can be more than the disk takes a second time. The user hears that before anything begins. */
    void needsRoom()
    {
#ifdef Q_OS_WIN
        QSKIP("Files with holes are not made that easily there.");
#else
        encrypt();
        const QString large = u"data/large"_s;
        {
            Program program(data());
            QVERIFY(program.open());
            const QString file = program->root() + u'/' + ProfileVault::folderOf(Mail) + u'/' + large;
            put(file, "x");
            QVERIFY(QFile::resize(file, qint64(1) << 42));
            Hub hub(program, data());
            hub.app->encryptSignIns(false);
            QTRY_COMPARE(hub.message(), words::noRoomBriefly());
            QVERIFY2(hub.now().hindrance.contains("have to be free on the disk"_L1), qPrintable(hub.now().hindrance));
            QVERIFY(!boxInFront() && !hub.now().isChanging && leaving() == Leaving::No);
            hub.app.reset();
            QVERIFY(program.turnOff());                    // The room was there, and has gone meanwhile.
        }
        {
            Program program(data());
            QVERIFY(program.open());
            QCOMPARE(program.now().inClear, InClear::No);
            QVERIFY(program.now().notGiven && program.now().notGiven->neededBytes > (qint64(1) << 42));
            QCOMPARE(namesIn(data(u"profiles"_s)), QStringList());
            Hub hub(program, data());
            QTRY_COMPARE(hub.message(), words::noRoomBriefly());
            QCOMPARE(hub.now().hindrance, words::roomToDecrypt(program.now().notGiven->neededBytes));
            hub.app.reset();
            QVERIFY(QFile::remove(program->root() + u'/' + ProfileVault::folderOf(Mail) + u'/' + large));
        }
        verifyEncrypted("mail", "chat");
#endif
    }

    /** COMMSHUB_SHOTS names a folder for them. The settings themselves are in tst_ui_passphrase.cpp. */
    void pictures_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("scale");
        for (const char* const theme : { "type", "soft" })
        {
            for (const bool dark : { true, false })
            {
                for (const double scale : { 1.0, 1.5 })
                {
                    QTest::addRow("%s-%s-%d", theme, dark ? "dark" : "light", int(scale * 100)) << QString::fromLatin1(theme) << dark << scale;
                }
            }
        }
    }
    void pictures()
    {
        if (qEnvironmentVariableIsEmpty("COMMSHUB_SHOTS")) { QSKIP("COMMSHUB_SHOTS is not set."); }
        QFETCH(QString, theme);
        QFETCH(bool, dark);
        QFETCH(double, scale);
        const auto over = qScopeGuard([] { pauseMs = 0; textScale = 1.0; ThemeHost::instance().apply({}); });
        textScale = scale;
        Settings look;
        look.theme = theme;
        look.appearance = dark ? Appearance::Dark : Appearance::Light;
        const QString folder = qEnvironmentVariable("COMMSHUB_SHOTS") + u'/' + QString::fromLatin1(QTest::currentDataTag());
        QVERIFY(QDir().mkpath(folder));
        const auto save = [&](QWidget* widget, const QString& name) { QTest::qWait(300); widget->grab().save(folder + u'/' + name + u".png"_s); };
        {
            ConfigStore store(data(), {});
            store.load();
            store.update([&](HubConfig& config) { config.settings = look; });
            store.flush();
        }
        {
            Program program(data());
            Hub hub(program, data(), true);
            hub.app->encryptSignIns(true);
            QTRY_VERIFY(boxInFront());
            save(boxInFront(), u"box-encrypt"_s);
            QVERIFY(!press(u"Cancel"_s).isEmpty());
            MainWindow* const window = hub.app->mainWindow();
            const auto say = [&](const QString& name, const QString& text, Tone tone)
            {
                window->findChild<Messages*>()->dismiss();
                window->showStatus(text, tone, {});
                save(window, name);
            };
            say(u"say-obstacle"_s, words::obstacleBriefly(DiskProtection::Obstacle::NoPackage), Tone::Error);
            say(u"say-not-encrypted"_s, words::notEncryptedBriefly(), Tone::Error);
            say(u"say-decrypted"_s, words::decrypted(), Tone::Info);
            say(u"say-room"_s, words::noRoomBriefly(), Tone::Error);
            say(u"say-not-decrypted"_s, words::notDecryptedBriefly(), Tone::Error);
        }
        encrypt();
        const std::atomic<bool> never = false;
        for (const bool byPassphrase : { false, true })
        {
            if (byPassphrase) { QCOMPARE(VaultKeeper(placesIn(data()), never).usePassphrase(secretFrom(u"right"_s), {}), VaultChange::Done); }
            Program program(data());
            QVERIFY(program.open() || program.open(u"right"_s));
            Hub hub(program, data());
            hub.app->encryptSignIns(false);
            QTRY_VERIFY(boxInFront());
            save(boxInFront(), byPassphrase ? u"box-decrypt-passphrase"_s : u"box-decrypt"_s);
            QVERIFY(!press(u"Cancel"_s).isEmpty());
            if (byPassphrase) { QVERIFY(program.turnOff()); }
        }
        Program program(data());
        pauseMs = 400;                                      // Nobody is told of what takes a moment.
        VaultQuestion question(*program.vault, false);
        QTimer person;
        bool isAtWork = false;
        person.callOnTimeout([&]
        {
            Box* const box = boxInFront();
            if (!box || !box->isVisible()) { return; }
            auto* const field = box->findChild<QLineEdit*>();
            if (field && field->text().isEmpty())
            {
                box->grab().save(folder + u"/box-unlock.png"_s);
                field->setText(u"right"_s);
                box->accept();
            }
            else if (!field && !std::exchange(isAtWork, true)) { box->grab().save(folder + u"/box-decrypting.png"_s); }
        });
        person.start(300);
        QVERIFY(question.open());
        QVERIFY(isAtWork);
        pauseMs = 0;
        QVERIFY(program.waitUntilGone());
    }
};

int main(int argc, char** argv)
{
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nowhere"); // No keyring: the key goes to a file.
    const QStringList arguments = [&] { QStringList all; for (int i = 1; i < argc; ++i) { all.append(QString::fromLocal8Bit(argv[i])); } return all; }();
    if (arguments.value(0) == LifeSwitch)
    {
        QCoreApplication application(argc, argv);
        const int code = live(arguments.mid(1));
#ifdef Q_OS_WIN
        TerminateProcess(GetCurrentProcess(), UINT(code));  // In Wine it would never end by itself.
#endif
        return code;
    }
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
    QApplication application(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    ThemeHost theme([] { return textScale; });
    TestAppSwitch tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_app_switch.moc"
