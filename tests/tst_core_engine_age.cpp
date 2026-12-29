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
    static Service slack() { return *std::ranges::find(builtInServices(), u"slack"_s, &Service::id); }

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

    void everyOtherAppIsToldTheOwnVersion()
    {
        const QString own = agent(u"140.0.0.0"_s);
        for (const Service& service : builtInServices())
        {
            if (service.id != "slack"_L1) { QCOMPARE(userAgentFor(service, own, u"158.0.8127.89"), own); }
        }
        Service added;                                      // By hand, with Slack's own address.
        added.id = u"work"_s;
        added.url = slack().url;
        QCOMPARE(userAgentFor(added, own, u"158.0.8127.89"), own);
    }

    void anAppsOwnUserAgentWins()
    {
        for (Service service : { slack(), Service() })
        {
            service.userAgent = u"Mozilla/5.0 Chrome/120.0.0.0"_s;
            QCOMPARE(userAgentFor(service, agent(u"140.0.0.0"_s), u"158.0.8127.89"), service.userAgent);
        }
    }
};

QTEST_GUILESS_MAIN(EngineAgeTest)
#include "tst_core_engine_age.moc"
