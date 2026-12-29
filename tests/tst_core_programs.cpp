/**
 * @file tst_core_programs.cpp
 * @brief Other programs with a button in the rail: the table, their places between the apps, and what an entry in Windows' list of
 *        installed programs may say.
 */
#include "core/ConfigStore.h"
#include "core/Programs.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

const QString WeChat = u"program:wechat"_s;
const QStringList Apps { u"a"_s, u"b"_s, u"c"_s };

} // namespace

class TestPrograms : public QObject
{
    Q_OBJECT

private slots:
    void theTableIsComplete()
    {
        const programs::Program* const program = programs::byKey(u"wechat");
        QVERIFY(program);
        QCOMPARE(program->name, u"WeChat"_s);
        for (const programs::Program& one : programs::all())
        {
            QVERIFY(!one.name.isEmpty() && !one.windows.empty() && !one.desktop.empty());
            QCOMPARE(one.page.scheme(), u"https"_s);
            for (const QLatin1StringView name : one.desktop) { QVERIFY(name.endsWith(".desktop"_L1) && !name.contains(u'/')); }
            for (const programs::WindowsEntry& entry : one.windows)
            {
                QVERIFY(entry.file.endsWith(".exe"_L1) && !entry.file.contains(u'\\') && !entry.entry.contains(u'\\'));
            }
            QCOMPARE(programs::byId(programs::idOf(one.key)), &one);
        }
    }

    void anIdIsNeverThatOfAnApp()
    {
        QCOMPARE(programs::idOf(u"wechat"), WeChat);
        for (const QString& id : { u"wechat"_s, u"program:"_s, u"program:other"_s, u"Program:wechat"_s, u"program:wechat "_s, QString() })
        {
            QVERIFY2(!programs::byId(id), qPrintable(id));
        }
        // A settings file cannot make an app with that id either.
        const HubConfig config = configFromJson(QJsonDocument::fromJson(
            R"({"services":[{"id":"program:wechat","name":"X","url":"https:\/\/example.com/"}]})").object());
        for (const Service& service : config.services) { QVERIFY(!service.id.contains(u':')); }
    }

    void theRailHasThemBetweenTheApps_data()
    {
        QTest::addColumn<int>("place");
        QTest::addColumn<QStringList>("order");
        QTest::newRow("first") << 0 << QStringList { WeChat, u"a"_s, u"b"_s, u"c"_s };
        QTest::newRow("between") << 2 << QStringList { u"a"_s, u"b"_s, WeChat, u"c"_s };
        QTest::newRow("last") << 3 << QStringList { u"a"_s, u"b"_s, u"c"_s, WeChat };
        QTest::newRow("beyond") << 9 << QStringList { u"a"_s, u"b"_s, u"c"_s, WeChat };
    }
    void theRailHasThemBetweenTheApps()
    {
        QFETCH(const int, place);
        QFETCH(const QStringList, order);
        QCOMPARE(programs::railOrder(Apps, { { u"wechat"_s, place } }), order);
        // And back again: an order gives the place.
        const QList<ProgramEntry> placed = programs::placedBy(order, Apps, { { u"wechat"_s, 1 } });
        QCOMPARE(placed.size(), 1);
        QCOMPARE(placed[0].place, std::min(place, 3));
    }

    void anOrderWithoutItLeavesItsPlace()
    {
        const QList<ProgramEntry> entries { { u"wechat"_s, 1 } };
        QCOMPARE(programs::placedBy({ u"c"_s, u"b"_s, u"a"_s }, Apps, entries), entries);
        QCOMPARE(programs::railOrder({}, entries), QStringList { WeChat });
        QCOMPARE(programs::railOrder(Apps, {}), Apps);
    }

    void settingsKnowOnlyAKeyAndAPlace()
    {
        const QByteArray text = R"({"services":[{"id":"mine","name":"Mine","url":"https:\/\/example.com/"}],"programs":[)"
                                R"({"key":"calc","place":0}, {"key":"wechat","place":1,"file":"/bin/sh","exec":"sh -c x"}, {"key":"wechat","place":0}, 7, "wechat"]})";
        HubConfig config = configFromJson(QJsonDocument::fromJson(text).object());
        QCOMPARE(config.programs, (QList<ProgramEntry> { { u"wechat"_s, 1 } }));

        const QJsonObject written = configToJson(config);
        QCOMPARE(written["programs"_L1].toArray(), QJsonDocument::fromJson(R"([{"key":"wechat","place":1}])").array());
        QCOMPARE(configFromJson(written), config);

        // A place that does not exist is the nearest that does, and one that is not said is the end.
        const auto placeFrom = [](const char* entry)
        {
            const HubConfig read = configFromJson(QJsonDocument::fromJson("{\"services\":[],\"programs\":[" + QByteArray(entry) + "]}").object());
            return read.programs.value(0).place - read.services.size();
        };
        QCOMPARE(placeFrom(R"({"key":"wechat","place":900})"), 0);
        QVERIFY(placeFrom(R"({"key":"wechat","place":-4})") < 0);
        QCOMPARE(configFromJson(QJsonDocument::fromJson(R"({"services":[],"programs":{"key":"wechat"}})").object()).programs.size(), 0);
        QCOMPARE(defaultConfig().programs.size(), 0);       // Nobody gets it without asking.
    }

    /** The copy of the settings that helps after a damage must not bring back what the user has taken away since. */
    void aRemovedOneDoesNotComeBack()
    {
        const QTemporaryDir folder;
        const auto good = [&]
        {
            QFile file(folder.filePath(u"hub-config.good.json"_s));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        {
            ConfigStore store(folder.path(), {});
            store.load();
            store.update([](HubConfig& config) { config.programs.append({ u"wechat"_s, 2 }); });
            QVERIFY(store.flush());
        }
        ConfigStore store(folder.path(), {});
        store.load();
        QCOMPARE(store.config().programs, (QList<ProgramEntry> { { u"wechat"_s, 2 } }));
        QVERIFY(good().contains("wechat"));
        store.update([](HubConfig& config) { config.programs.clear(); });
        QVERIFY(store.flush());
        QVERIFY(!good().isEmpty() && !good().contains("wechat"));
    }

    void windowsNamesTheFolder_data()
    {
        QTest::addColumn<QString>("location");
        QTest::addColumn<QString>("icon");
        QTest::addColumn<QString>("uninstaller");
        QTest::addColumn<QStringList>("folders");
        const QStringList one { uR"(C:\Program Files\Tencent\Weixin)"_s };
        QTest::newRow("location") << uR"(C:\Program Files\Tencent\Weixin)"_s << QString() << QString() << one;
        QTest::newRow("location in quotes") << uR"("C:\Program Files\Tencent\Weixin\")"_s << QString() << QString() << one;
        QTest::newRow("icon") << QString() << uR"(C:\Program Files\Tencent\Weixin\Weixin.exe,0)"_s << QString() << one;
        QTest::newRow("icon in quotes") << QString() << uR"("C:\Program Files\Tencent\Weixin\Weixin.exe",0)"_s << QString() << one;
        QTest::newRow("uninstaller") << QString() << QString() << uR"(C:\Program Files\Tencent\Weixin\Uninstall.exe)"_s << one;
        QTest::newRow("uninstaller with words") << QString() << QString() << uR"("C:\Program Files\Tencent\Weixin\Uninstall.exe" /S _?=D:\x)"_s << one;
        QTest::newRow("uninstaller without quotes") << QString() << QString() << uR"(C:\Program Files\Tencent\Weixin\uninstall.EXE /S)"_s << one;
        QTest::newRow("all the same") << one[0] << QString(one[0] + uR"(\Weixin.exe)"_s) << QString(one[0] + uR"(\Uninstall.exe)"_s) << one;
        QTest::newRow("two") << uR"(D:\WeChat)"_s << uR"(C:\Old\WeChat.exe)"_s << QString() << QStringList { uR"(D:\WeChat)"_s, uR"(C:\Old)"_s };
        QTest::newRow("a drive") << uR"(D:\)"_s << QString() << QString() << QStringList { uR"(D:\)"_s };
        QTest::newRow("a Chinese folder") << uR"(D:\软件\微信)"_s << QString() << QString() << QStringList { uR"(D:\软件\微信)"_s };
        QTest::newRow("nothing") << QString() << QString() << QString() << QStringList();
        QTest::newRow("network") << uR"(\\server\share)"_s << uR"(\\server\share\WeChat.exe)"_s << uR"("\\?\C:\x\u.exe")"_s << QStringList();
        QTest::newRow("way up") << uR"(C:\Program Files\..\Users\Public)"_s << QString() << QString() << QStringList();
        QTest::newRow("no drive") << uR"(\Tencent)"_s << uR"(Weixin.exe)"_s << u"MsiExec.exe /X{1}"_s << QStringList();
        QTest::newRow("a stream") << uR"(C:\x:y)"_s << QString() << QString() << QStringList();
        QTest::newRow("two lines") << u"C:\\x\nD:\\y"_s << QString() << QString() << QStringList();
    }
    void windowsNamesTheFolder()
    {
        QFETCH(const QString, location);
        QFETCH(const QString, icon);
        QFETCH(const QString, uninstaller);
        QFETCH(const QStringList, folders);
        QCOMPARE(programs::installFolders(location, icon, uninstaller), folders);
    }
};

QTEST_GUILESS_MAIN(TestPrograms)
#include "tst_core_programs.moc"
