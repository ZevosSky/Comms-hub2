/**
 * @file tst_core_engine_age.cpp
 * @brief When an engine counts as one without security fixes, and what the apps are told of it.
 */
#include "core/EngineAge.h"

#include "core/ConfigStore.h"

#include <QTest>

#include <algorithm>

using namespace hub;
using namespace Qt::StringLiterals;

class EngineAgeTest : public QObject
{
    Q_OBJECT

private:
    static QString agent(const QString& version)
    {
        return u"Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/%1 Safari/537.36"_s.arg(version);
    }
    static Service builtIn(QStringView id) { return *std::ranges::find(builtInServices(), id, &Service::id); }
    static Service slack() { return builtIn(u"slack"); }

private slots:
    void lacksFixes_data()
    {
        QTest::addColumn<QString>("fixes");
        QTest::addColumn<int>("days");
        QTest::addColumn<bool>("lacks");
        QTest::newRow("the one of the release") << QStringLiteral("158.0.8127.89") << 0 << false;
        QTest::newRow("the same, on its last day") << QStringLiteral("158.0.8127.89") << EngineGoodForDays << false;
        QTest::newRow("the same, a day later") << QStringLiteral("158.0.8127.89") << EngineGoodForDays + 1 << true;
        QTest::newRow("before its day: the clock is wrong") << QStringLiteral("158.0.8127.89") << -400 << false;
        QTest::newRow("older by the last number") << QStringLiteral("158.0.8127.88") << 0 << true;
        QTest::newRow("older, and as text it would be newer") << QStringLiteral("99.0.9999.99") << 0 << true;
        QTest::newRow("Ubuntu 26.04") << QStringLiteral("144.0.7559.96") << 0 << true;
        QTest::newRow("newer: its age is not known") << QStringLiteral("159.0.8154.112") << 1000 << false;
        QTest::newRow("newer, and as text it would be older") << QStringLiteral("158.0.8127.112") << 1000 << false;
        QTest::newRow("no version") << QString() << 1000 << false;
    }

    void lacksFixes()
    {
        QFETCH(QString, fixes);
        QFETCH(int, days);
        const QDate since(2026, 12, 15);
        QTEST(lacksSecurityFixes(fixes, u"158.0.8127.89", since, since.addDays(days)), "lacks");
    }

    void withoutADateOnlyTheVersionCounts()
    {
        const QDate today(2030, 1, 1);
        QVERIFY(!lacksSecurityFixes(u"158.0.8127.89", u"158.0.8127.89", {}, today));
        QVERIFY(lacksSecurityFixes(u"157.0.8127.89", u"158.0.8127.89", {}, today));
    }

    void slackIsToldTheVersionOfTheFixes_data()
    {
        QTest::addColumn<QString>("own");
        QTest::addColumn<QString>("fixes");
        QTest::addColumn<QString>("told");
        QTest::newRow("the one of the release") << agent(u"140.0.0.0"_s) << u"158.0.8127.89"_s << agent(u"158.0.0.0"_s);
        QTest::newRow("Ubuntu 26.04") << agent(u"134.0.0.0"_s) << u"144.0.7559.96"_s << agent(u"144.0.0.0"_s);
        QTest::newRow("higher, and as text it would be lower") << agent(u"99.0.0.0"_s) << u"100.0.1.2"_s << agent(u"100.0.0.0"_s);
        QTest::newRow("nothing but the number") << agent(u"140.0.0.0"_s) << u"158"_s << agent(u"158.0.0.0"_s);
        QTest::newRow("a new engine") << agent(u"158.0.0.0"_s) << u"158.0.8127.89"_s << agent(u"158.0.0.0"_s);
        QTest::newRow("an engine that is ahead of its fixes") << agent(u"160.0.0.0"_s) << u"158.0.8127.89"_s << agent(u"160.0.0.0"_s);
        QTest::newRow("fixes: nothing") << agent(u"140.0.0.0"_s) << QString() << agent(u"140.0.0.0"_s);
        QTest::newRow("fixes: a word") << agent(u"140.0.0.0"_s) << u"unknown"_s << agent(u"140.0.0.0"_s);
        QTest::newRow("another name") << u"Mozilla/5.0 Chromium/140.0.0.0"_s << u"158.0.8127.89"_s << u"Mozilla/5.0 Chromium/140.0.0.0"_s;
        QTest::newRow("a name without a number") << agent(u"x"_s) << u"158.0.8127.89"_s << agent(u"x"_s);
        QTest::newRow("no name") << QString() << u"158.0.8127.89"_s << QString();
    }

    void slackIsToldTheVersionOfTheFixes()
    {
        QFETCH(QString, own);
        QFETCH(QString, fixes);
        QTEST(userAgentFor(slack(), own, fixes), "told");
    }

    void theAddressDecides_data()
    {
        QTest::addColumn<QString>("address");
        QTest::addColumn<bool>("isSlack");
        QTest::newRow("as it is built in") << u"https://app.slack.com/client"_s << true;
        QTest::newRow("a workspace") << u"https://acme.slack.com/"_s << true;
        QTest::newRow("a workspace of a company") << u"https://acme.enterprise.slack.com/"_s << true;
        QTest::newRow("the site alone") << u"https://slack.com"_s << true;
        QTest::newRow("its sign-in") << u"https://slack.com/signin#/"_s << true;
        QTest::newRow("its usual port") << u"https://app.slack.com:443/client"_s << true;
        QTest::newRow("capitals") << u"HTTPS://Acme.SLACK.Com/"_s << true;
        QTest::newRow("a dot at the end") << u"https://acme.slack.com./"_s << true;
        QTest::newRow("http") << u"http://acme.slack.com/"_s << false;
        QTest::newRow("a name that ends like it") << u"https://evilslack.com/"_s << false;
        QTest::newRow("a name that begins like it") << u"https://slack.com.example/"_s << false;
        QTest::newRow("another ending") << u"https://slack.co/"_s << false;
        QTest::newRow("as a user name") << u"https://slack.com@127.0.0.1/"_s << false;
        QTest::newRow("as a path") << u"https://127.0.0.1/app.slack.com/client"_s << false;
        QTest::newRow("as a question") << u"https://127.0.0.1/?to=https://app.slack.com/"_s << false;
        QTest::newRow("another site") << u"https://mail.proton.me/"_s << false;
        QTest::newRow("none") << QString() << false;
    }

    void theAddressDecides()
    {
        QFETCH(QString, address);
        QFETCH(bool, isSlack);
        const QString own = agent(u"140.0.0.0"_s);
        const QString told = isSlack ? agent(u"158.0.0.0"_s) : own;
        Service added;
        added.id = u"app-0123456789abcdef"_s;
        added.url = QUrl(address);
        QCOMPARE(userAgentFor(added, own, u"158.0.8127.89"), told);
        Service moved = slack();                            // The built-in one can be given another address as well.
        moved.url = added.url;
        QCOMPARE(userAgentFor(moved, own, u"158.0.8127.89"), told);
    }

    void theOtherBuiltInAppsAreToldTheOwnVersion()
    {
        const QString own = agent(u"140.0.0.0"_s);
        for (const Service& service : builtInServices())
        {
            if (service.id != "slack"_L1) { QCOMPARE(userAgentFor(service, own, u"158.0.8127.89"), own); }
        }
    }

    /** They share their profile, so what one of them is told the pages of the others would be told as well. */
    void anAppThatSharesItsProfileIsNotTold()
    {
        const QString own = agent(u"140.0.0.0"_s);
        for (const QStringView id : { u"gmail", u"calendar", u"tasks", u"discord" })
        {
            Service moved = builtIn(id);
            moved.url = slack().url;
            QCOMPARE(userAgentFor(moved, own, u"158.0.8127.89"), id == u"discord" ? agent(u"158.0.0.0"_s) : own);
        }
    }

    void anAppsOwnUserAgentWins()
    {
        Service added;
        added.url = QUrl(u"https://acme.slack.com/"_s);
        for (Service service : { slack(), added, Service() })
        {
            service.userAgent = u"Mozilla/5.0 Chrome/120.0.0.0"_s;
            QCOMPARE(userAgentFor(service, agent(u"140.0.0.0"_s), u"158.0.8127.89"), service.userAgent);
        }
    }
};

QTEST_GUILESS_MAIN(EngineAgeTest)
#include "tst_core_engine_age.moc"
