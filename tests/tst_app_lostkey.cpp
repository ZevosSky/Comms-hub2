/**
 * @file tst_app_lostkey.cpp
 * @brief What is encrypted can't be opened any more. Nobody may be kept out of the program for good, and nothing may be deleted.
 *        And on Windows: a version that may have to give way to the one before encrypts nothing, and the settings say what is not encrypted.
 *
 * On both systems, and on Windows with the real protection for the account. More for Linux is in tst_app_vault.
 */
#include "FakeWebView.h"
#include "app/HubApp.h"
#include "app/ProfileVault.h"
#include "app/VaultQuestion.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "engine/Engine.h"
#include "ui/ThemeHost.h"
#include "vault/VaultKeeper.h"
#include "vault/VaultMount.h"

#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <chrono>
#include <functional>
#include <memory>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

using Stage = VaultState::Stage;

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

void open(ProfileVault& vault)
{
    QEventLoop loop;
    QObject::connect(&vault, &ProfileVault::opened, &loop, &QEventLoop::quit);
    vault.open();
    loop.exec();
}

/** Opens it as the program does, and presses these buttons, one in each box. What the boxes said, or nothing if it came differently. */
QStringList answer(ProfileVault& vault, QStringList presses, bool& goesOn, const std::function<void(const QString& text)>& before = {})
{
    QStringList said;
    QTimer person;
    QObject::connect(&person, &QTimer::timeout, &person, [&]
    {
        auto* const box = qobject_cast<Box*>(QApplication::activeModalWidget());
        if (!box) { return; }
        said.append(box->text() + u'|' + box->detail());
        if (before) { before(box->text()); }
        const QString next = presses.isEmpty() ? QString() : presses.takeFirst();
        for (QPushButton* const button : box->buttons()) { if (button->text() == next) { button->click(); return; } }
        presses.append(u"not found: "_s + next);
        box->reject();
    });
    person.start(20);
    goesOn = VaultQuestion(vault, false).open();
    return presses.isEmpty() ? said : QStringList();
}

#ifdef Q_OS_WIN
/** As the user does it in the settings. */
bool turnOn(ProfileVault& vault)
{
    QEventLoop loop;
    bool isDone = false;
    QObject::connect(&vault, &ProfileVault::turnedOn, &loop, [&](bool done) { isDone = done; loop.quit(); });
    vault.turnOn();
    loop.exec();
    return isDone;
}

class PageEngine final : public Engine
{
public:
    QString description() const override { return u"Test engine"_s; }
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate&) override { return std::make_unique<test::FakeWebView>(m_views, service); }
    void releaseProfile(const QString&) override {}
    void deleteProfileData(const QString&, std::function<void(bool)> done) override { done(true); }
    QList<qint64> sharedProcessIds() const override { return {}; }

private:
    test::FakeWebViews m_views;
};
#endif

} // namespace

class TestAppLostKey : public QObject
{
    Q_OBJECT

private:
    QString data(const QString& path = {}) const { return m_folder->path() + u'/' + path; }
    QString encrypted(const QString& folder = u"vault"_s) const
    {
#ifdef Q_OS_WIN
        return data(folder + u"/app-mail.sealed"_s);
#else
        return data(folder + u"/profiles/mail/data/Cookies"_s);
#endif
    }
    QStringList folders() const { return QDir(data()).entryList({ u"vault*"_s }, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name); }
    std::unique_ptr<ProfileVault> vaultIn(const QString& folder = u"vault"_s)
    {
        VaultPlaces places = VaultPlaces::standard(m_folder->path());
        places.folder = data(folder);
        places.patience = { 200, 200, 200 };
#ifdef Q_OS_LINUX
        places.keyFile = data(u"state/"_s);
        places.trialKeyFile = data(u"trial-"_s);
        return std::make_unique<ProfileVault>(data(u"profiles"_s), places, &m_mount);
#else
        return std::make_unique<ProfileVault>(data(u"profiles"_s), places, nullptr);
#endif
    }

    std::unique_ptr<QTemporaryDir> m_folder;
#ifdef Q_OS_LINUX
    VaultMount m_mount;
#endif

private slots:
    void init() { m_folder = std::make_unique<QTemporaryDir>(); }
#ifdef Q_OS_LINUX
    void cleanup()
    {
        m_mount.end();
        QVERIFY(m_mount.waitForEnd(10000));
    }
#endif

    void thereIsAlwaysAWayOn()
    {
        put(encrypted(), "encrypted");                      // And neither copy of vault.json is there.
        const auto vault = vaultIn();
        open(*vault);
        QVERIFY(vault->state().stage == Stage::Damaged || vault->state().stage == Stage::NoMount); // On Linux as there is fuse3 or not.

        bool goesOn = true;
        QStringList said = answer(*vault, { u"Quit"_s }, goesOn);
        QVERIFY(said.size() == 1 && said.first().endsWith(vault->problem()) && !goesOn);
        said = answer(*vault, { u"Start afresh"_s, u"Cancel"_s, u"Try again"_s, u"Quit"_s }, goesOn);
        QVERIFY(said.size() == 4 && !goesOn);
        QCOMPARE(said.last(), said.first());
        QCOMPARE(folders(), QStringList { u"vault"_s });
        said = answer(*vault, { u"Start afresh"_s, u"Start afresh"_s }, goesOn);
        QVERIFY(said.size() == 2 && goesOn);
        const QString aside = folders().last();
        QVERIFY(aside.startsWith("vault-aside-2"_L1) && said.last().contains(aside));
        QCOMPARE(contentOf(encrypted(aside)), "encrypted");
        QVERIFY(!QFile::exists(encrypted()));
        QCOMPARE(vault->state().stage, Stage::Ready);
        QVERIFY(vault->problem().isEmpty());
    }

    void whatCanNotBeMovedIsSaid()
    {
        put(encrypted(), "encrypted");
        const auto vault = vaultIn();
        bool goesOn = true;
        const QStringList said = answer(*vault, { u"Start afresh"_s, u"Start afresh"_s, u"Close"_s, u"Quit"_s }, goesOn, [this](const QString& text)
        {
            if (text == "Start afresh?"_L1) { QDir().rename(data(u"vault"_s), data(u"elsewhere"_s)); }
        });
        QVERIFY(said.size() == 4 && said.at(2).startsWith("The encrypted data could not be moved"_L1) && !goesOn);
    }

    /** As after a new password by an administrator, and on another PC. */
    void windowsDoesNotGiveTheKey()
    {
#ifdef Q_OS_WIN
        const QString awake = data(u"profiles/EBWebView/WV2Profile_app-chat/Network/Cookies"_s);
        QVERIFY(turnOn(*vaultIn()));
        const auto vault = vaultIn();
        open(*vault);
        QCOMPARE(vault->state().stage, Stage::Ready);
        QCOMPARE(vault->state().inClear, VaultState::InClear::WhileAwake);
        put(awake, "signed in");
        put(encrypted(), "encrypted");
        for (const QString& name : { u"vault/vault.json"_s, u"vault/vault.good.json"_s })
        {
            QJsonObject file = QJsonDocument::fromJson(contentOf(data(name))).object();
            QJsonObject unlock = file.value("unlock"_L1).toObject();
            QByteArray guarded = QByteArray::fromBase64(unlock.value("protected"_L1).toString().toLatin1());
            QVERIFY(guarded.size() > 100);
            guarded[guarded.size() - 30] = char(guarded[guarded.size() - 30] ^ 1);
            unlock.insert("protected"_L1, QString::fromLatin1(guarded.toBase64()));
            file.insert("unlock"_L1, unlock);
            put(data(name), QJsonDocument(file).toJson());
        }
        const auto next = vaultIn();
        open(*next);
        QCOMPARE(next->state().stage, Stage::NoKey);
        QCOMPARE(next->state().key.place, KeyPlace::Windows);
        bool goesOn = false;
        const QStringList said = answer(*next, { u"Start afresh"_s, u"Start afresh"_s }, goesOn);
        QVERIFY(goesOn && said.size() == 2);
        QVERIFY2(said.first().contains("Windows no longer opens it"_L1), qPrintable(said.first()));
        QCOMPARE(next->state().stage, Stage::Ready);
        QCOMPARE(next->state().inClear, VaultState::InClear::WhileAwake);
        QCOMPARE(contentOf(awake), "signed in");            // That app needs no key.
        QCOMPARE(folders().size(), 2);
        QCOMPARE(contentOf(encrypted(folders().last())), "encrypted");
#else
        QSKIP("Only there. For Linux see tst_app_vault.");
#endif
    }

    void aVersionThatMayGiveWayEncryptsNothingOnWindows()
    {
#ifdef Q_OS_WIN
        const QString mail = data(u"profiles/EBWebView/WV2Profile_app-mail/Network/Cookies"_s);
        const auto start = [this](bool isOnTrial)
        {
            auto vault = vaultIn();
            if (isOnTrial) { vault->leaveForNextTime(); }
            open(*vault);
            return vault;
        };
        const auto quit = [](ProfileVault& vault) { vault.end(std::chrono::seconds(20)); };
        put(mail, "signed in");
        {
            const auto off = start(true);
            QCOMPARE(off->state().inClear, VaultState::InClear::Off);
            off->turnOn();                                  // Nobody can press it, and it would do nothing.
            QVERIFY(!off->store() && !QFile::exists(data(u"vault"_s)));
        }
        QVERIFY(turnOn(*vaultIn()));
        {
            const auto first = start(true);
            QCOMPARE(first->state().stage, Stage::Ready);
            QCOMPARE(first->state().inClear, VaultState::InClear::NextTime);
            QVERIFY(first->store());
            first->goOn();                                  // It has no key, so not before the next start.
            quit(*first);
            QCOMPARE(contentOf(mail), "signed in");
        }
        quit(*start(false));
        QVERIFY(QFile::exists(encrypted()) && !QFile::exists(mail));

        // Now something is encrypted, and the next version comes. It opens that, and leaves it open.
        const auto getBack = [](ProfileVault& vault)
        {
            QEventLoop loop;
            auto outcome = StoreResult::Outcome::Failed;
            vault.store()->run(ProfileStore::Task::GetBack, u"app-mail"_s, [&](const StoreResult& result) { outcome = result.outcome; loop.quit(); });
            loop.exec();
            return outcome;
        };
        {
            const auto onTrial = start(true);
            QCOMPARE(onTrial->state().inClear, VaultState::InClear::WhileAwake);
            QCOMPARE(getBack(*onTrial), StoreResult::Outcome::Done);
            quit(*onTrial);
            QCOMPARE(contentOf(mail), "signed in");
        }
        const auto stays = start(true);
        stays->goOn();
        quit(*stays);
        QVERIFY(QFile::exists(encrypted()) && !QFile::exists(mail));
#else
        QSKIP("Only there. For Linux see tst_app_vault.");
#endif
    }

    void theSettingsKnowWhatIsNotEncryptedOnWindows()
    {
#ifdef Q_OS_WIN
        const auto cookies = [this](const QString& name) { return data(u"profiles/EBWebView/WV2Profile_%1/Network/Cookies"_s.arg(name)); };
        const auto vault = vaultIn();
        QVERIFY(turnOn(*vault));
        HubOptions options;
        options.dataFolder = m_folder->path();
        options.downloadFolder = m_folder->path();
        options.desktopIntegration = false;
        options.vault = vault.get();
        HubApp app(std::move(options), std::make_unique<PageEngine>());
        app.start();
        const auto now = [&app] { return app.snapshot().protection; };
        QCOMPARE(now().state, DiskProtection::State::WhileAsleep);
        QCOMPARE(now().key, DiskProtection::Key::Account);
        QVERIFY(now().left.isEmpty() && now().atQuit.isEmpty() && now().unreadable.isEmpty());

        put(cookies(u"app-slack"_s), "signed in");
        put(data(u"vault/app-slack.slow"_s), "2400");
        put(cookies(u"app-discord"_s), "signed in");
        vault->store()->found(u"app-discord"_s, u"C:\\somewhere\\Profile 7"_s); // Edge has it in another folder than we think.
        put(data(u"vault/app-teams.sealed"_s), "damaged");
        vault->store()->run(ProfileStore::Task::PutAway, u"app-slack"_s, [](const StoreResult&) {});
        vault->store()->run(ProfileStore::Task::PutAway, u"app-discord"_s, [](const StoreResult&) {});
        vault->store()->run(ProfileStore::Task::GetBack, u"app-teams"_s, [](const StoreResult&) {});
        QTRY_COMPARE(now().atQuit, QStringList { u"Slack"_s });
        QTRY_COMPARE(now().elsewhere, QStringList { u"Discord"_s });
        QTRY_COMPARE(now().unreadable, QStringList { u"Teams"_s });
        QVERIFY(now().left.isEmpty() && now().neededBytes == 0);
        vault->store()->run(ProfileStore::Task::Forget, u"app-teams"_s, [](const StoreResult&) {});
        QTRY_VERIFY(now().unreadable.isEmpty());

        // Between two checks there is no time to encrypt it, nor those that share its sign-in.
        const auto check = [&app](bool on)
        {
            app.config().update([on](HubConfig& config) { for (Service& service : config.services) { if (service.id == "gmail"_L1) { service.shortChecks = on; } } });
        };
        check(true);
        QCOMPARE(now().atQuit, (QStringList { u"Gmail"_s, u"Calendar"_s, u"Tasks"_s, u"Slack"_s }));
        app.setServiceEnabled(u"gmail"_s, false);
        QTRY_COMPARE(now().atQuit, QStringList { u"Slack"_s });
#else
        QSKIP("Only there. For Linux see tst_app_vault.");
#endif
    }
};

int main(int argc, char** argv)
{
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nowhere"); // No keyring: the key goes to a file.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
    QApplication application(argc, argv);
    ThemeHost theme;
    const QTemporaryDir runtime;                            // An empty folder stays there after each mount.
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()));
    TestAppLostKey tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_app_lostkey.moc"
