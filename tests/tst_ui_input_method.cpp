/**
 * @file tst_ui_input_method.cpp
 * @brief fcitx in a program whose Qt has no part for it.
 */
#include "platform/InputMethod.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace hub;

class InputMethodTest : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        for (const char* name : { "QT_IM_MODULE", "QT_IM_MODULES", "IBUS_USE_PORTAL" }) { qunsetenv(name); }
    }

    void whatIsAskedFor_data()
    {
        QTest::addColumn<QByteArray>("wanted");
        QTest::addColumn<QByteArray>("without");
        QTest::newRow("fcitx") << QByteArray("fcitx") << QByteArray("fcitx;ibus");
        QTest::newRow("its other name") << QByteArray("fcitx5") << QByteArray("fcitx5;ibus");
        QTest::newRow("Wayland first") << QByteArray("wayland;fcitx") << QByteArray("wayland;fcitx;ibus");
        QTest::newRow("ibus is there") << QByteArray("wayland;fcitx;ibus") << QByteArray("wayland;fcitx;ibus");
        QTest::newRow("ibus alone works") << QByteArray("ibus") << QByteArray();
        QTest::newRow("another one") << QByteArray("compose") << QByteArray();
        QTest::newRow("none") << QByteArray() << QByteArray();
    }

    void whatIsAskedFor()
    {
        QFETCH(QByteArray, wanted);
        QFETCH(QByteArray, without);
        QTemporaryDir plugins;
        QCOMPARE(inputMethodsFor(wanted, { plugins.path() }), without);
        QCOMPARE(inputMethodsFor(wanted, {}), without);
        // With the part for it, as in a distribution's Qt, nothing has to change.
        QVERIFY(QDir(plugins.path()).mkdir(QStringLiteral("platforminputcontexts")));
        QFile part(plugins.filePath(QStringLiteral("platforminputcontexts/libfcitx5platforminputcontextplugin.so")));
        QVERIFY(part.open(QIODevice::WriteOnly));
        QCOMPARE(inputMethodsFor(wanted, { QStringLiteral("/none"), plugins.path() }), QByteArray());
    }

    void theEnvironmentIsLent()
    {
        qputenv("QT_IM_MODULE", "fcitx");
        const bool here = !inputMethodsFor("fcitx", QCoreApplication::libraryPaths()).isEmpty();
        if (!here) { QSKIP("This Qt has a part for fcitx."); }
        {
            const InputMethodForStart start;
            QCOMPARE(qgetenv("QT_IM_MODULES"), QByteArray("fcitx;ibus"));
            QCOMPARE(qgetenv("IBUS_USE_PORTAL"), QByteArray("1"));
        }
        QVERIFY(!qEnvironmentVariableIsSet("QT_IM_MODULES"));
        QVERIFY(!qEnvironmentVariableIsSet("IBUS_USE_PORTAL"));
        QCOMPARE(qgetenv("QT_IM_MODULE"), QByteArray("fcitx"));

        qputenv("QT_IM_MODULES", "wayland;fcitx");          // Newer, so it counts.
        { const InputMethodForStart start; QCOMPARE(qgetenv("QT_IM_MODULES"), QByteArray("wayland;fcitx;ibus")); }
        QCOMPARE(qgetenv("QT_IM_MODULES"), QByteArray("wayland;fcitx"));

        qputenv("IBUS_USE_PORTAL", "0");                    // The user has decided.
        { const InputMethodForStart start; QCOMPARE(qgetenv("QT_IM_MODULES"), QByteArray("wayland;fcitx")); }
        QCOMPARE(qgetenv("IBUS_USE_PORTAL"), QByteArray("0"));
    }
};

QTEST_GUILESS_MAIN(InputMethodTest)
#include "tst_ui_input_method.moc"
