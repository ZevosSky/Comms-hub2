/**
 * @file tst_core_catalog.cpp
 * @brief The table of ready-made apps: what is in it, and that an address finds its row and nothing else does.
 */
#include "core/Badges.h"
#include "core/Catalog.h"
#include "core/ConfigStore.h"
#include "core/UrlPolicy.h"

#include <QFile>
#include <QSet>
#include <QTest>

#include <algorithm>
#include <functional>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

/** An app somebody added, called like any other. */
Service own(const QString& address, const QString& id = u"app-1"_s)
{
    Service service;
    service.id = id;
    service.name = u"Mail"_s;
    service.url = QUrl(address);
    service.icon = u"builtin:globe"_s;
    return service;
}

QString keyFor(const QString& address)
{
    const catalog::App* app = catalog::forAddress(QUrl(address));
    return app ? QString(app->key) : u"none"_s;
}

} // namespace

class CoreCatalogTest : public QObject
{
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }

    void keysAndHostsAreUnique()
    {
        QSet<QString> keys;
        QSet<QString> places;
        for (const catalog::App& app : catalog::all())
        {
            QVERIFY2(!keys.contains(app.key), app.key.data());
            keys.insert(app.key);
            QVERIFY(!app.name.isEmpty() && !app.at.empty());
            for (const catalog::Place& place : app.at)
            {
                QCOMPARE(QString(place.host), QString(place.host).toLower());
                QVERIFY2(!places.contains(place.host), place.host.data());
                places.insert(place.host);
            }
        }
    }

    void everyAddressFindsItsRow()
    {
        for (const catalog::App& app : catalog::all())
        {
            const url::NormalizedAddress typed = url::normalizeServiceAddress(app.address.toString());
            QCOMPARE(typed.url, app.address);               // What is saved is what is in the table.
            QVERIFY(!typed.insecure);
            QCOMPARE(catalog::forAddress(app.address), &app);
            QCOMPARE(catalog::byKey(QString(app.key)), &app);
            QVERIFY(!catalog::isAt(app.address, app.signIn));
        }
        QCOMPARE(catalog::byKey(u"nobody"), nullptr);
        QCOMPARE(catalog::byKey({}), nullptr);
    }

    void originsAreBare()
    {
        for (const catalog::App& app : catalog::all())
        {
            for (const auto& list : { app.sisters, app.windows })
            {
                for (const QLatin1StringView origin : list)
                {
                    QCOMPARE(url::originOf(QUrl(QString(origin))), QString(origin));
                    QVERIFY(origin.startsWith("https://"_L1));
                }
            }
            for (const QStringView word : app.words) { QCOMPARE(word.toString(), word.toString().trimmed().toLower()); QVERIFY(!word.contains(u'.')); }
        }
    }

    /** Each belongs to one provider, and what it leads to is that provider's page. */
    void mailboxesLeadHome()
    {
        QStringList domains;
        for (const catalog::App& app : catalog::all())
        {
            for (const catalog::Mailbox& mailbox : app.mailboxes)
            {
                QVERIFY2(app.offered && mailbox.domain.contains(u'.') && !domains.contains(mailbox.domain), mailbox.domain.data());
                QCOMPARE(QUrl("https://"_L1 + mailbox.domain).host(QUrl::FullyEncoded), QString(mailbox.domain));
                QVERIFY(mailbox.front.isEmpty() || catalog::forAddress(QUrl(QString(mailbox.front))) == &app);
                domains.append(mailbox.domain);
            }
        }
        QVERIFY(!domains.contains(u"yahoo.co.jp"_s));       // Another company's.
    }

    /** Beside each of these there are other things on the same site. */
    void theNewOnesOwnOnlyWhatTheyName()
    {
        for (const catalog::App& app : catalog::all())
        {
            QCOMPARE(app.onlyNamed, app.offered && !catalog::isChoice(app));
        }
    }

    void everyKeyHasAPicture()
    {
        for (const catalog::App& app : catalog::all()) { QVERIFY2(QFile::exists(u":/icons/%1.svg"_s.arg(app.key)), app.key.data()); }
        QCOMPARE(iconLibrary().size(), 8);                  // No new name reaches the settings file: older versions would drop it.
    }

    void theListIsInOrder()
    {
        QStringList offered;
        for (const catalog::App& app : catalog::all()) { if (app.offered) { offered.append(app.name); } }
        QCOMPARE(offered, (QStringList { u"Gmail"_s, u"Outlook"_s, u"Outlook for work"_s, u"Yahoo Mail"_s, u"iCloud Mail"_s, u"Proton Mail"_s,
                                         u"AOL Mail"_s, u"GMX"_s, u"WEB.DE"_s, u"Fastmail"_s, u"Google Messages"_s }));
    }

    /** The program's own apps have a row, whatever address the user has given them. */
    void theBuiltInAppsHaveTheirs()
    {
        for (const Service& service : builtInServices())
        {
            const catalog::App* app = catalog::rowOf(service);
            QVERIFY2(app, qPrintable(service.id));
            QCOMPARE(QString(app->key), service.id);
            QCOMPARE(app->name, service.name);
            QCOMPARE(catalog::forAddress(service.url), app);
            Service moved = service;
            moved.url = QUrl(u"https://example.com/"_s);
            QCOMPARE(catalog::rowOf(moved), app);
        }
    }

    void addresses_data()
    {
        QTest::addColumn<QString>("address");
        QTest::addColumn<QString>("key");
        const auto row = [](const char* address, const char* key) { QTest::newRow(address) << QString::fromUtf8(address) << QString::fromLatin1(key); };
        row("https://mail.google.com/mail/u/1/#inbox", "gmail");
        row("https://outlook.live.com/", "outlook");
        row("https://outlook.live.com/mail/0/inbox/id/AAA", "outlook");
        row("https://outlook.office.com/mail/", "outlook-work");
        row("https://outlook.office365.com/owa/", "outlook-work");
        row("https://outlook.cloud.microsoft/mail/", "outlook-work");
        row("https://MAIL.yahoo.com:443/d/folders/1", "yahoo");
        row("https://www.icloud.com/mail", "icloud");
        row("https://www.icloud.com/mail/", "icloud");
        row("https://mail.protonmail.com/u/0/inbox", "proton");
        row("https://gmx.net", "gmx");
        row("https://www.gmx.com/", "gmx");
        row("https://web.de/", "webde");
        row("https://bap.navigator.gmx.net/mail?sid=1", "gmx");
        row("https://bap.navigator.web.de/mail?sid=1", "webde");
        row("https://x.navigator.gmx.net/", "none");
        row("https://app.fastmail.com/mail/Inbox/?u=1", "fastmail");
        row("https://www.facebook.com/messages/t/1", "messenger");
        row("https://teams.live.com/v2/", "teams");
        row("https://messages.google.com/web/", "google-messages");
        row("https://messages.google.com/web/conversations", "google-messages");

        // Others of the same company, and what strangers may have put there.
        row("https://yahoo.com/", "none");
        row("https://www.icloud.com/", "none");
        row("https://www.icloud.com/drive", "none");
        row("https://www.icloud.com/mailbox", "none");
        row("https://x.mail.proton.me/", "none");
        row("https://drive.proton.me/", "none");
        row("https://mail.yahoo.co.jp/", "none");
        row("https://outlook.com/", "none");
        row("https://nam01.safelinks.protection.outlook.com/", "none");
        row("https://www.facebook.com/", "none");
        row("https://sites.google.com/", "none");
        row("https://google.com/messages/", "none");
        // Look-alikes.
        row("https://mail.proton.me.evil.example/", "none");
        row("https://evil-yahoo.com/", "none");
        row("https://evilmail.yahoo.com/", "none");
        row("https://mail.yahoo.com./", "none");
        row("https://mail.yahoo.com@evil.example/", "none");
        row("https://name@mail.yahoo.com/", "none");
        row("https://evil.example\\@mail.yahoo.com/", "none");
        row("http://mail.yahoo.com/", "none");
        row("https://mail.yahoo.com:8443/", "none");
        row("https://xn--mail-hoa.yahoo.com/", "none");
        row("https://m\u0430il.yahoo.com/", "none");        // Cyrillic a.
        row("https://mail.y\u0430hoo.com/", "none");
        row("https://example.com/https://mail.yahoo.com/", "none");
        row("https://example.com/?u=mail.yahoo.com", "none");
        row("ftp://mail.yahoo.com/", "none");
        row("mail.yahoo.com", "none");
        row("about:blank", "none");
        row("", "none");
    }
    void addresses()
    {
        QFETCH(QString, address);
        QFETCH(QString, key);
        QCOMPARE(keyFor(address), key);
    }

    void places()
    {
        const catalog::Place start[] { { "a.example"_L1, "/"_L1 } };
        const catalog::Place folder[] { { "a.example"_L1, "/login"_L1 } };
        const catalog::Place exact[] { { "a.example"_L1, "=/mail"_L1 } };
        const catalog::Place language[] { { "a.example"_L1, "/*/mail/plans"_L1 } };
        struct Case { std::span<const catalog::Place> places; const char* address; bool there; };
        const Case cases[] {
            { start, "https://a.example", true }, { start, "https://a.example/", true }, { start, "https://a.example/?x=1#y", true },
            { start, "https://a.example/x", false },
            { folder, "https://a.example/login", true }, { folder, "https://a.example/login/", true }, { folder, "https://a.example/login/x?y", true },
            { folder, "https://a.example/login-help", false }, { folder, "https://a.example/LOGIN", false }, { folder, "https://a.example/x/login", false },
            { folder, "https://a.example/", false }, { folder, "https://b.example/login", false }, { folder, "https://a.example/?/login", false },
            { exact, "https://a.example/mail", true }, { exact, "https://a.example/mail/", true }, { exact, "https://a.example/mail?x", true },
            { exact, "https://a.example/mail/x", false }, { exact, "https://a.example/mail//", false }, { exact, "https://a.example/mails", false },
            { exact, "https://a.example/", false }, { exact, "https://a.example/u/0/mail", false },
            { language, "https://a.example/en-us/mail/plans", true }, { language, "https://a.example/de/mail/plans/x", true },
            { language, "https://a.example/mail/plans", false }, { language, "https://a.example//mail/plans", false },
            { language, "https://a.example/en-us/x/mail/plans", false }, { language, "https://a.example/en-us/mail/plans-old", false },
            { language, "https://a.example/en-us", false },
            { {}, "https://a.example/", false },
        };
        for (const Case& one : cases) { QVERIFY2(catalog::isAt(QUrl(QString::fromLatin1(one.address)), one.places) == one.there, one.address); }
    }

    /** Neither a name, an id nor a picture makes an app one of the ready-made ones. */
    void onlyTheAddressCounts()
    {
        Service fake = own(u"https://example.com/"_s, u"teams"_s);
        fake.name = u"Proton Mail"_s;
        fake.icon = u"builtin:gmail"_s;
        QCOMPARE(catalog::rowOf(fake), nullptr);
        QVERIFY(url::siteAliases(fake).isEmpty());
        // Not even where its page went.
        const QUrl landing(u"https://mail.proton.me/u/0/inbox"_s);
        QVERIFY(!url::isOwned(QUrl(u"https://teams.microsoft.com/"_s), fake, landing));
        QVERIFY(!url::isSignInPage(QUrl(u"https://account.proton.me/login"_s), fake));
        QCOMPARE(int(url::decideNewWindow(QUrl(u"https://account.proton.me/x"_s), landing, fake)), int(url::WindowDecision::External));
        QCOMPARE(badges::parseTitle(u"(7) Spam | name@example.com | Proton Mail"_s, fake), std::optional<int>(7)); // As for any page.
    }

    void onlyGmailIsChecked()
    {
        QStringList checked;
        for (const catalog::App& app : catalog::all())
        {
            Service service = own(app.address.toString());
            QVERIFY2(!catalog::checks(service), app.key.data());    // Nobody has asked for it.
            service.shortChecks = true;
            if (catalog::checks(service)) { checked.append(app.key); }
        }
        QCOMPARE(checked, QStringList { u"gmail"_s });

        for (Service service : builtInServices())
        {
            service.shortChecks = true;
            QCOMPARE(catalog::checks(service), service.id == u"gmail"_s);
        }
    }

    void whatDecidesWhetherAnAppIsChecked()
    {
        const auto checks = [](const std::function<void(Service&)>& change)
        {
            Service gmail = builtInServices().first();
            gmail.shortChecks = true;
            change(gmail);
            return catalog::checks(gmail);
        };
        QVERIFY(checks([](Service&) {}));
        QVERIFY(checks([](Service& gmail) { gmail.url = QUrl(u"https://mail.google.com/mail/u/1/"_s); }));
        QVERIFY(checks([](Service& gmail) { gmail = own(u"https://mail.google.com/mail/u/1/"_s); gmail.shortChecks = true; })); // A second one.
        // The built-in one keeps its row with any address, but that is not Gmail any more.
        QVERIFY(!checks([](Service& gmail) { gmail.url = QUrl(u"https://example.com/"_s); }));
        QVERIFY(!checks([](Service& gmail) { gmail.keepAlive = true; }));
        QVERIFY(!checks([](Service& gmail) { gmail.badgeFromTitle = false; }));
        // Nobody would hear of what it finds.
        QVERIFY(!checks([](Service& gmail) { gmail.notifications = { false, false }; }));
        QVERIFY(checks([](Service& gmail) { gmail.notifications = { false, true }; }));
        QVERIFY(checks([](Service& gmail) { gmail.notifications = { true, false }; }));

        // What the user has chosen, and whether there is that choice at all.
        Service mail = builtInServices().first();
        QVERIFY(catalog::canBeChecked(mail));
        QCOMPARE(catalog::whenUnused(mail), WhenUnused::Sleep);
        mail.shortChecks = true;
        mail.notifications = { false, false };
        QCOMPARE(catalog::whenUnused(mail), WhenUnused::Check);
        mail.keepAlive = true;
        QCOMPARE(catalog::whenUnused(mail), WhenUnused::StayAwake);
        mail.keepAlive = false;
        mail.url = QUrl(u"https://example.com/"_s);
        QVERIFY(!catalog::canBeChecked(mail));
        QCOMPARE(catalog::whenUnused(mail), WhenUnused::Sleep);
    }
};

QTEST_GUILESS_MAIN(CoreCatalogTest)
#include "tst_core_catalog.moc"
