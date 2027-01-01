/**
 * @file tst_app_vault.cpp
 * @brief Which profiles are used, and where: encrypted, in the clear where that is not possible, and not at all while they can't be opened.
 *        And what the user is told and asked until they are.
 *
 * With a folder that is really mounted, so most of it needs fuse3. The pages are without an engine.
 */
#include "FakeWebView.h"
#include "Helper.h"
#ifdef COMMSHUB_DBUS
#include "PretendKeyring.h"
#endif
#include "app/HubApp.h"
#include "app/ProfileVault.h"
#include "app/VaultQuestion.h"
#include "core/ConfigStore.h"
#include "core/ServiceManager.h"
#include "engine/Engine.h"
#include "ui/ThemeHost.h"
#include "ui/Windows.h"
#include "ui/Words.h"
#include "ui/dialogs/PassphraseBox.h"
#include "ui/window/Messages.h"
#include "vault/Passphrase.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <csignal>
#include <memory>
#include <thread>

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

    /** Not opened yet. */
    ProfileVault& prepare(bool canMount = true)
    {
        stop();
        const VaultPlaces places { data() + u"/vault"_s, keys(), data() + u"/trial-"_s, patience };
        vault = std::make_unique<ProfileVault>(plain(), places, canMount ? &m_mount : nullptr);
        return *vault;
    }
    /** Its user wants the encryption, and has said so, but not to a version on trial. */
    ProfileVault& start(bool canMount = true, bool isOnTrial = false)
    {
        prepare(canMount);
        if (canMount && !isOnTrial && !vault->isThere() && turnOn()) { prepare(canMount); }
        if (isOnTrial) { vault->leaveForNextTime(); }
        QEventLoop loop;
        QObject::connect(vault.get(), &ProfileVault::opened, &loop, &QEventLoop::quit);
        vault->open();
        loop.exec();
        return *vault;
    }
    /** False: that did not work. Otherwise the next start does it. */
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
    /** From now on it is asked for. Empty: not any more. */
    bool setPassphrase(const QString& passphrase, const QString& before = {}) const
    {
        const std::atomic<bool> never = false;
        VaultKeeper keeper({ data() + u"/vault"_s, keys(), data() + u"/trial-"_s, patience }, never);
        const SecretText now = secretFrom(before);
        return (passphrase.isEmpty() ? keeper.useThisComputer(now) : keeper.usePassphrase(secretFrom(passphrase), now)) == VaultChange::Done;
    }
    /** Where the key is once the first or the second start with a keyring has come to its end. Who stops the program earlier finds the key where it
     *  was, and the next start begins again. */
    static KeyPlace keyAfter(int start) { return start == 0 ? KeyPlace::KeyFileOnTrial : KeyPlace::GnomeKeyring; }
    QStringList putAside() const { return QDir(data()).entryList({ u"vault-aside-*"_s }, QDir::Dirs); }
    void stop()
    {
        vault.reset();
        m_mount.end();
        if (!m_mount.waitForEnd(10000)) { qFatal("The helper stays."); }
    }

    ~Computer() { stop(); }

    std::unique_ptr<ProfileVault> vault;
    KeyringPatience patience { 200, 200, 200 };

private:
    QTemporaryDir m_folder;
    VaultMount m_mount;
};

/** Sits in front of the program and answers one box after the other, each as soon as it is there. */
class User final
{
public:
    struct Step
    {
        QString text;                                       ///< The box's own words.
        std::function<void(Box&)> act;
        QString says = {};                                  ///< And something else that has to be in it by then.
    };

    /** Every box is saved there before it is answered. Empty: none. */
    inline static QString shots;

    explicit User(QList<Step> steps) : m_steps(std::move(steps))
    {
        m_clock.start();
        m_timer.callOnTimeout([this] { look(); });
        m_timer.start(20);
    }
    /** Every box has come, and in this order. */
    bool isDone() const { return m_steps.isEmpty(); }

    static Box* boxInFront()
    {
        if (auto* box = qobject_cast<Box*>(QApplication::activeModalWidget())) { return box; }
        for (QWidget* window : QApplication::topLevelWidgets()) { if (auto* box = qobject_cast<Box*>(window); box && box->isVisible()) { return box; } }
        return nullptr;
    }
    static bool says(const QWidget& window, const QString& text)
    {
        const QList<QLabel*> labels = window.findChildren<QLabel*>();
        return text.isEmpty() || std::ranges::any_of(labels, [&](const QLabel* one) { return one->isVisible() && one->text().contains(text); });
    }
    static std::function<void(Box&)> clicks(const QString& name)
    {
        return [name](Box& box)
        {
            for (QPushButton* button : box.buttons()) { if (button->text() == name) { button->click(); return; } }
            qFatal("No button \"%s\"", qPrintable(name));
        };
    }
    static std::function<void(Box&)> types(const QString& passphrase)
    {
        return [passphrase](Box& box)
        {
            for (QLineEdit* field : box.findChildren<QLineEdit*>()) { field->setText(passphrase); }
            box.accept();                                   // As the Enter key does.
        };
    }

private:
    void look()
    {
        Box* const box = boxInFront();
        if (!box) { return; }
        if (m_clock.elapsed() > 30000) { qWarning("Nobody has asked for this: %s", qPrintable(box->text())); box->done(0); return; }
        if (m_steps.isEmpty() || box->text() != m_steps.first().text || !says(*box, m_steps.first().says)) { return; }
        m_clock.start();
        if (!shots.isEmpty())
        {
            static const QRegularExpression other(u"[^A-Za-z0-9]+"_s);
            const QString hint = m_steps.first().says.left(20);
            box->grab().save(shots + u'/' + (box->text() + u' ' + hint).replace(other, u"-"_s).toLower() + u".png"_s);
        }
        // What it does may open the next box, and this has to go on meanwhile.
        QTimer::singleShot(0, box, [box, act = m_steps.takeFirst().act] { act(*box); });
    }

    QList<Step> m_steps;
    QElapsedTimer m_clock;
    QTimer m_timer;
};

double textScale = 1.0;
bool hasBus = false;                                        ///< One of our own. Nobody's real keyring is asked.

const QString Unlock = u"Unlock Comms Hub"_s;
const QString Closed = u"Comms Hub can't open your apps' data"_s;
const QString Afresh = u"Start afresh?"_s;
const QString NotIt = u"That is not the passphrase."_s;

struct Pages
{
    test::FakeWebViews views;
    QStringList opened;
    QStringList deleted;
    std::function<void(bool)> answerDeletion;
};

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
        ProfileVault& vault = computer.prepare();
        QVERIFY(!computer.turnOn());
        QCOMPARE(vault.state().stage, Stage::Ready);
        QCOMPARE(vault.state().inClear, InClear::Off);
        QCOMPARE(QDir(vault.rootOf(u"mail"_s)), QDir(computer.plain()));
        QVERIFY(!QFile::exists(computer.data() + u"/vault"_s)); // Or the next start would take it for a wish.

        // It worked, and before anything was encrypted both the key and its file have gone.
        QVERIFY(QFile::remove(computer.data() + u"/state"_s));
        QVERIFY(computer.turnOn());
        computer.stop();
        QVERIFY(QDir(computer.keys()).removeRecursively());
        put(computer.data() + u"/state"_s, "a file again");
        ProfileVault& next = computer.start();
        QCOMPARE(next.state().stage, Stage::Ready);
        QCOMPARE(next.state().inClear, InClear::NoKeyPlace);
        QCOMPARE(QDir(next.rootOf(u"mail"_s)), QDir(computer.plain()));
    }

    void aVersionThatMayGiveWayBeginsNothing()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        computer.signIn(u"mail"_s);
        ProfileVault& off = computer.start(true, true);
        QCOMPARE(off.state().stage, Stage::Ready);
        QCOMPARE(off.state().inClear, InClear::Off);
        off.turnOn();                                       // Nobody can press it, and it would do nothing.
        QTest::qWait(300);
        QVERIFY(!QFile::exists(computer.data() + u"/vault"_s));

        // Asked for in the version before, which was replaced at that very start.
        computer.prepare();
        QVERIFY(computer.turnOn());
        ProfileVault& first = computer.start(true, true);
        QCOMPARE(first.state().stage, Stage::Ready);
        QCOMPARE(first.state().inClear, InClear::NextTime);
        QCOMPARE(QDir(first.rootOf(u"mail"_s)), QDir(computer.plain()));
        first.takeOver({ u"mail"_s });
        QCOMPARE(contentOf(computer.plain(u"mail/data/Cookies"_s)), "signed in to mail");

        ProfileVault& next = computer.start();
        QSignalSpy ready(&next, &ProfileVault::ready);
        next.takeOver({});
        QTRY_COMPARE(ready.size(), 1);
        // What is encrypted stays that way, whichever version comes.
        ProfileVault& another = computer.start(true, true);
        QCOMPARE(another.state().inClear, InClear::No);
        QCOMPARE(contentOf(another.rootOf(u"mail"_s) + u"/mail/data/Cookies"_s), "signed in to mail");
    }

    /** Some are encrypted already, but the version before may be one that knows nothing of it. It has to find its own again. */
    void aVersionThatMayGiveWayTakesNothingOver()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        computer.signIn(u"mail"_s);
        ProfileVault& first = computer.start();
        QSignalSpy ready(&first, &ProfileVault::ready);
        first.takeOver({});
        QTRY_COMPARE(ready.size(), 1);

        put(computer.plain(u"mail/data/Cookies"_s), "only looked");
        computer.signIn(u"chat"_s);                         // Of that one nothing is encrypted yet.
        ProfileVault& onTrial = computer.start(true, true);
        QCOMPARE(onTrial.state().inClear, InClear::No);
        QCOMPARE(onTrial.state().waiting, QStringList());
        QCOMPARE(onTrial.state().leftInClear, QStringList { u"chat"_s });
        QCOMPARE(contentOf(onTrial.rootOf(u"mail"_s) + u"/mail/data/Cookies"_s), "signed in to mail");
        QCOMPARE(QDir(onTrial.rootOf(u"chat"_s)), QDir(computer.plain()));
        onTrial.takeOver({ u"chat"_s });
        onTrial.goOn();                                     // Not here: pages have them open by then.
        computer.stop();                                    // Waits for whatever is on its way.
        QCOMPARE(contentOf(computer.plain(u"mail/data/Cookies"_s)), "only looked");
        QCOMPARE(contentOf(computer.plain(u"chat/data/Cookies"_s)), "signed in to chat");

        ProfileVault& next = computer.start();
        QSignalSpy taken(&next, &ProfileVault::ready);
        QCOMPARE(next.state().waiting.size(), 2);
        next.takeOver({});
        QTRY_COMPARE(taken.size(), 2);
        QCOMPARE(contentOf(next.root() + u"/mail/data/Cookies"_s), "signed in to mail");
        QCOMPARE(contentOf(next.root() + u"/chat/data/Cookies"_s), "signed in to chat");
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

    void noticesWhenTheHelperStops()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        ProfileVault& vault = computer.start();
        put(vault.root() + u"/mail/data/Cookies"_s, "signed in");
        QSignalSpy stopped(&vault, &ProfileVault::stopped);
        QTest::qWait(100);
        QCOMPARE(stopped.size(), 0);
        QVERIFY(vault.isMounted() && !vault.hasStopped());
        QVERIFY(vault.helperProcess() > 0);
        QCOMPARE(::kill(pid_t(vault.helperProcess()), SIGKILL), 0);
        QTRY_COMPARE(stopped.size(), 1);
        QVERIFY(vault.hasStopped());
        QCOMPARE(contentOf(computer.start().root() + u"/mail/data/Cookies"_s), "signed in");
    }

    /** It was asked for the keys, and stopped just then. What it said later was taken for its end, and Comms Hub started again. */
    void goesOnWhenTheHelperAnswersLate()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        ProfileVault& vault = computer.start();
        put(vault.root() + u"/mail/data/Cookies"_s, "signed in");
        QSignalSpy stopped(&vault, &ProfileVault::stopped);
        const pid_t helper = pid_t(vault.helperProcess());
        QVERIFY(!vault.hasStopped());                       // The kernel knows the folder now, and need not ask the helper for it.
        QCOMPARE(::kill(helper, SIGSTOP), 0);
        const std::jthread goOn([helper](const std::stop_token& isOver)
        {
            for (int waited = 0; waited < 10000 && !isOver.stop_requested(); waited += 10) { QThread::msleep(10); }
            ::kill(helper, SIGCONT);
        });
        QVERIFY(!computer.turnOff());                       // Not without the keys.
        QCOMPARE(::kill(helper, SIGCONT), 0);
        QTest::qWait(500);
        QCOMPARE(stopped.size(), 0);
        QVERIFY(!vault.hasStopped());
        QCOMPARE(contentOf(vault.root() + u"/mail/data/Cookies"_s), "signed in");
        QVERIFY(computer.turnOff());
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

    void nobodyIsAskedForNothing()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        for (const auto& [isOn, hidden] : { std::pair(false, false), std::pair(false, true), std::pair(true, false), std::pair(true, true) })
        {
            Computer computer;
            computer.prepare();
            QCOMPARE(isOn && computer.turnOn(), isOn);
            VaultQuestion question(computer.prepare(), hidden);
            User user({});
            QVERIFY(question.open());
            QVERIFY(!User::boxInFront());
            QCOMPARE(question.isCalled(), !hidden);
        }
    }

    void opensWithThePassphrase()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        put(computer.start().root() + u"/mail/data/Cookies"_s, "signed in");
        computer.stop();
        QVERIFY(computer.setPassphrase(u"right"_s));
        {
            VaultQuestion question(computer.prepare(), false);
            User user({ { Unlock, User::types(u"wrong"_s) }, { Unlock, User::types(u"right "_s), NotIt }, { Unlock, User::types(u"right"_s), NotIt } });
            QVERIFY(question.open());
            QVERIFY(user.isDone());
            QCOMPARE(contentOf(computer.vault->root() + u"/mail/data/Cookies"_s), "signed in");
        }
        // Whoever closes the box ends the program, and nothing else.
        for (const auto& way : { User::clicks(u"Quit"_s), std::function<void(Box&)>([](Box& box) { box.close(); }) })
        {
            VaultQuestion question(computer.prepare(), false);
            User user({ { Unlock, User::types(u"wrong"_s) }, { Unlock, way, NotIt } });
            QVERIFY(!question.open());
            QVERIFY(user.isDone());
            QCOMPARE(computer.vault->helperProcess(), 0);
        }
        // Also while it is being tried.
        VaultQuestion question(computer.prepare(), false);
        User user({ { Unlock, User::types(u"right"_s) }, { Unlock, User::clicks(u"Quit"_s), u"Opening…"_s } });
        QVERIFY(!question.open());
        QCOMPARE(QStringList(computer.putAside()), QStringList());
    }

    /** At the login, with nobody in front of it yet. */
    void aHiddenStartWaitsForThePassphrase()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        put(computer.start().root() + u"/mail/data/Cookies"_s, "signed in");
        computer.stop();
        QVERIFY(computer.setPassphrase(u"right"_s));
        {
            VaultQuestion question(computer.prepare(), true, 60000);
            bool isTime = false;
            bool isEarly = false;
            QTimer::singleShot(1500, &question, [&] { isTime = true; question.call(); });
            User user({ { Unlock, [&](Box& box) { isEarly = !isTime; User::types(u"right"_s)(box); } } });
            QVERIFY(question.open());
            QVERIFY(user.isDone() && !isEarly);
            QVERIFY(question.isCalled());                   // Now the user is there, and wants to see the window.
        }
        {
            // It had been open, and would now wait there without a word.
            VaultQuestion question(computer.prepare(), true, 60000);
            question.setReason(words::folderHadStopped());
            User user({ { Unlock, User::types(u"right"_s), words::folderHadStopped() } });
            QVERIFY(question.open());
            QVERIFY(user.isDone());
        }
        // Without a tray nobody could find it.
        VaultQuestion question(computer.prepare(), true, 200);
        User user({ { Unlock, User::types(u"right"_s) } });
        QVERIFY(question.open());
        QVERIFY(user.isDone());
    }

    void whoeverHasForgottenItStartsAfresh()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        put(computer.start().root() + u"/mail/data/Cookies"_s, "signed in");
        computer.stop();
        QVERIFY(computer.setPassphrase(u"forgotten"_s));
        {
            VaultQuestion question(computer.prepare(), false);
            User user({ { Unlock, User::clicks(u"Forgotten?"_s) }, { Afresh, User::clicks(u"Cancel"_s), u"is not deleted"_s }, { Unlock, User::clicks(u"Quit"_s) } });
            QVERIFY(!question.open());
            QVERIFY(user.isDone());
            QCOMPARE(computer.putAside(), QStringList());
        }
        {
            VaultQuestion question(computer.prepare(), false);
            QString said;
            User user({ { Unlock, User::clicks(u"Forgotten?"_s) }, { Afresh, [&](Box& box) { said = box.detail(); User::clicks(u"Start afresh"_s)(box); } } });
            QVERIFY(question.open());
            QVERIFY(user.isDone());
            QVERIFY2(!said.contains("not encrypted"_L1), qPrintable(said));
            QCOMPARE(computer.vault->state().inClear, InClear::No); // For it goes on as it was.
            QVERIFY(QDir(computer.vault->root()).isEmpty());
            put(computer.vault->root() + u"/mail/data/Cookies"_s, "signed in again");
        }
        computer.stop();
        // It comes to mind again: everything is still there.
        const QStringList aside = computer.putAside();
        QCOMPARE(aside.size(), 1);
        QVERIFY(QDir().rename(computer.data() + u"/vault"_s, computer.data() + u"/second"_s));
        QVERIFY(QDir().rename(computer.data() + u'/' + aside.first(), computer.data() + u"/vault"_s));
        VaultQuestion question(computer.prepare(), false);
        User user({ { Unlock, User::types(u"forgotten"_s) } });
        QVERIFY(question.open());
        QCOMPARE(contentOf(computer.vault->root() + u"/mail/data/Cookies"_s), "signed in");
    }

    void aMissingKeyLeavesThreeWays()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        put(computer.start().root() + u"/mail/data/Cookies"_s, "signed in");
        computer.stop();
        const QString elsewhere = computer.data() + u"/elsewhere"_s;
        QVERIFY(QDir().rename(computer.keys(), elsewhere));
        {
            VaultQuestion question(computer.prepare(), false);
            User user({ { Closed, User::clicks(u"Try again"_s), u"If you have a backup of it"_s }, { Closed, User::clicks(u"Start afresh"_s) },
                        { Afresh, User::clicks(u"Cancel"_s) }, { Closed, User::clicks(u"Quit"_s) } });
            QVERIFY(!question.open());
            QVERIFY(user.isDone());
            QCOMPARE(computer.putAside(), QStringList());
        }
        {
            // The user puts it back, and need not even start the program again.
            VaultQuestion question(computer.prepare(), true);
            User user({ { Closed, [&](Box& box)
            {
                QDir(computer.keys()).removeRecursively();
                QVERIFY(QDir().rename(elsewhere, computer.keys().chopped(1)));
                User::clicks(u"Try again"_s)(box);
            } } });
            QVERIFY(question.open());
            QVERIFY(user.isDone());
            QCOMPARE(contentOf(computer.vault->root() + u"/mail/data/Cookies"_s), "signed in");
        }
        computer.stop();
        // A file that nobody can read any more, and a folder that nobody can move.
        for (const QString& name : { u"/vault/vault.json"_s, u"/vault/vault.good.json"_s }) { put(computer.data() + name, "{ \"ver"); }
        const QFile::Permissions usual = QFile::permissions(computer.data());
        VaultQuestion question(computer.prepare(), false);
        User user({ { Closed, [&](Box& box)
        {
            QVERIFY(QFile::setPermissions(computer.data(), QFile::ReadOwner | QFile::ExeOwner));
            User::clicks(u"Start afresh"_s)(box);
        } }, { Afresh, User::clicks(u"Start afresh"_s) }, { u"The encrypted data could not be moved"_s, User::clicks(u"Close"_s) },
                    { Closed, [&](Box& box)
        {
            QVERIFY(QFile::setPermissions(computer.data(), usual));
            User::clicks(u"Start afresh"_s)(box);
        } }, { Afresh, User::clicks(u"Start afresh"_s) } });
        QVERIFY(question.open());
        QVERIFY(user.isDone());
        QCOMPARE(computer.putAside().size(), 1);
        QVERIFY(QFile::exists(computer.data() + u'/' + computer.putAside().first() + u"/profiles"_s));
    }

    /** Started again while the one from before still writes. It takes its time, and the user is told why. */
    void waitsForTheOneFromBefore()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        ProfileVault& first = computer.start();
        put(first.root() + u"/mail/data/Cookies"_s, "signed in");
        QFile written(first.root() + u"/mail/data/Cookies"_s);
        QVERIFY(written.open(QIODevice::Append) && written.write(" and more") > 0);
        VaultMount mount;
        {
            ProfileVault second(computer.plain(), { computer.data() + u"/vault"_s, computer.keys(), computer.data() + u"/trial-"_s, computer.patience }, &mount);
            VaultQuestion question(second, false);
            User user({ { u"Another Comms Hub is still ending"_s, [&](Box&)
            {
                written.close();
                computer.vault.reset();
                QTimer::singleShot(0, qApp, [&] { computer.stop(); });
            } } });
            QVERIFY(question.open());
            QVERIFY(user.isDone());
            QCOMPARE(contentOf(second.root() + u"/mail/data/Cookies"_s), "signed in and more");
        }
        mount.end();
        QVERIFY(mount.waitForEnd(10000));
    }

    /** Whoever turns it on where it can't be done hears why, instead of a question. It is there as well once the message is gone. */
    void saysWhatIsMissing()
    {
        if (canMount()) { QSKIP("This system has everything."); }
        Computer computer;
        Pages pages;
        HubOptions options;
        options.dataFolder = computer.data();
        options.downloadFolder = computer.data();
        options.desktopIntegration = false;
        options.vault = &computer.prepare();
        HubApp app(std::move(options), std::make_unique<PageEngine>(pages));
        app.start();
        app.encryptSignIns(true);
        const QString message = app.mainWindow()->findChild<Messages*>()->text();
        QVERIFY(!message.isEmpty() && !User::boxInFront());
        QVERIFY(app.snapshot().protection.hindrance.size() > message.size()); // The title bar has room for a few words.
        QCOMPARE(app.snapshot().protection.state, DiskProtection::State::Off);
        QVERIFY(words::protection(app.snapshot().protection).endsWith(app.snapshot().protection.hindrance));
        QVERIFY(!QFile::exists(computer.data() + u"/vault"_s));
    }

#ifdef COMMSHUB_DBUS
    /** Whoever has not asked for it has nothing to do with a keyring, and whoever does not want it any more leaves nothing in one. */
    void asksNoKeyringWhileItIsOff()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        if (!hasBus) { QSKIP("needs the dbus-daemon program"); }
        PretendKeyring keyring;
        Computer computer;
        computer.patience = {};
        computer.signIn(u"mail"_s);
        for (int time = 0; time < 2; ++time)
        {
            {
                keyring.calls.clear();
                Pages pages;
                HubOptions options;
                options.dataFolder = computer.data();
                options.downloadFolder = computer.data();
                options.desktopIntegration = false;
                options.vault = &computer.prepare();
                QVERIFY(!options.vault->isThere());
                HubApp app(std::move(options), std::make_unique<PageEngine>(pages));
                app.start();
                QTest::qWait(500);
                QCOMPARE(keyring.calls, QStringList());
                QCOMPARE(computer.vault->helperProcess(), 0);
                QVERIFY(!QFile::exists(computer.data() + u"/vault"_s) && QDir(computer.keys()).isEmpty());
            }
            for (int start = 0; start < 2; ++start)
            {
                computer.start();
                computer.vault->takeOver({});
                QTRY_VERIFY(computer.vault->state().waiting.isEmpty());
                QTRY_COMPARE(computer.vault->state().key.place, Computer::keyAfter(start));
                QCOMPARE(keyring.items.size(), 1);
                computer.stop();
                keyring.restart();
            }
            QCOMPARE(computer.start().state().key.place, KeyPlace::GnomeKeyring);
            QVERIFY(computer.turnOff());
            computer.start();
            QVERIFY(computer.vault->state().hasLeft && computer.vault->state().inClear == InClear::Off);
            QTRY_VERIFY(!QFile::exists(computer.data() + u"/vault"_s));
            QCOMPARE(keyring.items.size(), 0);
            QCOMPARE(contentOf(computer.plain(u"mail/data/Cookies"_s)), "signed in to mail");
        }
    }

    /** Somebody has reset it while the program runs, or it is locked by the next start: turned off, no sign-in depends on it any more. */
    void turnsOffWithoutTheKeyring()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        if (!hasBus) { QSKIP("needs the dbus-daemon program"); }
        for (const bool isReset : { true, false })
        {
            PretendKeyring keyring;
            Computer computer;
            computer.patience = {};
            computer.signIn(u"mail"_s);
            for (int start = 0; start < 2; ++start)
            {
                computer.start();
                computer.vault->takeOver({});
                QTRY_VERIFY(computer.vault->state().waiting.isEmpty());
                QTRY_COMPARE(computer.vault->state().key.place, Computer::keyAfter(start));
                QCOMPARE(keyring.items.size(), 1);
                computer.stop();
                keyring.restart();
            }
            QCOMPARE(computer.start().state().key.place, KeyPlace::GnomeKeyring);
            if (isReset) { keyring.items.clear(); }
            QVERIFY(computer.turnOff());
            if (!isReset) { keyring.collections[u"login"_s] = true; }
            computer.start();
            QVERIFY(computer.vault->state().hasLeft && computer.vault->state().inClear == InClear::Off);
            QCOMPARE(keyring.questions, 0);
            QCOMPARE(contentOf(computer.plain(u"mail/data/Cookies"_s)), "signed in to mail");
            if (isReset) { QTRY_VERIFY(!QFile::exists(computer.data() + u"/vault"_s)); }
            QTRY_VERIFY(QDir(computer.data()).entryList({ u"trial-*"_s }).isEmpty() && QDir(computer.keys()).isEmpty());
        }
    }

    void saysThatItWaitsForTheKeyring()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        if (!hasBus) { QSKIP("needs the dbus-daemon program"); }
        PretendKeyring keyring;
        Computer computer;
        computer.patience = {};
        for (int start = 0; start < 2; ++start)
        {
            put(computer.start().root() + u"/mail/data/Cookies"_s, "signed in");
            QTRY_COMPARE(computer.vault->state().key.place, Computer::keyAfter(start));
            computer.stop();
            keyring.restart();
        }
        QCOMPARE(computer.start().state().key.place, KeyPlace::GnomeKeyring);
        computer.stop();

        // The desktop asks. There is no box of ours before its window, unless somebody wants to know what is going on.
        keyring.collections[u"login"_s] = true;
        const int questions = keyring.questions;
        {
            VaultQuestion question(computer.prepare(), false);
            bool isTime = false;
            bool isInTheWay = false;
            QTimer::singleShot(4500, &question, [&] { isTime = keyring.questions > questions; question.call(); });
            User user({ { u"Waiting for your keyring"_s, [&](Box& box) { isInTheWay = !isTime; User::clicks(u"Quit"_s)(box); },
                          u"Your desktop asks for its password."_s } });
            QVERIFY(!question.open());
            QVERIFY(user.isDone() && !isInTheWay);
        }
        // Refused, and then the user has thought better of it.
        keyring.user = PretendKeyring::User::Refuses;
        {
            VaultQuestion question(computer.prepare(), false);
            User user({ { Closed, [&](Box& box) { keyring.user = PretendKeyring::User::Opens; User::clicks(u"Try again"_s)(box); }, u"still locked"_s } });
            QVERIFY(question.open());
            QVERIFY(user.isDone());
            QCOMPARE(contentOf(computer.vault->root() + u"/mail/data/Cookies"_s), "signed in");
        }
        // It does not answer.
        keyring.silentAt = u"*"_s;
        keyring.restart();
        VaultQuestion question(computer.prepare(), false);
        User user({ { u"Waiting for your keyring"_s, User::clicks(u"Quit"_s), u"it has not answered yet"_s } });
        QVERIFY(!question.open());
        QVERIFY(user.isDone());
    }
#endif

    /** COMMSHUB_SHOTS names a folder for them. */
    void pictures_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("scale");
        QTest::newRow("type-dark") << u"type"_s << true << 1.0;
        QTest::newRow("type-light-200") << u"type"_s << false << 2.0;
        QTest::newRow("soft-dark-150") << u"soft"_s << true << 1.5;
        QTest::newRow("soft-light") << u"soft"_s << false << 1.0;
    }
    void pictures()
    {
        if (!canMount() || qEnvironmentVariableIsEmpty("COMMSHUB_SHOTS")) { QSKIP("COMMSHUB_SHOTS is not set."); }
        QFETCH(QString, theme);
        QFETCH(bool, dark);
        QFETCH(double, scale);
        const auto over = qScopeGuard([] { textScale = 1.0; User::shots.clear(); ThemeHost::instance().apply({}); });
        textScale = scale;
        Settings look;
        look.theme = theme;
        look.appearance = dark ? Appearance::Dark : Appearance::Light;
        ThemeHost::instance().apply(look);
        User::shots = qEnvironmentVariable("COMMSHUB_SHOTS") + u'/' + QString::fromLatin1(QTest::currentDataTag());
        QVERIFY(QDir().mkpath(User::shots));
        opensWithThePassphrase();
        whoeverHasForgottenItStartsAfresh();
        aMissingKeyLeavesThreeWays();
        waitsForTheOneFromBefore();
#ifdef COMMSHUB_DBUS
        saysThatItWaitsForTheKeyring();
#endif
    }

    /** What the running program says and asks. */
    void theSettingsKnowAndChangeIt()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        {
            ConfigStore store(computer.data(), {});
            store.load();
            store.update([](HubConfig& config) { config.settings.activeServiceId = u"teams"_s; for (Service& one : config.services) { one.enabled = one.id == u"teams"_s || one.id == u"slack"_s; } });
            store.flush();
        }
        const QByteArray large(12000000, 'x');
        for (const QString& id : { u"teams"_s, u"slack"_s })
        {
            computer.signIn(profileFolderOf(id));
            put(computer.plain(profileFolderOf(id) + u"/data/large"_s), large);
        }
        ProfileVault& vault = computer.start();
        Pages pages;
        HubOptions options;
        options.dataFolder = computer.data();
        options.downloadFolder = computer.data();
        options.desktopIntegration = false;
        options.vault = &vault;
        options.vaultHadStopped = true;
        HubApp app(std::move(options), std::make_unique<PageEngine>(pages));
        app.start();
        MainWindow* const window = app.mainWindow();
        using Protection = DiskProtection;
        QCOMPARE(app.snapshot().protection.state, Protection::State::Encrypted);
        QCOMPARE(app.snapshot().protection.key, Protection::Key::File);
        QCOMPARE(app.snapshot().protection.waiting, (QStringList { u"Slack"_s, u"Teams"_s }));
        const auto message = [&] { return window->findChild<Messages*>()->text(); };
        QCOMPARE(message(), words::folderHadStoppedBriefly());
        QTRY_VERIFY(User::says(*window, words::encrypting(u"Teams"_s))); // On the page, in place of the app.
        QTRY_VERIFY(app.snapshot().protection.waiting.isEmpty());
        QVERIFY(app.snapshot().protection.hasTraces);
        QTRY_VERIFY(!User::says(*window, words::encrypting(u"Teams"_s)));

        const auto box = [] { return qobject_cast<PassphraseBox*>(User::boxInFront()); };
        const auto fill = [&](const QStringList& texts)
        {
            QTRY_VERIFY(box());
            const QList<QLineEdit*> fields = box()->findChildren<QLineEdit*>();
            QCOMPARE(fields.size(), texts.size());
            for (qsizetype i = 0; i < fields.size(); ++i) { fields.at(i)->setText(texts.at(i)); }
            box()->accept();
        };
        const auto place = [&] { return vault.state().key.place; };
        app.askForPassphrase(PassphraseStep::Set);
        QTRY_VERIFY(box());
        User::clicks(u"Cancel"_s)(*box());
        QTRY_VERIFY(!box());
        QCOMPARE(place(), KeyPlace::KeyFile);

        app.askForPassphrase(PassphraseStep::Set);
        app.askForPassphrase(PassphraseStep::Set);          // Clicked twice.
        fill({ u"first one"_s, u"first one"_s });
        QVERIFY(app.snapshot().protection.isChanging);
        QCOMPARE(app.snapshot().protection.doing, DiskProtection::Doing::ChangesPassphrase);
        app.askForPassphrase(PassphraseStep::Set);
        QTRY_VERIFY(!box());
        QCOMPARE(place(), KeyPlace::Passphrase);
        QCOMPARE(app.snapshot().protection.key, Protection::Key::Passphrase);
        QVERIFY(!app.snapshot().protection.isChanging);
        window->findChild<Messages*>()->dismiss();          // The one from the start.
        QTRY_COMPARE(message(), words::keyChanged(PassphraseStep::Set));

        app.askForPassphrase(PassphraseStep::Change);
        fill({ u"not that"_s, u"second one"_s, u"second one"_s });
        QTRY_VERIFY(User::says(*box(), u"That is not the old passphrase."_s));
        fill({ u"first one"_s, u"second one"_s, u"second one"_s });
        QTRY_VERIFY(!box());
        put(vault.root() + u"/mail/data/Cookies"_s, "signed in"); // The mount is the same all the time.

        // The disk takes nothing more: everything is as it was.
        const QString folder = computer.data() + u"/vault"_s;
        QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner));
        app.askForPassphrase(PassphraseStep::Remove);
        fill({ u"second one"_s });
        QTRY_VERIFY(User::says(*box(), u"Everything is as it was."_s));
        QCOMPARE(place(), KeyPlace::Passphrase);
        QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        fill({ u"second one"_s });
        QTRY_VERIFY(!box());
        QCOMPARE(place(), KeyPlace::KeyFile);
        QCOMPARE(contentOf(vault.root() + u"/mail/data/Cookies"_s), "signed in");

        // The window that the box belongs to goes, for example to the dock. There is no second box before the first one is answered.
        app.askForPassphrase(PassphraseStep::Set);
        fill({ u"third one"_s, u"third one"_s });
        delete box();
        app.askForPassphrase(PassphraseStep::Set);
        QVERIFY(!box());
        QTRY_COMPARE(place(), KeyPlace::Passphrase);
        QTRY_COMPARE(message(), words::keyChanged(PassphraseStep::Set));
    }

    /** The program ends while it is being written, for example with the computer. */
    void endsWhileThePassphraseChanges()
    {
        if (!canMount()) { QSKIP("This system has no fuse3."); }
        Computer computer;
        for (int waitMs : { 0, 50, 150, 400, 1000 })
        {
            ProfileVault& vault = computer.start();
            QCOMPARE(vault.state().stage, Stage::Ready);
            put(vault.root() + u"/mail/data/Cookies"_s, "signed in");
            vault.usePassphrase(secretFrom(u"a passphrase"_s));
            QTest::qWait(waitMs);
            computer.stop();
            ProfileVault& next = computer.start();
            if (next.state().stage == Stage::NeedsPassphrase)
            {
                computer.stop();
                QVERIFY(computer.setPassphrase({}, u"a passphrase"_s));
                computer.start();
            }
            QCOMPARE(computer.vault->state().stage, Stage::Ready);
            QCOMPARE(contentOf(computer.vault->root() + u"/mail/data/Cookies"_s), "signed in");
        }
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
        QVERIFY(vault.obstacle().problem != VaultMount::Problem::None); // So nobody is asked whether he wants it.
        // Nothing is encrypted, so whoever has changed his mind need not start the program again.
        QVERIFY(!computer.turnOff());
        QCOMPARE(vault.state().inClear, InClear::Off);
        QTRY_VERIFY(!QFile::exists(computer.data() + u"/vault"_s));
        QVERIFY(QDir(computer.keys()).isEmpty());
        // Not even with a key, once something is encrypted: a new sign-in would make a second truth.
        put(computer.stored(u"mail/data/Cookies"_s), "encrypted");
        ProfileVault& next = computer.start();
        QCOMPARE(next.state().stage, Stage::NoMount);
        QVERIFY(!next.problem().isEmpty());
        {
            VaultQuestion question(computer.prepare(), true);
            User user({ { Closed, User::clicks(u"Try again"_s) }, { Closed, User::clicks(u"Quit"_s) } });
            QVERIFY(!question.open());
            QVERIFY(user.isDone());
        }
        // But whoever can't change the system has a way into the program all the same.
        ProfileVault& last = computer.prepare();
        VaultQuestion question(last, true);
        User user({ { Closed, User::clicks(u"Start afresh"_s), u"Nothing is lost"_s }, { Afresh, User::clicks(u"Start afresh"_s), u"From then on your sign-ins are not encrypted."_s } });
        QVERIFY(question.open());
        QVERIFY(user.isDone());
        QCOMPARE(last.state().stage, Stage::Ready);
        QCOMPARE(last.state().inClear, InClear::Off);
        const QStringList aside = QDir(computer.data()).entryList({ u"vault-aside-*"_s }, QDir::Dirs);
        QCOMPARE(aside.size(), 1);
        QCOMPARE(contentOf(computer.data() + u'/' + aside.first() + u"/profiles/mail/data/Cookies"_s), "encrypted");
    }
};

int main(int argc, char** argv)
{
    // No keyring: the key goes to a file. The bus knows of no program that it could start for one.
    const QTemporaryDir runtime;                            // An empty folder stays there after each mount.
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nowhere");
#ifdef COMMSHUB_DBUS
    QFile rules(runtime.filePath(u"bus.conf"_s));
    if (rules.open(QIODevice::WriteOnly))
    {
        rules.write("<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><policy context=\"default\"><allow send_destination=\"*\"/>"
                    "<allow receive_sender=\"*\"/><allow own=\"*\"/></policy></busconfig>");
        rules.close();
    }
    QProcess bus;
    startHelper(bus, u"dbus-daemon"_s, { u"--config-file="_s + rules.fileName(), u"--nofork"_s, u"--print-address"_s });
    hasBus = bus.waitForReadyRead(5000);
    if (hasBus) { qputenv("DBUS_SESSION_BUS_ADDRESS", bus.readLine().trimmed()); }
    const auto over = qScopeGuard([&bus] { bus.kill(); bus.waitForFinished(5000); });
#endif
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
    QApplication application(argc, argv);
    ThemeHost theme([] { return textScale; });
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()));
    TestAppVault tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_app_vault.moc"
