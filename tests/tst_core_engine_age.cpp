/**
 * @file tst_core_engine_age.cpp
 * @brief When an engine counts as one without security fixes.
 */
#include "core/EngineAge.h"

#include <QTest>

using namespace hub;

class EngineAgeTest : public QObject
{
    Q_OBJECT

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
};

QTEST_GUILESS_MAIN(EngineAgeTest)
#include "tst_core_engine_age.moc"
