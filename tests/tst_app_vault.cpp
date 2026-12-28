/**
 * @file tst_app_vault.cpp
 * @brief Which profiles are used, and where: encrypted, in the clear where that is not possible, and not at all while they can't be opened.
 *
 * With a folder that is really mounted, so most of it needs fuse3. The pages are without an engine.
 */
#include "FakeWebView.h"
#include "app/HubApp.h"
#include "app/ProfileVault.h"
#include "app/VaultQuestion.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "core/ServiceManager.h"
#include "engine/Engine.h"
#include "ui/ThemeHost.h"

#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWidget>

#include <csignal>
#include <memory>

#include <sys/prctl.h>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

using Stage = VaultState::Stage;
using InClear = VaultState::InClear;

QByteArray contentOf(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void put(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) { qFatal("Cannot write %s", qPrintable(path)); }
}

/** A computer: its data folder, its home for the key, and the program that is started on it again and again. */
class Computer
{
public:
    QString data() const { return m_folder.path(); }
    QString plain(const QString& path = {}) const { return data() + u"/profiles/"_s + path; }
    QString stored(const QString& path = {}) const { return data() + u"/vault/profiles/"_s + path; }
    QString keys() const { return data() + u"/state/"_s; }

    void signIn(const QString& folder) const { put(plain(folder + u"/data/Cookies"_s), "signed in to " + folder.toUtf8()); }

    ProfileVault& start(bool canMount = true)
    {
        stop();
        const VaultPlaces places { data() + u"/vault"_s, keys(), data() + u"/trial-"_s, { 200, 200, 200 } };
        vault = std::make_unique<ProfileVault>(plain(), places, canMount ? &m_mount : nullptr);
        QEventLoop loop;
        QObject::connect(vault.get(), &ProfileVault::opened, &loop, &QEventLoop::quit);
        vault->open();
        loop.exec();
        return *vault;
    }
    void stop()
    {
        vault.reset();
        m_mount.end();
        if (!m_mount.waitForEnd(10000)) { qFatal("The helper stays."); }
    }

    ~Computer() { stop(); }

    std::unique_ptr<ProfileVault> vault;

private:
    QTemporaryDir m_folder;
    VaultMount m_mount;
};

struct Pages
{
    test::FakeWebViews views;
    QStringList opened;
    QStringList deleted;
    std::function<void(bool)> answerDeletion;
};

/** Presses these buttons, one in each box. What the boxes said, or nothing if it came differently. */
QStringList answer(const ProfileVault& vault, QStringList presses, bool& goesOn)
{
    QStringList said;
    QTimer person;
    QObject::connect(&person, &QTimer::timeout, &person, [&]
    {
        auto* const box = qobject_cast<Box*>(QApplication::activeModalWidget());
        if (!box) { return; }
        said.append(box->text() + u'|' + box->detail());
        const QString next = presses.isEmpty() ? QString() : presses.takeFirst();
        for (QPushButton* const button : box->buttons()) { if (button->text() == next) { button->click(); return; } }
        presses.append(u"not found: "_s + next);
        box->reject();
    });
    person.start(20);
    goesOn = askAboutVault(vault);
    return presses.isEmpty() ? said : QStringList();
}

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

class PageEngine final : public Engine
{
public:
    explicit PageEngine(Pages& pages) : m_pages(pages) {}
    QString description() const override { return u"Test engine"_s; }
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate&) override
    {
        m_pages.opened.append(service.id);
        return std::make_unique<Page>(m_pages.views, service);
    }
    void releaseProfile(const QString&) override {}
    void deleteProfileData(const QString& id, std::function<void(bool)> done) override
    {
        m_pages.deleted.append(id);
        m_pages.answerDeletion = std::move(done);
    }
    QList<qint64> sharedProcessIds() const override { return {}; }

private:
    Pages& m_pages;
};

} // namespace

class TestAppVault final : public QObject
{
    Q_OBJECT

private:
    static bool canMount() { return VaultMount::foreseen().problem == VaultMount::Problem::None; }

private slots:
    void withoutAMountNothingChanges()
    {
        Computer computer;
        computer.signIn(u"mail"_s);
        ProfileVault& vault = computer.start(false);
        QCOMPARE(vault.state().stage, Stage::Ready);
        QCOMPARE(vault.state().inClear, InClear::NotHere);
        QVERIFY(vault.problem().isEmpty());
        QCOMPARE(QDir(vault.root()), QDir(computer.plain()));
        vault.takeOver({ u"mail"_s });
        int calls = 0;
        vault.forget(u"mail"_s, [&calls] { ++calls; });
        QCOMPARE(calls, 1);
        QCOMPARE(contentOf(computer.plain(u"mail/data/Cookies"_s)), "signed in to mail");
        QVERIFY(!QFile::exists(computer.data() + u"/vault"_s));
    }

    void withoutAPlaceForTheKeyItGoesOnInTheClear()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        computer.signIn(u"mail"_s);
        put(computer.data() + u"/state"_s, "a file, so no key can be kept below it");
        ProfileVault& vault = computer.start();
        QCOMPARE(vault.state().stage, Stage::Ready);
        QCOMPARE(vault.state().inClear, InClear::NoKeyPlace);
        QCOMPARE(vault.rootOf(u"mail"_s), vault.root());
        QCOMPARE(QDir(vault.root()), QDir(computer.plain()));
    }

    void takesOverTheOneOnScreenFirst()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        for (const QString& name : { u"a"_s, u"b"_s, u"c"_s, u"d"_s }) { computer.signIn(name); }
        ProfileVault& vault = computer.start();
        QCOMPARE(vault.state().stage, Stage::Ready);
        QCOMPARE(vault.state().inClear, InClear::No);
        QCOMPARE(vault.state().waiting.size(), 4);
        QVERIFY(vault.root() != computer.plain());
        QStringList order;
        connect(&vault, &ProfileVault::ready, this, [&](const QString& folder)
        {
            order.append(folder);
            QVERIFY(!vault.state().waiting.contains(folder));
            QCOMPARE(contentOf(vault.rootOf(folder) + u'/' + folder + u"/data/Cookies"_s), "signed in to " + folder.toUtf8());
            if (order.size() == 1) { vault.takeNext(u"d"_s); }
        });
        vault.takeOver({ u"c"_s, u"no such"_s });
        QTRY_COMPARE(order.size(), 4);
        QCOMPARE(order.first(), u"c"_s);
        QVERIFY(order.indexOf(u"d"_s) <= 2);                // Another one may have been begun already.
        QVERIFY(vault.state().waiting.isEmpty() && vault.state().leftInClear.isEmpty());
        QVERIFY(vault.state().clearedAt.isValid());
        QVERIFY(QDir(computer.plain()).isEmpty());
        QVERIFY(!contentOf(computer.stored(u"c/data/Cookies"_s)).contains("signed in"));
    }

    void oneThatCanNotBeTakenOverIsUsedWhereItIs()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        computer.signIn(u"good"_s);
        computer.signIn(u"odd"_s);
        QVERIFY(QFile::link(computer.data(), computer.plain(u"odd/data/elsewhere"_s)));
        for (int start = 0; start < 2; ++start)
        {
            ProfileVault& vault = computer.start();
            QCOMPARE(vault.state().waiting.size(), start == 0 ? 2 : 1);
            QSignalSpy ready(&vault, &ProfileVault::ready);
            vault.takeOver({});
            QTRY_COMPARE(ready.size(), start == 0 ? 2 : 1);
            QCOMPARE(vault.state().leftInClear, QStringList { u"odd"_s });
            QCOMPARE(QDir(vault.rootOf(u"odd"_s)), QDir(computer.plain()));
            QCOMPARE(vault.rootOf(u"good"_s), vault.root());
        }
        QVERIFY(QFile::remove(computer.plain(u"odd/data/elsewhere"_s)));
        ProfileVault& vault = computer.start();
        QSignalSpy ready(&vault, &ProfileVault::ready);
        vault.takeOver({});
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(contentOf(vault.rootOf(u"odd"_s) + u"/odd/data/Cookies"_s), "signed in to odd");
    }

    void forgetsWhatWaitsAndWhatIsLeft()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        for (const QString& name : { u"a"_s, u"b"_s, u"odd"_s }) { computer.signIn(name); }
        QVERIFY(QFile::link(computer.data(), computer.plain(u"odd/data/elsewhere"_s)));
        ProfileVault& vault = computer.start();
        QStringList events;
        connect(&vault, &ProfileVault::ready, this, [&](const QString& folder) { events.append(u"ready "_s + folder); });
        vault.takeOver({ u"a"_s });
        // One that is being worked on, and one that still waits.
        vault.forget(u"a"_s, [&] { events.append(u"gone a"_s); });
        vault.forget(u"b"_s, [&] { events.append(u"gone b"_s); });
        QVERIFY(!vault.state().waiting.contains(u"a"_s) && !vault.state().waiting.contains(u"b"_s));
        QTRY_COMPARE(events.size(), 5);
        for (const QString& name : { u"a"_s, u"b"_s })
        {
            QVERIFY(events.indexOf(u"gone "_s + name) < events.indexOf(u"ready "_s + name));
            QVERIFY(!QFile::exists(computer.plain(name)));
            QVERIFY(contentOf(vault.root() + u'/' + name + u"/data/Cookies"_s).isEmpty());
        }
        // In use in the clear: that folder is the engine's to delete, and only what else there is of it is ours.
        put(vault.root() + u"/odd/data/Cookies"_s, "an older sign-in");
        bool isGone = false;
        vault.forget(u"odd"_s, [&] { isGone = true; });
        QTRY_VERIFY(isGone);
        QVERIFY(!QFile::exists(vault.root() + u"/odd"_s));
        // Nothing comes back at the next start either.
        ProfileVault& next = computer.start();
        QVERIFY(next.state().waiting.isEmpty());
    }

    void endsInTheMiddleAndGoesOnLater()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        const QByteArray large(3000000, 'x');
        for (int i = 0; i < 12; ++i)
        {
            computer.signIn(QString::number(i));
            put(computer.plain(QString::number(i) + u"/data/large"_s), large + QByteArray::number(i));
        }
        qsizetype left = 12;
        for (int start = 0; left > 0; ++start)
        {
            QVERIFY(start < 60);
            ProfileVault& vault = computer.start();
            QVERIFY(vault.state().waiting.size() <= left);
            QSignalSpy ready(&vault, &ProfileVault::ready);
            vault.takeOver({});
            QTest::qWait(20 + 15 * start);
            left = vault.state().waiting.size();
        }
        ProfileVault& vault = computer.start();
        QVERIFY(vault.state().waiting.isEmpty());
        for (int i = 0; i < 12; ++i)
        {
            const QString folder = vault.root() + u'/' + QString::number(i) + u"/data/"_s;
            QCOMPARE(contentOf(folder + u"Cookies"_s), "signed in to " + QByteArray::number(i));
            QVERIFY(contentOf(folder + u"large"_s) == large + QByteArray::number(i));
        }
    }

    void aLostKeyNeverMeansEmptyProfiles()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        put(computer.start().root() + u"/mail/data/Cookies"_s, "signed in");
        QVERIFY(QDir().rename(computer.keys(), computer.data() + u"/elsewhere"_s));
        ProfileVault& locked = computer.start();
        QCOMPARE(locked.state().stage, Stage::NoKey);
        QVERIFY(!locked.problem().isEmpty());
        QCOMPARE(locked.helperProcess(), 0);
        // Unless it comes back.
        QVERIFY(QDir(computer.keys()).removeRecursively());
        QVERIFY(QDir().rename(computer.data() + u"/elsewhere"_s, computer.data() + u"/state"_s));
        QCOMPARE(contentOf(computer.start().root() + u"/mail/data/Cookies"_s), "signed in");
    }

    /** Nobody may be kept out of the program for good. */
    void thereIsAlwaysAWayOn()
    {
        Computer computer;
        const auto data = [&] { return QDir(computer.data()).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name); };
        put(computer.stored(u"mail/data/Cookies"_s), "encrypted"); // And neither copy of vault.json is there.
        const ProfileVault& vault = computer.start();
        QVERIFY(vault.state().stage == Stage::Damaged || vault.state().stage == Stage::NoMount); // As this system has fuse3 or not.

        bool goesOn = true;
        QStringList said = answer(vault, { u"Quit"_s }, goesOn);
        QVERIFY(said.size() == 1 && said.first().endsWith(vault.problem()) && !goesOn);
        said = answer(vault, { u"Start afresh"_s, u"Cancel"_s, u"Try again"_s }, goesOn);
        QVERIFY(said.size() == 3 && goesOn);
        QCOMPARE(data(), QStringList { u"vault"_s });
        said = answer(vault, { u"Start afresh"_s, u"Start afresh"_s }, goesOn);
        QVERIFY(said.size() == 2 && goesOn);
        QCOMPARE(data().size(), 1);
        const QString aside = data().first();
        QVERIFY(aside.startsWith("vault-aside-2"_L1) && said.last().contains(aside));
        QCOMPARE(contentOf(computer.data() + u'/' + aside + u"/profiles/mail/data/Cookies"_s), "encrypted");
        QCOMPARE(computer.start().state().stage, Stage::Ready);

        // It can't be moved: said, and asked again.
        computer.stop();
        const VaultPlaces places { computer.data() + u"/not there"_s, computer.keys(), computer.data() + u"/trial-"_s, {} };
        const ProfileVault nowhere(computer.plain(), places, nullptr);
        said = answer(nowhere, { u"Start afresh"_s, u"Start afresh"_s, u"Close"_s, u"Quit"_s }, goesOn);
        QVERIFY(said.size() == 4 && said.at(2).startsWith("The encrypted data could not be moved"_L1) && !goesOn);
    }

    void noticesWhenTheHelperStops()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        ProfileVault& vault = computer.start();
        put(vault.root() + u"/mail/data/Cookies"_s, "signed in");
        QSignalSpy stopped(&vault, &ProfileVault::stopped);
        QTest::qWait(100);
        QCOMPARE(stopped.size(), 0);
        QVERIFY(vault.helperProcess() > 0);
        QCOMPARE(::kill(pid_t(vault.helperProcess()), SIGKILL), 0);
        QTRY_COMPARE(stopped.size(), 1);
        QCOMPARE(contentOf(computer.start().root() + u"/mail/data/Cookies"_s), "signed in");
    }

    void noPageOpensBeforeItsProfileIsThere()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        {
            ConfigStore store(computer.data(), {});
            store.load();
            store.update([](HubConfig& config)
            {
                for (Service& service : config.services) { service.enabled = service.id == u"gmail"_s || service.id == u"calendar"_s || service.id == u"teams"_s; }
                Service own;
                own.id = u"mine"_s;
                own.name = u"Mine"_s;
                own.url = QUrl(u"https://mine.example.com/"_s);
                own.icon = u"builtin:globe"_s;
                own.enabled = true;
                config.services.append(own);
                config.settings.activeServiceId = u"teams"_s;
            });
            store.flush();
        }
        const QByteArray large(8000000, 'x');
        for (const QString& id : { u"gmail"_s, u"teams"_s, u"mine"_s })
        {
            computer.signIn(profileFolderOf(id));
            put(computer.plain(profileFolderOf(id) + u"/data/large"_s), large);
        }
        ProfileVault& vault = computer.start();
        QCOMPARE(vault.state().waiting.size(), 3);          // Gmail and Calendar share one.

        Pages pages;
        HubOptions options;
        options.dataFolder = computer.data();
        options.downloadFolder = computer.data();
        options.desktopIntegration = false;
        options.vault = &vault;
        HubApp app(std::move(options), std::make_unique<PageEngine>(pages));
        const auto opened = [&](const QString& id) { return pages.opened.contains(id); };
        const auto isWaiting = [&](const QString& id) { return vault.state().waiting.contains(profileFolderOf(id)); };
        app.start();
        QVERIFY(pages.opened.isEmpty());
        // Removed with all its data: the engine deletes its part when the rest is gone.
        app.removeService(u"mine"_s, true);
        QVERIFY(!isWaiting(u"mine"_s));
        while (isWaiting(u"teams"_s))
        {
            QVERIFY(!opened(u"teams"_s));
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        QTRY_VERIFY(opened(u"teams"_s));
        app.selectService(u"gmail"_s);
        if (isWaiting(u"gmail"_s)) { QVERIFY(!opened(u"gmail"_s)); }
        QTRY_VERIFY(opened(u"gmail"_s));
        QVERIFY(!isWaiting(u"gmail"_s));
        QCOMPARE(contentOf(vault.root() + u'/' + profileFolderOf(u"gmail"_s) + u"/data/Cookies"_s), "signed in to " + profileFolderOf(u"gmail"_s).toUtf8());
        QTRY_COMPARE(pages.deleted, QStringList { u"mine"_s });
        QVERIFY(!QFile::exists(computer.plain(profileFolderOf(u"mine"_s))));
        QVERIFY(!opened(u"mine"_s));
    }

    /** The last one, see below. */
    void aSystemThatCanNotGoesOnInTheClear()
    {
        // From here on no program that we start gets more rights than we have, as in most containers. There is no way back.
        if (canMount()) { ::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0); }
        if (canMount()) { QSKIP("Root needs nobody else for it."); }
        Computer computer;
        computer.signIn(u"mail"_s);
        ProfileVault& vault = computer.start();
        QCOMPARE(vault.state().stage, Stage::Ready);
        QCOMPARE(vault.state().inClear, InClear::NoMount);
        QVERIFY(vault.state().mountProblem != VaultMount::Problem::None);
        QCOMPARE(QDir(vault.root()), QDir(computer.plain()));
        QVERIFY(!QFile::exists(computer.data() + u"/vault"_s));
        // Not even with a key, once something is encrypted: a new sign-in would make a second truth.
        put(computer.stored(u"mail/data/Cookies"_s), "encrypted");
        ProfileVault& next = computer.start();
        QCOMPARE(next.state().stage, Stage::NoMount);
        QVERIFY(!next.problem().isEmpty());
    }
};

int main(int argc, char** argv)
{
    // No keyring: the key goes to a file.
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nowhere");
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
    QApplication application(argc, argv);
    ThemeHost theme;
    const QTemporaryDir runtime;                            // An empty folder stays there after each mount.
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()));
    TestAppVault tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_app_vault.moc"
