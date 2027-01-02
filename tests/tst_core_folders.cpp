/**
 * @file tst_core_folders.cpp
 * @brief Folders of the rail in the settings file: what is written comes back, whatever else the file says, and no app is lost or there twice.
 */
#include "core/ConfigStore.h"
#include "core/Programs.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

QStringList rail(const HubConfig& config)
{
    QStringList ids;
    for (const Service& service : config.services) { ids.append(service.id); }
    return programs::railOrder(ids, config.programs);
}

HubConfig with(const QByteArray& folders)
{
    const QByteArray services = R"([{"id":"mine","name":"Mine","url":"https:\/\/example.com/"}])";
    return configFromJson(QJsonDocument::fromJson("{\"services\":" + services + ",\"folders\":" + folders + "}").object());
}

} // namespace

class TestFolders : public QObject
{
    Q_OBJECT

private slots:
    void whatIsWrittenComesBack()
    {
        HubConfig config = defaultConfig();
        config.programs = { { u"wechat"_s, 2 } };
        config.folders = { { u"folder:1"_s, u"Google"_s, true, { u"gmail"_s, u"calendar"_s, u"program:wechat"_s } },
                           { u"folder:4"_s, {}, false, { u"slack"_s, u"teams"_s } } };
        const QJsonObject written = configToJson(config);
        QCOMPARE(configFromJson(written), config);

        // A Comms Hub without folders does not know them, and writes what it knows.
        QJsonObject older = written;
        older.remove("folders"_L1);
        const HubConfig read = configFromJson(older);
        QVERIFY(read.folders.isEmpty());
        QCOMPARE(read.services, config.services);
        QCOMPARE(read.programs, config.programs);
    }

    /** Somebody else has given the apps another order. What stands between two of a folder comes behind it. */
    void tornApartTheyComeTogether()
    {
        HubConfig config = defaultConfig();
        config.folders = { { u"folder:1"_s, u"G"_s, false, { u"gmail"_s, u"calendar"_s, u"tasks"_s } } };
        QJsonObject json = configToJson(config);
        QJsonArray apps = json["services"_L1].toArray();
        apps.insert(1, apps.takeAt(5)); // gmail slack calendar tasks discord messenger teams
        apps.insert(1, apps.takeAt(3)); // gmail tasks slack calendar discord messenger teams
        json["services"_L1] = apps;
        json["programs"_L1] = QJsonArray { QJsonObject { { "key"_L1, "wechat"_L1 }, { "place"_L1, 1 } } };
        const HubConfig read = configFromJson(json);
        QCOMPARE(rail(read).join(u' '), u"gmail tasks calendar program:wechat slack discord messenger teams"_s);
        QCOMPARE(read.folders.value(0).apps.join(u' '), u"gmail tasks calendar"_s);
        QCOMPARE(configFromJson(configToJson(read)), read);
    }

    void nonsense_data()
    {
        QTest::addColumn<QByteArray>("folders");
        QTest::addColumn<QString>("left");
        QTest::newRow("no list") << QByteArray(R"({"id":"folder:1","apps":["gmail","tasks"]})") << QString();
        QTest::newRow("other things in it") << QByteArray(R"([7, null, "gmail", [], {}, {"apps":"gmail"}, {"apps":[1,{},"gmail"]}])") << QString();
        QTest::newRow("unknown, twice and too few") << QByteArray(R"([{"id":"folder:1","apps":["gmail","gone","gmail"]},{"id":"folder:2","apps":["mine"]}])")
                                                    << QString();
        QTest::newRow("in two") << QByteArray(R"([{"id":"folder:1","apps":["gmail","tasks"]},{"id":"folder:2","apps":["tasks","mine","slack"]}])")
                                << u"folder:1=gmail,tasks folder:2=mine,slack"_s;
        QTest::newRow("one id twice") << QByteArray(R"([{"id":"folder:1","apps":["gmail","tasks"]},{"id":"folder:1","apps":["slack","mine"]}])")
                                      << u"folder:1=gmail,tasks folder:2=mine,slack"_s;
        QTest::newRow("an app's id") << QByteArray(R"([{"id":"gmail","apps":["gmail","tasks"]},{"apps":["slack","mine"]}])")
                                     << u"folder:1=gmail,tasks folder:2=mine,slack"_s;
        QTest::newRow("a folder in it") << QByteArray(R"([{"id":"folder:1","apps":["gmail","tasks"]},{"id":"folder:2","apps":["folder:1","slack","mine"]}])")
                                        << u"folder:1=gmail,tasks folder:2=mine,slack"_s;
        QTest::newRow("very many") << QByteArray("[" + QByteArray(R"({"apps":["",""]},)").repeated(100000) + R"({"apps":["slack","mine"]}])")
                                   << u"folder:1=mine,slack"_s;
    }
    void nonsense()
    {
        QFETCH(const QByteArray, folders);
        QFETCH(const QString, left);
        const HubConfig config = with(folders);
        QStringList found;
        for (const Folder& folder : config.folders) { found.append(folder.id + u'=' + folder.apps.join(u',')); }
        QCOMPARE(found.join(u' '), left);
        QStringList all = rail(config);
        QCOMPARE(all.size(), 8);
        QCOMPARE(all.removeDuplicates(), 0);
        QCOMPARE(configFromJson(configToJson(config)), config);
    }

    void aNameIsOneLine()
    {
        QCOMPARE(with(R"([{"name":"  a\n\u202eb  ","apps":["gmail","tasks"]}])").folders.value(0).name, u"a b"_s);
        QCOMPARE(with("[{\"name\":\"" + QByteArray(5000, 'x') + "\",\"apps\":[\"gmail\",\"tasks\"]}]").folders.value(0).name.size(), 80);
    }

    /** Whoever hides or removes an app thinks of no folder. */
    void oneThatGoesLeavesNoEmptyFolder()
    {
        HubConfig config = with(R"([{"apps":["mine","gmail","tasks"]}])");
        QCOMPARE(config.folders.value(0).apps.size(), 3);
        QJsonObject json = configToJson(config);
        QJsonArray apps = json["services"_L1].toArray();
        QCOMPARE(apps.at(1)["id"_L1].toString(), u"gmail"_s);
        QJsonObject gmail = apps.at(1).toObject();
        gmail["enabled"_L1] = false;
        apps.replace(1, gmail);
        json["services"_L1] = apps;
        QCOMPARE(configFromJson(json).folders.value(0).apps.join(u' '), u"mine tasks"_s);
        apps.removeAt(0);
        json["services"_L1] = apps;
        QVERIFY(configFromJson(json).folders.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestFolders)
#include "tst_core_folders.moc"
