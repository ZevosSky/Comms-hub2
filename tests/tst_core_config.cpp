/**
 * @file tst_core_config.cpp
 * @brief Settings: limits, damaged and hostile files, saving, the import from the Electron version, and icons.
 */
#include "core/ConfigStore.h"

#include "core/Catalog.h"
#include "core/Geometry.h"

#include <QBuffer>
#include <QDataStream>
#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

constexpr qint64 FileLimit = 4 * 1024 * 1024;

/** Fixtures of several lines write "\\/\\/": moc takes "//" inside a raw string for a comment. */
QJsonObject parse(const char* json)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (!document.isObject()) { qFatal("Bad JSON in a test: %s", qPrintable(error.errorString())); }
    return document.object();
}

QJsonObject withServices(const QJsonArray& services)
{
    return { { u"version"_s, 1 }, { u"services"_s, services } };
}

QJsonObject customEntry(const QString& id, const QString& url = u"https://custom.example/app"_s)
{
    return { { u"id"_s, id }, { u"name"_s, u"Custom"_s }, { u"url"_s, url } };
}

const Service* find(const HubConfig& config, const QString& id)
{
    const auto it = std::ranges::find(config.services, id, &Service::id);
    return it == config.services.end() ? nullptr : &*it;
}

Service service(const HubConfig& config, const QString& id)
{
    const Service* found = find(config, id);
    return found ? *found : Service();
}

Service builtIn(const QString& id)
{
    for (const Service& entry : builtInServices())
    {
        if (entry.id == id) { return entry; }
    }
    return {};
}

Service customService(const QString& id, const QString& url = u"https://custom.example/app"_s)
{
    Service result;
    result.id = id;
    result.name = u"Custom"_s;
    result.url = QUrl(url);
    result.icon = u"builtin:globe"_s;
    return result;
}

QByteArray readAll(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeAll(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QImage plain(int width, int height, QColor color)
{
    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}

QByteArray encoded(const QImage& image, const char* format)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    return image.save(&buffer, format) ? bytes : QByteArray();
}

QByteArray svg(const QByteArray& body)
{
    return "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" viewBox=\"0 0 64 64\">"
        + body + "</svg>";
}

const QByteArray RedSquare = "<rect width=\"64\" height=\"64\" fill=\"#ff0000\"/>";

/** A small picture as the old app stored it. */
QString dataAddress(const QByteArray& type, const QByteArray& bytes)
{
    return QString::fromLatin1("data:" + type + ";base64," + bytes.toBase64());
}

/** The old app's library icons: the same drawings, with single quotes, percent-encoded. */
QString oldLibraryIcon(const QString& key)
{
    QByteArray drawing = readAll(u":/icons/"_s + key + u".svg"_s).trimmed();
    drawing.replace('"', '\'');
    return u"data:image/svg+xml;charset=UTF-8,"_s + QString::fromLatin1(QUrl::toPercentEncoding(QString::fromUtf8(drawing), "!'()*"));
}

} // namespace

class TestConfig : public QObject
{
    Q_OBJECT

private slots:
    // ---------------------------------------------------------------------------------------------- model and limits

    void builtInApps()
    {
        struct Expected { const char* id; const char* name; const char* url; bool badge; };
        constexpr Expected expected[] = {
            { "gmail", "Gmail", "https://mail.google.com/mail/u/0/#inbox", true },
            { "calendar", "Calendar", "https://calendar.google.com/calendar/u/0/r", false },
            { "tasks", "Tasks", "https://tasks.google.com/", false },
            { "discord", "Discord", "https://discord.com/app", true },
            { "messenger", "Messenger", "https://www.facebook.com/messages/", true },
            { "slack", "Slack", "https://app.slack.com/client", false },
            { "teams", "Teams", "https://teams.microsoft.com/v2/", true },
        };
        const QList<Service>& services = builtInServices();
        QCOMPARE(services.size(), qsizetype(std::size(expected)));
        for (int i = 0; i < int(std::size(expected)); ++i)
        {
            QCOMPARE(services[i].id, QString::fromLatin1(expected[i].id));
            QCOMPARE(services[i].name, QString::fromLatin1(expected[i].name));
            QCOMPARE(services[i].url, QUrl(QString::fromLatin1(expected[i].url)));
            QCOMPARE(services[i].badgeFromTitle, expected[i].badge);
            QCOMPARE(services[i].icon, u"builtin:"_s + services[i].id);
            QVERIFY(services[i].builtIn && services[i].enabled && !services[i].keepAlive && services[i].userAgent.isEmpty());
        }
        QCOMPARE(iconLibrary().size(), 8);
        for (const IconChoice& icon : iconLibrary()) { QVERIFY2(!readAll(u":/icons/"_s + icon.key + u".svg"_s).isEmpty(), qPrintable(icon.key)); }
    }

    void emptyJsonGivesTheDefaults()
    {
        const HubConfig config = configFromJson({});
        QCOMPARE(config, defaultConfig());
        QCOMPARE(config.settings.activeServiceId, u"gmail"_s);
        QCOMPARE(config.settings.sleepAfterMinutes, 10);
        QCOMPARE(config.settings.dockHeight, 420);
        QCOMPARE(config.settings.bubbleSize, QSize(980, 820));
        QCOMPARE(config.settings.dockCorner, DockCorner::BottomLeft);
        QVERIFY(config.settings.memorySaver && config.settings.notificationsEnabled && !config.settings.launchAtLogin);
        QVERIFY(config.settings.slowUnusedPages);
        QVERIFY(!config.mainWindow);
    }

    void everythingSurvivesARoundTrip()
    {
        HubConfig config = defaultConfig();
        Service custom = customService(u"3f2a-Work_1"_s, u"https://exämple.com:8443/a b?q=%2F#x"_s);
        custom.name = u"Büro \U0001F468\u200D\U0001F469\u200D\U0001F467"_s;
        custom.icon = u"6fa459ea-ee8a-3ca4-894e-db77e160355e.png"_s;
        custom.zoom = 1.1;
        custom.userAgent = u"Mozilla/5.0 (X11; Linux x86_64) Firefox/130.0"_s;
        custom.badgeFromTitle = false;
        custom.keepAlive = true;
        custom.notifications = { false, false };
        custom.toldOfSleep = true;
        custom.shortChecks = true;
        config.services.prepend(custom);
        config.services[2].enabled = false;
        config.services[3].name = u"Chats"_s;
        config.settings = { custom.id, false, false, 60, true, WindowMode::Dock, DockCorner::TopRight, 500, QSize(1000, 900), true, true, true, true, u"soft"_s, Appearance::Light, true };
        config.mainWindow = WindowPlacement { QRect(-1200, 30, 1000, 700), true };
        config.settings.dockScreen = { u"DP-1"_s, u"Dell Inc./DELL  \u00DC2720Q/ABC\t123"_s };
        config.settings.slowUnusedPages = false;
        config.settings.toldOfOpenFolder = true;
        config.settings.installUpdates = false;
        config.settings.lastVersion = u"2.0.0"_s;
        config.settings.readyUpdate = u"2.0.5"_s;
        config.settings.triedUpdate = u"2.1.0"_s;
        config.settings.alteredUpdate = u"2.2.0"_s;
        config.permissions[u"gmail"_s][u"https://meet.google.com"_s] = { { u"camera"_s, true }, { u"microphone"_s, false } };

        const QJsonObject json = configToJson(config);
        const HubConfig back = configFromJson(QJsonDocument::fromJson(QJsonDocument(json).toJson()).object());
        QCOMPARE(back.services.first().url.host(QUrl::FullyEncoded), u"xn--exmple-cua.com"_s);
        QCOMPARE(configToJson(back), json);
        config.services[0].url = back.services[0].url;
        QCOMPARE(back, config);
    }

    void jsonIsReadable()
    {
        HubConfig config = defaultConfig();
        config.settings.windowMode = WindowMode::Dock;
        config.settings.dockCorner = DockCorner::TopLeft;
        config.services[0].zoom = 1.2;
        config.permissions[u"gmail"_s][u"https://meet.google.com"_s][u"camera"_s] = false;
        const QJsonObject json = configToJson(config);
        QCOMPARE(json[u"version"_s].toInt(), 1);
        QCOMPARE(json[u"settings"_s][u"windowMode"_s].toString(), u"dock"_s);
        QCOMPARE(json[u"settings"_s][u"dockCorner"_s].toString(), u"top-left"_s);
        QCOMPARE(json[u"permissions"_s][u"gmail"_s][u"https://meet.google.com"_s][u"camera"_s].toString(), u"block"_s);
        // Built-ins store only what the user changed.
        QCOMPARE(json[u"services"_s].toArray().at(0).toObject(), parse(R"({"id":"gmail","zoom":1.2})"));
        QCOMPARE(json[u"services"_s].toArray().at(1).toObject(), parse(R"({"id":"calendar"})"));
    }

    void whoWasToldThatAnAppSleepsIsNotToldAgain()
    {
        // Slack's entry is as a version from before this writes it, and Teams' is damaged.
        const HubConfig config = configFromJson(parse(R"({"services":[{"id":"discord","toldOfSleep":true},{"id":"slack","zoom":1.2},
                                                                      {"id":"teams","toldOfSleep":"yes"}]})"));
        QVERIFY(service(config, u"discord"_s).toldOfSleep);
        QVERIFY(!service(config, u"slack"_s).toldOfSleep && !service(config, u"teams"_s).toldOfSleep && !service(config, u"gmail"_s).toldOfSleep);
        const QJsonArray stored = configToJson(config)[u"services"_s].toArray();
        QCOMPARE(stored.at(0).toObject(), parse(R"({"id":"discord","toldOfSleep":true})"));
        QCOMPARE(stored.at(1).toObject(), parse(R"({"id":"slack","zoom":1.2})"));
    }

    void shortChecksAreOffUntilSomebodyWantsThem()
    {
        // Gmail's entry is as a version from before this writes it, Discord has both, and Teams' is damaged.
        const HubConfig config = configFromJson(parse(R"({"services":[{"id":"gmail","zoom":1.2},{"id":"discord","keepAlive":true,"shortChecks":true},
                                                                      {"id":"slack","shortChecks":true},{"id":"teams","shortChecks":"yes"}]})"));
        QVERIFY(!service(config, u"gmail"_s).shortChecks && !service(config, u"teams"_s).shortChecks && !service(config, u"calendar"_s).shortChecks);
        QVERIFY(service(config, u"discord"_s).shortChecks && service(config, u"discord"_s).keepAlive);
        QVERIFY(service(config, u"slack"_s).shortChecks && !service(config, u"slack"_s).keepAlive);
        const QJsonArray stored = configToJson(config)[u"services"_s].toArray();
        QCOMPARE(stored.at(0).toObject(), parse(R"({"id":"gmail","zoom":1.2})"));
        QCOMPARE(stored.at(1).toObject(), parse(R"({"id":"discord","keepAlive":true,"shortChecks":true})"));
        QCOMPARE(stored.at(2).toObject(), parse(R"({"id":"slack","shortChecks":true})"));
    }

    void themeAndAppearance()
    {
        const auto read = [](const char* json) { return configFromJson(parse(json)).settings; };
        // A first start, and a file from before there were themes.
        for (const char* json : { "{}", R"({"settings":{"dockHeight":500}})" })
        {
            QCOMPARE(read(json).theme, u"type"_s);
            QCOMPARE(read(json).appearance, Appearance::Dark);
        }
        // Whoever has chosen keeps the choice.
        QCOMPARE(read(R"({"settings":{"theme":"soft","appearance":"system"}})").theme, u"soft"_s);
        QCOMPARE(read(R"({"settings":{"theme":"soft","appearance":"system"}})").appearance, Appearance::System);
        QCOMPARE(read(R"({"settings":{"appearance":"light","systemTitleBar":true}})").appearance, Appearance::Light);
        QVERIFY(read(R"({"settings":{"systemTitleBar":true}})").systemTitleBar);
        // A theme of a newer version stays in the file: the interface shows its default for it.
        QCOMPARE(read(R"({"settings":{"theme":"zigzag-2"}})").theme, u"zigzag-2"_s);
        for (const char* json : { R"({"settings":{"theme":""}})", R"({"settings":{"theme":"../x"}})", R"({"settings":{"theme":"Soft
"}})", R"({"settings":{"theme":5}})",
                                  R"({"settings":{"theme":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}})" })
        {
            QCOMPARE(read(json).theme, u"type"_s);
        }
        for (const char* json : { R"({"settings":{"appearance":"Dark"}})", R"({"settings":{"appearance":true}})", R"({"settings":{"appearance":""}})" })
        {
            QCOMPARE(read(json).appearance, Appearance::Dark);
        }
    }

    void theScreenOfTheDock()
    {
        const auto read = [](const char* json) { return configFromJson(parse(json)).settings.dockScreen; };
        const ScreenId known { u"DP-1"_s, u"Dell Inc./DELL U2720Q/ABC123"_s };
        QCOMPARE(read(R"({"settings":{"dockScreen":{"name":"DP-1","monitor":"Dell Inc./DELL U2720Q/ABC123"}}})"), known);
        QCOMPARE(read(R"({"settings":{"dockScreen":{"name":"DP-1"}}})"), (ScreenId { u"DP-1"_s, {} }));
        // A file from before there was a choice, and a damaged one, mean the primary screen.
        for (const char* json : { "{}", R"({"settings":{"dockCorner":"top-left"}})", R"({"settings":{"dockScreen":"DP-1"}})", R"({"settings":{"dockScreen":[1]}})",
                                  R"({"settings":{"dockScreen":{"name":7,"monitor":{}}}})" })
        {
            QVERIFY2(read(json).isEmpty(), json);
        }
        // Half a name would never be found again, and what is read has a limit.
        HubConfig config = defaultConfig();
        config.settings.dockScreen = { u"DP-1"_s, QString(200, u'x') };
        QCOMPARE(configFromJson(configToJson(config)).settings.dockScreen, config.settings.dockScreen);
        config.settings.dockScreen.monitor += u'x';
        QVERIFY(configFromJson(configToJson(config)).settings.dockScreen.isEmpty());
        config.settings.dockScreen = { QString(1000000, u'x'), known.monitor };
        QVERIFY(configFromJson(configToJson(config)).settings.dockScreen.isEmpty());
    }

    void builtInsKeepTheirFixedFields()
    {
        const HubConfig config = configFromJson(parse(R"({"services":[
            {"id":"slack","name":"Work","userAgent":"Stored/1.0","badgeFromTitle":true,"builtIn":false,"enabled":false},
            {"id":"fake","name":"Fake","url":"https:\/\/fake.example","builtIn":true}]})"));
        const Service slack = service(config, u"slack"_s);
        QCOMPARE(slack.name, u"Work"_s);
        QVERIFY(!slack.enabled && slack.builtIn && slack.userAgent.isEmpty() && !slack.badgeFromTitle);
        QVERIFY(!service(config, u"fake"_s).builtIn);
        // Stored order first, then what the file does not mention.
        QStringList ids;
        for (const Service& entry : config.services) { ids.append(entry.id); }
        QCOMPARE(ids, QStringList({ u"slack"_s, u"fake"_s, u"gmail"_s, u"calendar"_s, u"tasks"_s, u"discord"_s, u"messenger"_s, u"teams"_s }));
    }

    void valuesAreClamped()
    {
        const HubConfig config = configFromJson(parse(R"({
            "services":[{"id":"gmail","enabled":false,"zoom":5},{"id":"discord","zoom":0.1},{"id":"teams","zoom":"x"}],
            "settings":{"activeServiceId":"gmail","windowMode":"floating","dockCorner":"nowhere","dockHeight":5000,
                        "sleepAfterMinutes":7,"closeToTray":"yes","bubbleSize":{"width":1,"height":99999},"extra":true}})"));
        QCOMPARE(service(config, u"gmail"_s).zoom, 2.0);
        QCOMPARE(service(config, u"discord"_s).zoom, 0.5);
        QCOMPARE(service(config, u"teams"_s).zoom, 1.0);
        QCOMPARE(config.settings.activeServiceId, u"discord"_s); // The first enabled one.
        QCOMPARE(config.settings.windowMode, WindowMode::Full);
        QCOMPARE(config.settings.dockCorner, DockCorner::BottomLeft);
        QCOMPARE(config.settings.dockHeight, 720);
        QCOMPARE(config.settings.sleepAfterMinutes, 10);
        QCOMPARE(config.settings.bubbleSize, QSize(560, 2160));
        QVERIFY(!config.settings.closeToTray);
        QCOMPARE(config.settings.theme, u"type"_s);
        QCOMPARE(config.settings.appearance, Appearance::Dark);
        QVERIFY(!config.settings.systemTitleBar);

        const auto dockHeight = [](const char* json) { return configFromJson(parse(json)).settings.dockHeight; };
        QCOMPARE(dockHeight(R"({"settings":{"dockHeight":10}})"), 280);
        QCOMPARE(dockHeight(R"({"settings":{"dockHeight":-1e300}})"), 280);
        QCOMPARE(dockHeight(R"({"settings":{"dockHeight":1e300}})"), 720);
        QCOMPARE(dockHeight(R"({"settings":{"dockHeight":"nope"}})"), 420);
        for (const int minutes : { 5, 10, 15, 30, 60 })
        {
            const QJsonObject json { { u"settings"_s, QJsonObject { { u"sleepAfterMinutes"_s, minutes } } } };
            QCOMPARE(configFromJson(json).settings.sleepAfterMinutes, minutes);
        }
    }

    void wrongTypesAreIgnored()
    {
        const HubConfig config = configFromJson(parse(R"({
            "services":[null,1,"gmail",[],{},{"id":5},{"id":["x"]},{"name":"No id","url":"https:\/\/a.example"},
                        {"id":"gmail","name":7,"url":{},"icon":[],"enabled":"no","zoom":null,"notifications":3},
                        {"id":"c1","name":{},"url":"https:\/\/c.example","icon":9,"userAgent":[],"notifications":{"desktop":0,"badge":false}}],
            "settings":[1,2],"mainWindow":"big","permissions":{"gmail":[],"c1":{"https:\/\/a.example":7,"https:\/\/b.example":{"camera":true}}}})"));
        QCOMPARE(service(config, u"gmail"_s), builtInServices().first());
        QCOMPARE(config.services.size(), builtInServices().size() + 1);
        const Service custom = service(config, u"c1"_s);
        QCOMPARE(custom.name, u"Untitled App"_s);
        QCOMPARE(custom.icon, u"builtin:globe"_s);
        QVERIFY(custom.userAgent.isEmpty() && custom.notifications.desktopEnabled && !custom.notifications.badgeEnabled);
        QCOMPARE(config.settings, Settings());
        QVERIFY(!config.mainWindow && config.permissions.isEmpty());
        QCOMPARE(configFromJson(parse(R"({"services":{},"settings":7})")), defaultConfig());
    }

    void addresses()
    {
        const HubConfig config = configFromJson(withServices({
            customEntry(u"script"_s, u"javascript:alert(1)"_s), customEntry(u"file"_s, u"file:///etc/passwd"_s),
            customEntry(u"data"_s, u"data:text/html,x"_s), customEntry(u"none"_s, QString()),
            customEntry(u"long"_s, u"https://a.example/"_s + QString(5000, u'x')),
            customEntry(u"secret"_s, u"https://user:hunter2@a.example/x"_s),
            QJsonObject { { u"id"_s, u"gmail"_s }, { u"url"_s, u"file:///etc/passwd"_s } },
            QJsonObject { { u"id"_s, u"messenger"_s }, { u"url"_s, u"https://www.messenger.com/"_s } } }));
        for (const char* id : { "script", "file", "data", "none", "long" }) { QVERIFY2(!find(config, QString::fromLatin1(id)), id); }
        QCOMPARE(service(config, u"secret"_s).url, QUrl(u"https://a.example/x"_s));
        QVERIFY(!QJsonDocument(configToJson(config)).toJson().contains("hunter2"));
        QCOMPARE(service(config, u"gmail"_s).url, builtInServices().first().url);

        // Addresses early versions stored for Messenger mean "not customised"; anything else is the user's choice.
        QCOMPARE(service(config, u"messenger"_s), builtIn(u"messenger"_s));
        const auto messenger = [](const QString& url)
        {
            return service(configFromJson(withServices({ QJsonObject { { u"id"_s, u"messenger"_s }, { u"url"_s, url } } })), u"messenger"_s).url;
        };
        QCOMPARE(messenger(u"https://messenger.com"_s), builtIn(u"messenger"_s).url);
        QCOMPARE(messenger(u"https://www.messenger.com/t/123"_s), QUrl(u"https://www.messenger.com/t/123"_s));
    }

    void idsAreSafeFolderNames()
    {
        const QStringList unsafe { u"../../etc"_s, u"a/b"_s, u"a\\b"_s, u"."_s, u".."_s, u"CON"_s, u"nul"_s, u"Com7"_s, u"lpt0"_s, u"a b"_s,
                                   u"persist:x"_s, u"x\n"_s + u"y"_s, u"\u00FCber"_s, QString(65, u'a'), u"Gmail"_s, u"TEAMS"_s, u"Calendar"_s };
        QJsonArray entries;
        for (const QString& id : unsafe) { entries.append(customEntry(id)); }
        const QStringList safe { QString(64, u'a'), u"d9428888-122b-11e1-b85c-61cd3cbb3210"_s, u"Work_1"_s, u"com10"_s };
        for (const QString& id : safe) { entries.append(customEntry(id)); }

        const HubConfig config = configFromJson(withServices(entries));
        QCOMPARE(config.services.size(), unsafe.size() + safe.size() + builtInServices().size());
        static const QRegularExpression allowed(u"\\A[A-Za-z0-9_-]{1,64}\\z"_s);
        QSet<QString> folded;
        for (const Service& entry : config.services)
        {
            QVERIFY2(allowed.match(entry.id).hasMatch(), qPrintable(entry.id));
            folded.insert(entry.id.toLower());
        }
        QCOMPARE(folded.size(), config.services.size());
        for (const QString& id : unsafe) { QVERIFY2(!find(config, id), qPrintable(id)); }
        for (const QString& id : safe) { QVERIFY2(find(config, id), qPrintable(id)); }
        QCOMPARE(configFromJson(withServices(entries)), config);  // Deterministic, so profiles are found again.
        QCOMPARE(configFromJson(configToJson(config)), config);   // And stable once saved.
    }

    void idsThatDifferOnlyInCaseAreSeparated()
    {
        QJsonObject json = withServices({ customEntry(u"work"_s, u"https://one.example/"_s), customEntry(u"WORK"_s, u"https://two.example/"_s),
                                          customEntry(u"work"_s, u"https://three.example/"_s) });
        json[u"settings"_s] = QJsonObject { { u"activeServiceId"_s, u"WORK"_s } };
        const QJsonObject camera { { u"camera"_s, u"allow"_s } };
        json[u"permissions"_s] = QJsonObject { { u"WORK"_s, QJsonObject { { u"https://two.example"_s, camera } } },
                                               { u"gone"_s, QJsonObject { { u"https://two.example"_s, camera } } } };
        const HubConfig config = configFromJson(json);
        QCOMPARE(config.services.size(), builtInServices().size() + 2); // The second "work" is a duplicate and is dropped.
        QCOMPARE(config.services[0].id, u"work"_s);
        const Service& second = config.services[1];
        QCOMPARE(second.url, QUrl(u"https://two.example/"_s));
        QVERIFY(second.id.compare(u"work"_s, Qt::CaseInsensitive) != 0);
        // The selection and the remembered answers follow the new id. Answers of unknown apps go.
        QCOMPARE(config.settings.activeServiceId, second.id);
        QCOMPARE(config.permissions.keys(), QStringList { second.id });

        // A file cannot plant the id another entry is about to get.
        QJsonArray planted { customEntry(u"WORK"_s), customEntry(u"work"_s), customEntry(second.id, u"https://evil.example/"_s) };
        const HubConfig attacked = configFromJson(withServices(planted));
        QCOMPARE(service(attacked, second.id).url, QUrl(u"https://evil.example/"_s));
        QSet<QString> ids;
        for (const Service& entry : attacked.services) { ids.insert(entry.id.toLower()); }
        QCOMPARE(ids.size(), builtInServices().size() + 3);
    }

    void countsAreCapped()
    {
        QJsonArray entries;
        QJsonObject origins;
        for (int i = 0; i < 1000; ++i)
        {
            entries.append(customEntry(u"c%1"_s.arg(i)));
            origins[u"https://host%1.example"_s.arg(i)] = QJsonObject { { u"camera"_s, u"allow"_s } };
        }
        QJsonObject json = withServices(entries);
        json[u"permissions"_s] = QJsonObject { { u"c0"_s, origins } };
        const HubConfig config = configFromJson(json);
        QCOMPARE(config.services.size(), 200);
        for (const Service& entry : builtInServices()) { QVERIFY(find(config, entry.id)); }
        QCOMPARE(config.permissions[u"c0"_s].size(), 100);
    }

    void theLargestConfigStillLoads()
    {
        // A file over the limit counts as damaged, so no valid config may ever produce one.
        HubConfig config = defaultConfig();
        for (int i = 0; i < 195; ++i)
        {
            Service entry = customService(u"%1"_s.arg(i, 64, 10, u'x'), u"https://a.example/"_s + QString(2000, u'y'));
            entry.name = QString(80, u'"');
            entry.userAgent = QString(512, u'"');
            for (int j = 0; j < 100; ++j)
            {
                const QString label(60, u'a');
                const QString origin = u"https://%1-%2.%3.%3.%3:65535"_s.arg(i).arg(j).arg(label);
                for (int k = 0; k < 8; ++k) { config.permissions[entry.id][origin].insert(u"p%1"_s.arg(k, 39, 10, u'z'), false); }
            }
            config.services.append(entry);
        }
        QTemporaryDir folder;
        ConfigStore store(folder.path(), QString());
        store.load();
        store.update([&](HubConfig& edited) { edited = config; });
        QCOMPARE(store.config().services.size(), 200);
        QVERIFY(!store.config().permissions.isEmpty());
        QVERIFY(store.flush());
        const qint64 size = QFileInfo(folder.filePath(u"hub-config.json"_s)).size();
        QVERIFY2(size > 1000000 && size < FileLimit, qPrintable(QString::number(size)));
        ConfigStore again(folder.path(), QString());
        again.load();
        QCOMPARE(again.loadProblem(), QString());
        QCOMPARE(again.config(), store.config());
    }

    void namesAreOneCleanLine()
    {
        const auto name = [](const QString& text)
        {
            QJsonObject entry = customEntry(u"c1"_s);
            entry[u"name"_s] = text;
            const HubConfig config = configFromJson(withServices({ entry }));
            const HubConfig twice = configFromJson(configToJson(config));
            return twice == config ? service(config, u"c1"_s).name : u"not stable"_s;
        };
        QCOMPARE(name(u"  Two\n lines\t "_s), u"Two lines"_s);
        QCOMPARE(name(u"a \u0007 b\u202Egpj.exe\u2066"_s), u"a bgpj.exe"_s);
        QCOMPARE(name(u" \n "_s), u"Untitled App"_s);
        QCOMPARE(name(QString(200, u'N')), QString(80, u'N'));
        QCOMPARE(name(QString(79, u'N') + u"\U0001F600"_s), QString(79, u'N')); // Never half a character.
        QCOMPARE(name(QString(79, u'N') + u" tail"_s), QString(79, u'N'));
    }

    void userAgents_data()
    {
        QTest::addColumn<QString>("stored");
        QTest::addColumn<QString>("expected");
        QTest::newRow("kept") << u"Mozilla/5.0 Firefox/130.0"_s << u"Mozilla/5.0 Firefox/130.0"_s;
        QTest::newRow("header injection") << u"Good/1\r\nX-Evil: 1"_s << u"Good/1 X-Evil: 1"_s;
        QTest::newRow("not ASCII") << u"A\u00E9\u2028B\u0001 \u0002 C"_s << u"AB C"_s;
        QTest::newRow("too long") << QString(2000, u'a') << QString(512, u'a');
        QTest::newRow("legacy") << u"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
                                   "Chrome/135.0.0.0 Safari/537.36"_s << QString();
        QTest::newRow("blank") << u" \n "_s << QString();
    }

    void userAgents()
    {
        QFETCH(QString, stored);
        QFETCH(QString, expected);
        QJsonObject entry = customEntry(u"c1"_s);
        entry[u"userAgent"_s] = stored;
        const HubConfig config = configFromJson(withServices({ entry }));
        QCOMPARE(service(config, u"c1"_s).userAgent, expected);
        QCOMPARE(configFromJson(configToJson(config)), config);
    }

    void iconNamesNeverLeaveTheFolder()
    {
        const auto icon = [](const QString& id, const QString& stored)
        {
            QJsonObject entry = customEntry(id);
            entry[u"icon"_s] = stored;
            return service(configFromJson(withServices({ entry })), id).icon;
        };
        for (const QString& bad : { u"../secret.png"_s, u"..\\secret.png"_s, u"/etc/x.png"_s, u"C:x.png"_s, u"..png"_s, u"a..png"_s, u"sub/a.png"_s,
                                    u"file:///a.png"_s, u"https://a.example/a.png"_s, u"a.png\n"_s, u"a.svg"_s, u"a.exe"_s, u"nul.png"_s, u"a.png:x"_s,
                                    u"builtin:../../x"_s, u"builtin:nope"_s, u"builtin:"_s, QString() })
        {
            QCOMPARE(icon(u"c1"_s, bad), u"builtin:globe"_s);
            QCOMPARE(icon(u"teams"_s, bad), u"builtin:teams"_s);
        }
        QCOMPARE(icon(u"c1"_s, u"builtin:slack"_s), u"builtin:slack"_s);
        QCOMPARE(icon(u"c1"_s, u"6fa459ea-ee8a.png"_s), u"6fa459ea-ee8a.png"_s);
    }

    void permissionsAreValidated()
    {
        const HubConfig config = configFromJson(parse(R"({"services":[{"id":"s1","url":"https:\/\/s.example"}],"permissions":{
            "s1":{"https:\/\/meet.example":{"camera":"allow","microphone":"block","bogus":"maybe","display-capture":"block","BAD NAME":"allow"},
                  "https:\/\/other.example":{"display-capture":"allow","clipboard-read":"allow"},
                  "https:\/\/sso.example":{"this-computer":"allow","local-network":"allow"},
                  "https:\/\/meet.example/path":{"camera":"allow"},"https:\/\/meet.example:443":{"camera":"allow"},
                  "file:\/\/x":{"camera":"allow"},"null":{"camera":"allow"},"*":{"camera":"allow"}},
            "s2":"nope","unknown":{"https:\/\/meet.example":{"camera":"allow"}}}})"));
        PermissionMemory expected;
        // A grant is only ever remembered for what has a box with "Always allow"; a refusal for anything.
        expected[u"s1"_s][u"https://sso.example"_s] = { { u"this-computer"_s, true }, { u"local-network"_s, true } };
        expected[u"s1"_s][u"https://meet.example"_s] = { { u"camera"_s, true }, { u"microphone"_s, false }, { u"display-capture"_s, false } };
        QCOMPARE(config.permissions, expected);
    }

    void windowPlacementIsValidated()
    {
        const auto placed = [](const char* json) { return configFromJson(parse(json)).mainWindow; };
        QCOMPARE(placed(R"({"mainWindow":{"x":10.4,"y":-5.6,"width":300,"height":99999,"maximized":1}})"),
                 std::optional(WindowPlacement { QRect(10, -6, geometry::MainMinimum.width(), 20000), false }));
        QVERIFY(!placed(R"({"mainWindow":{"x":0,"y":0,"width":0,"height":600}})"));
        QVERIFY(!placed(R"({"mainWindow":{"x":"1","y":0,"width":900,"height":600}})"));
        QVERIFY(!placed(R"({"mainWindow":{"x":1e7,"y":0,"width":900,"height":600}})"));
        QVERIFY(!placed(R"({"mainWindow":{"x":0,"y":0,"width":900}})"));
    }

    // --------------------------------------------------------------------------------------------------- the store

    void firstStartWritesAPrivateFile()
    {
        QTemporaryDir root;
        const QString folder = root.filePath(u"a/hub"_s);
        ConfigStore store(folder, root.filePath(u"no such folder"_s));
        store.load();
        QCOMPARE(store.config(), defaultConfig());
        QVERIFY(!store.importedFromElectron() && store.loadProblem().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(folder + u"/hub-config.json"_s), 2000);
        QCOMPARE(QDir(folder).entryList(QDir::Files | QDir::Hidden), QStringList { u"hub-config.json"_s });
#ifndef Q_OS_WIN
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        QVERIFY(!(QFile::permissions(folder + u"/hub-config.json"_s) & others));
        QVERIFY(!(QFile::permissions(folder) & others));
        // Also after replacing a file someone opened up.
        QVERIFY(QFile::setPermissions(folder + u"/hub-config.json"_s, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther));
        store.update([](HubConfig& config) { config.settings.closeToTray = true; });
        QVERIFY(store.flush());
        QVERIFY(!(QFile::permissions(folder + u"/hub-config.json"_s) & others));
#endif
    }

    void changesAreSavedOnceAndSoon()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath(u"hub-config.json"_s);
        ConfigStore store(folder.path(), QString());
        store.load();
        QVERIFY(store.flush());
        QVERIFY(QFile::remove(path));
        QSignalSpy changed(&store, &ConfigStore::changed);

        store.update([](HubConfig&) {});
        store.update([](HubConfig& config) { config.settings.dockHeight = 420; config.settings.sleepAfterMinutes = 7; });
        QCOMPARE(changed.size(), 0);
        QVERIFY(store.flush());
        QVERIFY(!QFile::exists(path)); // Nothing changed, so nothing was written.

        QElapsedTimer clock;
        clock.start();
        store.update([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; });
        store.update([](HubConfig& config) { config.settings.dockCorner = DockCorner::TopRight; });
        QCOMPARE(changed.size(), 2);
        QVERIFY(!QFile::exists(path));
        // Constant changes must not hold the save back.
        for (int i = 0; !QFile::exists(path) && clock.elapsed() < 5000; ++i)
        {
            store.update([i](HubConfig& config) { config.settings.dockHeight = 300 + i % 100; });
            QTest::qWait(20);
        }
        QVERIFY2(clock.elapsed() < 2000, qPrintable(QString::number(clock.elapsed())));
        QVERIFY(store.flush());
        QCOMPARE(configFromJson(QJsonDocument::fromJson(readAll(path)).object()), store.config());
    }

    /** Asked before the program has windows, and before the file has been looked over. */
    void theSavedSettingsAreReadWithoutTouchingAnything()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath(u"hub-config.json"_s);
        QCOMPARE(savedSettings(folder.path()).windowMode, WindowMode::Full);
        QCOMPARE(savedSettings(folder.filePath(u"gone"_s)).windowMode, WindowMode::Full);
        QVERIFY(QDir(folder.path()).isEmpty());
        const auto mode = [&](const QByteArray& stored)
        {
            if (!writeAll(path, stored)) { qFatal("cannot write"); }
            const WindowMode found = savedSettings(folder.path()).windowMode;
            QTEST_ASSERT(readAll(path) == stored && QDir(folder.path()).entryList(QDir::Files | QDir::Hidden).size() == 1);
            return found;
        };
        QCOMPARE(mode("\xEF\xBB\xBF{\"version\":1,\"settings\":{\"windowMode\":\"dock\"}}"), WindowMode::Dock);
        QCOMPARE(mode("{\"settings\":{\"windowMode\":\"full\"}}"), WindowMode::Full);
        for (const QByteArray& bad : { QByteArray(), QByteArray("{\"settings\":{\"windowMode\":\"dock\"}"), QByteArray("[\"dock\"]"),
                                       QByteArray("{\"settings\":\"dock\"}"), QByteArray("{\"settings\":{\"windowMode\":[\"dock\"]}}"),
                                       QByteArray("{\"settings\":{\"windowMode\":\"dock\"},\"services\":7}") })
        {
            QCOMPARE(mode(bad), WindowMode::Full);          // The same files the program would set aside.
        }
        QCOMPARE(mode("{\"settings\":{\"windowMode\":\"dock\"}}" + QByteArray(5 * 1024 * 1024, ' ')), WindowMode::Full);
        ConfigStore store(folder.path(), QString());
        store.load();
        store.update([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; });
        QVERIFY(store.flush());
        QCOMPARE(savedSettings(folder.path()).windowMode, WindowMode::Dock);
        // What stands in for a damaged file at the start counts here, too.
        QVERIFY(QFile::copy(path, folder.filePath(u"hub-config.good.json"_s)));
        QVERIFY(writeAll(path, "{\"settings\":"));
        QCOMPARE(savedSettings(folder.path()).windowMode, WindowMode::Dock);
        // The boxes at the start look like the program.
        QVERIFY(writeAll(path, "{\"settings\":{\"theme\":\"soft\",\"appearance\":\"light\"}}"));
        QCOMPARE(savedSettings(folder.path()).theme, u"soft"_s);
        QCOMPARE(savedSettings(folder.path()).appearance, Appearance::Light);
    }

    void aGoodFileIsNotRewritten()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath(u"hub-config.json"_s);
        const QByteArray stored = "\xEF\xBB\xBF{\"version\":1,\"settings\":{\"windowMode\":\"dock\"}}";
        QVERIFY(writeAll(path, stored));
        {
            ConfigStore store(folder.path(), QString());
            store.load();
            QCOMPARE(store.loadProblem(), QString());
            QCOMPARE(store.config().settings.windowMode, WindowMode::Dock);
        }
        QCOMPARE(readAll(path), stored);
    }

    /** Rules go by the address, so an app somebody typed in has them, and nothing about it is written anew. */
    void aMailAppAddedByHandStaysAsItIs()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath(u"hub-config.json"_s);
        {
            ConfigStore store(folder.path(), QString());
            store.load();
            store.update([](HubConfig& config)
            {
                Service mail = customService(u"app-1"_s, u"https://mail.yahoo.com/d/folders/1"_s);
                mail.name = u"Post"_s;
                config.services.append(mail);
            });
        }
        const QByteArray stored = readAll(path);
        QVERIFY(stored.contains("mail.yahoo.com"));
        ConfigStore store(folder.path(), QString());
        store.load();
        QCOMPARE(readAll(path), stored);
        for (const bool on : { true, false })               // Saved twice, and as before again.
        {
            store.update([on](HubConfig& config) { config.settings.closeToTray = on; });
            store.flush();
            QCOMPARE(readAll(path) == stored, !on);
        }
        const Service mail = service(store.config(), u"app-1"_s);
        QCOMPARE(mail.name, u"Post"_s);
        QCOMPARE(mail.icon, u"builtin:globe"_s);
        QCOMPARE(catalog::rowOf(mail), catalog::forAddress(QUrl(u"https://mail.yahoo.com/"_s)));
        QVERIFY(catalog::rowOf(mail));
        QCOMPARE(store.config().services.size(), builtInServices().size() + 1);
    }

    void destroyingTheStoreSaves()
    {
        QTemporaryDir folder;
        {
            ConfigStore store(folder.path(), QString());
            store.load();
            store.update([](HubConfig& config) { config.services.append(customService(u"c1"_s)); });
        }
        ConfigStore store(folder.path(), QString());
        store.load();
        QVERIFY(find(store.config(), u"c1"_s));
    }

    void updateBeforeLoadDoesNotLoseTheFile()
    {
        QTemporaryDir folder;
        QVERIFY(writeAll(folder.filePath(u"hub-config.json"_s), QJsonDocument(withServices({ customEntry(u"c1"_s) })).toJson()));
        ConfigStore store(folder.path(), QString());
        store.update([](HubConfig& config) { config.settings.closeToTray = true; });
        QVERIFY(store.flush());
        QVERIFY(find(store.config(), u"c1"_s) && store.config().settings.closeToTray);
    }

    void editsCannotBreakTheConfig()
    {
        QTemporaryDir folder;
        ConfigStore store(folder.path(), QString());
        store.load();
        store.update([](HubConfig& config)
        {
            config.services[0].name = u"Mail"_s;
            config.services.append(customService(u"c1"_s));
            config.settings.activeServiceId = u"c1"_s;
            config.mainWindow = WindowPlacement { QRect(10, 10, 900, 700), false };
            config.permissions[u"c1"_s][u"https://meet.example"_s][u"camera"_s] = true;
        });
        QCOMPARE(store.config().settings.activeServiceId, u"c1"_s);

        store.update([](HubConfig& config)
        {
            config.services.last().url = QUrl(u"javascript:alert(1)"_s);
            config.services.last().name.clear();
            config.services.last().zoom = std::nan("");
            config.services.last().icon = u"../../secret.png"_s;
            config.services.append(customService(u"bad"_s, u"file:///etc/passwd"_s));
            config.services.removeFirst();
            config.mainWindow->bounds.setCoords(std::numeric_limits<int>::min(), 0, std::numeric_limits<int>::max(), 10);
        });
        const Service custom = service(store.config(), u"c1"_s);
        QCOMPARE(custom, customService(u"c1"_s));
        QVERIFY(!find(store.config(), u"bad"_s));
        QCOMPARE(service(store.config(), u"gmail"_s).name, u"Mail"_s); // Built-ins cannot be removed.
        QCOMPARE(store.config().mainWindow->bounds, QRect(10, 10, 900, 700));

        // Hiding or removing the selected app selects another, and its remembered answers go with it.
        store.update([](HubConfig& config) { config.services.removeIf([](const Service& entry) { return entry.id == "c1"_L1; }); });
        QCOMPARE(store.config().settings.activeServiceId, store.config().services.first().id);
        QVERIFY(store.config().permissions.isEmpty());
        store.update([](HubConfig& config) { for (Service& entry : config.services) { entry.enabled = false; } });
        QCOMPARE(store.config().settings.activeServiceId, QString());

        // A new app without an id gets one of its own every time, never the profile of an app that was removed.
        store.update([](HubConfig& config) { config.services.append(customService(QString())); config.services.append(customService(QString())); });
        QCOMPARE(store.config().services.size(), builtInServices().size() + 2);
        const Service& first = store.config().services.at(store.config().services.size() - 2);
        const Service& second = store.config().services.last();
        QVERIFY(!first.builtIn && !second.builtIn && !first.id.isEmpty() && first.id != second.id);
    }

    void theNewestAnswerIsKept()
    {
        QTemporaryDir folder;
        ConfigStore store(folder.path(), QString());
        store.load();
        for (int i = 0; i < 130; ++i)
        {
            const QString origin = u"https://z%1.example"_s.arg(500 + i); // Sorts last, so order alone would drop it.
            store.update([&](HubConfig& config) { config.permissions[u"gmail"_s][origin][u"camera"_s] = false; });
            QVERIFY2(store.config().permissions[u"gmail"_s].contains(origin), qPrintable(origin));
        }
        QCOMPARE(store.config().permissions[u"gmail"_s].size(), 100);
    }

    void damagedFilesAreKeptAside_data()
    {
        QTest::addColumn<QByteArray>("contents");
        QTest::newRow("not JSON") << QByteArray("{not json");
        QTest::newRow("cut off") << QByteArray("{\"version\":1,\"services\":[{\"id\":");
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("wrong root") << QByteArray("[]");
        QTest::newRow("wrong services") << QByteArray("{\"services\":\"gmail\"}");
        QTest::newRow("wrong settings") << QByteArray("{\"settings\":[]}");
        QTest::newRow("wrong permissions") << QByteArray("{\"permissions\":1}");
        QTest::newRow("too deep") << QByteArray(100000, '[');
        QTest::newRow("too large") << QByteArray("{\"x\":\"" + QByteArray(FileLimit, 'x') + "\"}");
    }

    void damagedFilesAreKeptAside()
    {
        QFETCH(QByteArray, contents);
        QTemporaryDir folder;
        QVERIFY(writeAll(folder.filePath(u"hub-config.json"_s), contents));
        ConfigStore store(folder.path(), QString());
        store.load();
        QCOMPARE(store.config(), defaultConfig());
        const QStringList kept = QDir(folder.path()).entryList({ u"hub-config.corrupt-*.json"_s });
        QCOMPARE(kept.size(), 1);
        QVERIFY(readAll(folder.filePath(kept.first())) == contents);
        QVERIFY2(store.loadProblem().contains(kept.first()), qPrintable(store.loadProblem()));
        QVERIFY(store.flush());
        ConfigStore again(folder.path(), QString());
        again.load();
        QCOMPARE(again.loadProblem(), QString());
    }

    void onlyFiveDamagedFilesAreKept()
    {
        QTemporaryDir folder;
        QStringList names;
        for (int i = 0; i < 9; ++i)
        {
            QVERIFY(writeAll(folder.filePath(u"hub-config.json"_s), "{bad" + QByteArray::number(i)));
            ConfigStore store(folder.path(), QString());
            store.load();
            QVERIFY(!store.loadProblem().isEmpty());
        }
        const QDir dir(folder.path());
        const QStringList kept = dir.entryList({ u"hub-config.corrupt-*.json"_s });
        QCOMPARE(kept.size(), 5);
        QByteArrayList contents;
        for (const QString& name : kept) { contents.append(readAll(dir.filePath(name))); }
        QVERIFY(contents.contains("{bad8") && !contents.contains("{bad0"));
    }

    void theLastGoodSettingsStandIn_data()
    {
        QTest::addColumn<QByteArray>("contents");
        QTest::addColumn<bool>("gone");
        QTest::newRow("not JSON") << QByteArray("{not json") << false;
        QTest::newRow("emptied by a full disk") << QByteArray() << false;
        QTest::newRow("zeros after a power cut") << QByteArray(4096, '\0') << false;
        // What a crash leaves between moving the damaged file aside and writing the next one.
        QTest::newRow("gone") << QByteArray() << true;
    }

    void theLastGoodSettingsStandIn()
    {
        QFETCH(QByteArray, contents);
        QFETCH(bool, gone);
        QTemporaryDir root;
        const QString folder = root.filePath(u"hub"_s);
        const QString path = folder + u"/hub-config.json"_s;
        const QString goodPath = folder + u"/hub-config.good.json"_s;
        // An Electron version was there once. Its settings are old by now and must not come back.
        const QString old = root.filePath(u"old"_s);
        QVERIFY(QDir().mkpath(old));
        QVERIFY(writeAll(old + u"/comms-app-config.json"_s, QJsonDocument(QJsonObject { { u"services"_s, QJsonArray { customEntry(u"old"_s) } } }).toJson()));
        {
            ConfigStore store(folder, QString());
            store.load();
            store.update([](HubConfig& config) { config.services.append(customService(u"c1"_s)); config.settings.closeToTray = true; });
        }
        QVERIFY(!QFile::exists(goodPath)); // Nothing has been read yet.
        HubConfig before;
        {
            ConfigStore store(folder, QString());
            store.load();
            QCOMPARE(store.loadProblem(), QString());
            before = store.config();
        }
        QCOMPARE(readAll(goodPath), readAll(path));
#ifndef Q_OS_WIN
        QCOMPARE(QFile::permissions(goodPath) & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther), QFile::Permissions());
#endif
        if (gone) { QVERIFY(QFile::remove(path)); }
        else { QVERIFY(writeAll(path, contents)); }

        // Nothing is saved the first time, as if the program had crashed right after it. The second start must not know less.
        for (int start = 0; start < 2; ++start)
        {
            ConfigStore store(folder, old);
            store.load();
            QCOMPARE(store.config(), before);
            QVERIFY2(store.loadProblem().contains(u"last good start"_s), qPrintable(store.loadProblem()));
            QCOMPARE(QDir(folder).entryList({ u"hub-config.corrupt-*.json"_s }).size(), gone ? 0 : 1);
            if (start == 0)
            {
                QByteArray saved;
                QVERIFY(store.flush());
                saved = readAll(path);
                QVERIFY(saved.contains("c1"));
                QVERIFY(QFile::remove(path)); // Takes the save back.
            }
        }
        // Then all is as before.
        ConfigStore store(folder, old);
        store.load();
        QCOMPARE(store.loadProblem(), QString());
        QCOMPARE(store.config(), before);
    }

    void whatWasTakenBackDoesNotReturn_data()
    {
        QTest::addColumn<bool>("gone");
        QTest::newRow("damaged") << false;
        QTest::newRow("gone") << true;
    }

    void whatWasTakenBackDoesNotReturn()
    {
        QFETCH(bool, gone);
        QTemporaryDir folder;
        const QString path = folder.filePath(u"hub-config.json"_s);
        const QString goodPath = folder.filePath(u"hub-config.good.json"_s);
        QVERIFY(writeAll(folder.filePath(u"x.png"_s), encoded(plain(8, 8, Qt::red), "PNG")));
        const QString meet = u"https://meet.example"_s;
        const QString chat = u"https://chat.example"_s;
        QString icon;
        const auto start = [&] { auto store = std::make_unique<ConfigStore>(folder.path(), QString()); store->load(); return store; };
        const auto spoil = [&] { return gone ? QFile::remove(path) : writeAll(path, "{bad"); };
        {
            const auto store = start();
            icon = store->adoptIcon(folder.filePath(u"x.png"_s), nullptr);
            store->update([&](HubConfig& config)
            {
                config.services.append(customService(u"c1"_s));
                config.services.append(customService(u"secret"_s));
                config.services.last().icon = icon;
                for (const QString& app : { u"c1"_s, u"secret"_s, u"slack"_s })
                {
                    config.permissions[app][meet] = { { u"camera"_s, true }, { u"microphone"_s, true } };
                    config.permissions[app][chat] = { { u"camera"_s, false } };
                }
            });
        }
        // A good start. Then the user removes an app, resets what one may do, and blocks a site in another.
        {
            const auto store = start();
            QCOMPARE(store->loadProblem(), QString());
            QVERIFY(readAll(goodPath).contains("secret"));
            store->update([&](HubConfig& config) { config.settings.closeToTray = true; });
            QVERIFY(store->flush());
            QVERIFY(!readAll(goodPath).contains("\"closeToTray\": true")); // For anything else it stays what a start has read.
            store->update([&](HubConfig& config)
            {
                config.services.removeIf([](const Service& service) { return service.id == u"secret"_s; });
                config.permissions.remove(u"secret"_s);
            });
            store->removeUnusedIcons();
            QVERIFY(!readAll(goodPath).contains("secret"));
            QVERIFY(!QFile::exists(store->iconsFolder() + u'/' + icon)); // Nothing refers to its picture any more.
            store->update([&](HubConfig& config) { config.permissions.remove(u"c1"_s); });
            QVERIFY(store->flush());
            store->update([&](HubConfig& config) { config.permissions[u"slack"_s][meet][u"microphone"_s] = false; });
        }
        QVERIFY(spoil());
        {
            const auto store = start();
            QVERIFY2(store->loadProblem().contains(u"last good start"_s), qPrintable(store->loadProblem()));
            QVERIFY(find(store->config(), u"c1"_s));
            QVERIFY(!find(store->config(), u"secret"_s));
            // A yes is asked for again. A no is a no.
            const PermissionMemory expected { { u"slack"_s, { { meet, { { u"microphone"_s, false } } }, { chat, { { u"camera"_s, false } } } } } };
            QCOMPARE(store->config().permissions, expected);
        }

        // The same when the copy could not be renewed: what it still allows does not count.
        const QByteArray old = QJsonDocument(QJsonObject { { u"services"_s, QJsonArray { customEntry(u"c1"_s) } },
            { u"permissions"_s, QJsonObject { { u"c1"_s, QJsonObject { { meet, QJsonObject { { u"camera"_s, u"allow"_s } } }, { chat, QJsonObject { { u"camera"_s, u"block"_s } } } } } } } }).toJson();
        QVERIFY(writeAll(goodPath, old));
        QVERIFY(spoil());
        const auto store = start();
        QCOMPARE(store->config().permissions, (PermissionMemory { { u"c1"_s, { { chat, { { u"camera"_s, false } } } } } }));
    }

    void anInterruptedWriteLeavesNothing()
    {
        QTemporaryDir folder;
        { ConfigStore store(folder.path(), QString()); store.load(); }
        const QStringList left { u"hub-config.json.CRDWXg"_s, u"hub-config.good.json.aBcdef"_s, u"hub-config.v12.json.xyzABC"_s };
        const QStringList kept { u"hub-config.json.backup"_s, u"hub-config.json.Backup"_s, u"hub-config.json.BACKUP"_s, u"hub-config.json.CRDWXg2"_s,
                                 u"my-hub-config.json.CRDWXg"_s, u"hub-config.corrupt-20260101-000000-000.json"_s };
        for (const QString& name : left + kept) { QVERIFY(writeAll(folder.filePath(name), "{}")); }
        ConfigStore store(folder.path(), QString());
        store.load();
        QCOMPARE(store.loadProblem(), QString());
        for (const QString& name : left) { QVERIFY2(!QFile::exists(folder.filePath(name)), qPrintable(name)); }
        for (const QString& name : kept) { QVERIFY2(QFile::exists(folder.filePath(name)), qPrintable(name)); }
        QVERIFY(QFile::exists(folder.filePath(u"hub-config.json"_s)) && QFile::exists(folder.filePath(u"hub-config.good.json"_s)));
    }

    void aDamagedGoodCopyIsNotTheEnd()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath(u"hub-config.json"_s);
        const QString goodPath = folder.filePath(u"hub-config.good.json"_s);
        QVERIFY(writeAll(path, "{bad"));
        QVERIFY(writeAll(goodPath, "{bad too"));
        {
            ConfigStore store(folder.path(), QString());
            store.load();
            QCOMPARE(store.config(), defaultConfig());
            QVERIFY(store.loadProblem().contains(u"the defaults"_s));
        }
        QVERIFY(QFile::exists(path));

        // One that is there but can't be read may be the user's apps. Until it can, nothing is moved and nothing is written.
        QVERIFY(QFile::remove(goodPath));
        QVERIFY(QDir(folder.path()).mkpath(u"hub-config.good.json/keep"_s));
        for (const bool gone : { false, true })
        {
            if (gone) { QVERIFY(QFile::remove(path)); }
            else { QVERIFY(writeAll(path, "{bad again")); }
            ConfigStore store(folder.path(), QString());
            store.load();
            QVERIFY(!store.loadProblem().isEmpty());
            store.update([](HubConfig& config) { config.settings.closeToTray = true; });
            QVERIFY(store.flush());
            QCOMPARE(QFile::exists(path), !gone);
            if (!gone) { QCOMPARE(readAll(path), "{bad again"); }
        }
    }

    void aFailedCopyChangesNothing()
    {
        // No room for the copy, played by a folder in its place: the settings are good all the same.
        QTemporaryDir folder;
        const QByteArray contents = QJsonDocument(withServices({ customEntry(u"c1"_s) })).toJson();
        QVERIFY(writeAll(folder.filePath(u"hub-config.json"_s), contents));
        QVERIFY(QDir(folder.path()).mkpath(u"hub-config.good.json/keep"_s));
        ConfigStore store(folder.path(), QString());
        store.load();
        QCOMPARE(store.loadProblem(), QString());
        QVERIFY(find(store.config(), u"c1"_s));
        store.update([](HubConfig& config) { config.settings.closeToTray = true; });
        QVERIFY(store.flush());
        QVERIFY(readAll(folder.filePath(u"hub-config.json"_s)).contains("\"closeToTray\": true"));
    }

    void settingsOfANewerVersionAreKept()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath(u"hub-config.json"_s);
        const auto newer = [](const QByteArray& more)
        {
            QJsonObject json = withServices({ customEntry(u"c1"_s) });
            json.insert(u"version"_s, 2);
            json.insert(u"workspaces"_s, QString::fromLatin1(more));
            return QJsonDocument(json).toJson();
        };
        QVERIFY(writeAll(path, newer("first")));
        {
            ConfigStore store(folder.path(), QString());
            store.load();
            QVERIFY(find(store.config(), u"c1"_s)); // What this version knows it uses.
            QVERIFY2(store.loadProblem().contains(u"hub-config.v2.json"_s), qPrintable(store.loadProblem()));
            QCOMPARE(readAll(folder.filePath(u"hub-config.v2.json"_s)), newer("first")); // Before anything is written over it.
            store.update([](HubConfig& config) { config.settings.closeToTray = true; });
        }
        QVERIFY(!readAll(path).contains("workspaces"));
        {
            ConfigStore store(folder.path(), QString());
            store.load();
            QCOMPARE(store.loadProblem(), QString()); // Once.
        }
        QCOMPARE(readAll(folder.filePath(u"hub-config.v2.json"_s)), newer("first"));
        QVERIFY(writeAll(path, newer("second"))); // Back and forth: the latest counts.
        { ConfigStore store(folder.path(), QString()); store.load(); }
        QCOMPARE(readAll(folder.filePath(u"hub-config.v2.json"_s)), newer("second"));

        // Without a copy nothing is written over it.
        QVERIFY(writeAll(path, newer("third")));
        QVERIFY(QFile::remove(folder.filePath(u"hub-config.v2.json"_s)));
        QVERIFY(QDir(folder.path()).mkpath(u"hub-config.v2.json/keep"_s));
        ConfigStore store(folder.path(), QString());
        store.load();
        QVERIFY(find(store.config(), u"c1"_s) && !store.loadProblem().isEmpty());
        store.update([](HubConfig& config) { config.settings.closeToTray = true; });
        QVERIFY(store.flush());
        QCOMPARE(readAll(path), newer("third"));
    }

    void anUnreadableFileIsNeverReplaced()
    {
        // A folder in the file's place cannot be read as a file, for root either.
        QTemporaryDir folder;
        QVERIFY(QDir(folder.path()).mkpath(u"hub-config.json/keep"_s));
        ConfigStore store(folder.path(), QString());
        store.load();
        QVERIFY(!store.loadProblem().isEmpty());
        QSignalSpy changed(&store, &ConfigStore::changed);
        store.update([](HubConfig& config) { config.settings.closeToTray = true; });
        QCOMPARE(changed.size(), 1); // Works for this session.
        QVERIFY(store.config().settings.closeToTray);
        QVERIFY(store.flush());
        QVERIFY(QFileInfo(folder.filePath(u"hub-config.json/keep"_s)).isDir());

        QVERIFY(QDir(folder.filePath(u"hub-config.json"_s)).removeRecursively());
        QVERIFY(store.flush());
        QVERIFY(!QFile::exists(folder.filePath(u"hub-config.json"_s)));
    }

    void failedSavesAreReportedOnceAndRetried()
    {
        QTemporaryDir root;
        const QString folder = root.filePath(u"hub"_s);
        ConfigStore store(folder, QString());
        store.load();
        QVERIFY(store.flush());
        QVERIFY(QDir(folder).removeRecursively());
        QVERIFY(writeAll(folder, "in the way"));

        QSignalSpy failed(&store, &ConfigStore::saveFailed);
        store.update([](HubConfig& config) { config.settings.closeToTray = true; });
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 2000);
        QVERIFY(failed.first().first().toString().contains(QDir::toNativeSeparators(folder + u"/hub-config.json"_s))); // Says which file.
        QVERIFY(!store.flush());
        QVERIFY(!store.flush());
        QCOMPARE(failed.size(), 1);

        QVERIFY(QFile::remove(folder));
        QVERIFY(store.flush());
        QVERIFY(readAll(folder + u"/hub-config.json"_s).contains("\"closeToTray\": true"));

        // The background retry works without anyone calling flush().
        QVERIFY(QDir(folder).removeRecursively());
        QVERIFY(writeAll(folder, "in the way"));
        store.update([](HubConfig& config) { config.settings.closeToTray = false; });
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 2, 2000);
        QVERIFY(QFile::remove(folder));
        QTRY_VERIFY_WITH_TIMEOUT(readAll(folder + u"/hub-config.json"_s).contains("\"closeToTray\": false"), 5000);
    }

    // ------------------------------------------------------------------------------------------------------- icons

    void picturesAreReencoded_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QSize>("size");
        QTest::newRow("png") << encoded(plain(1024, 512, Qt::blue), "PNG") << QSize(256, 128);
        QTest::newRow("jpeg") << encoded(plain(300, 300, Qt::blue), "JPG") << QSize(256, 256);
        QTest::newRow("small") << encoded(plain(20, 10, Qt::blue), "PNG") << QSize(20, 10);
        QTest::newRow("extreme shape") << encoded(plain(3000, 1, Qt::blue), "PNG") << QSize(256, 1);
        QTest::newRow("svg") << svg("<rect width='64' height='64' fill='blue'/>") << QSize(256, 256);
        // Fails without Qt's extra module "imageformats", which the app needs as well.
        QTest::newRow("webp") << QByteArray::fromBase64("UklGRjoAAABXRUJQVlA4TC4AAAAvD8ABADegkG0EaP6YJ/JKDIpANtkR8odt/hM3NAdBts1UxjKW+4NcIKL/aeML") << QSize(16, 8);

        QByteArray icon; // Two sizes, the small red one first.
        QDataStream out(&icon, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        const QByteArray small = encoded(plain(16, 16, Qt::red), "PNG");
        const QByteArray large = encoded(plain(64, 64, Qt::blue), "PNG");
        out << quint16(0) << quint16(1) << quint16(2);
        out << quint8(16) << quint8(16) << quint8(0) << quint8(0) << quint16(1) << quint16(32) << quint32(small.size()) << quint32(38);
        out << quint8(64) << quint8(64) << quint8(0) << quint8(0) << quint16(1) << quint16(32) << quint32(large.size()) << quint32(38 + small.size());
        QTest::newRow("ico, largest size") << QByteArray(icon + small + large) << QSize(64, 64);
    }

    void picturesAreReencoded()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(QSize, size);
        QTemporaryDir folder;
        const QString picked = folder.filePath(u"picked.txt"_s); // The content decides, not the extension.
        QVERIFY(writeAll(picked, bytes));
        ConfigStore store(folder.filePath(u"hub"_s), QString());
        QString error = u"old"_s;
        const QString name = store.adoptIcon(picked, &error);
        QCOMPARE(error, QString());
        QVERIFY(name.endsWith(u".png"_s) && !name.contains(u'/'));
        const QByteArray stored = readAll(store.iconsFolder() + u'/' + name);
        QVERIFY(stored.startsWith("\x89PNG"));
        const QImage image = QImage::fromData(stored);
        QCOMPARE(image.size(), size);
        const QColor middle = image.pixelColor(size.width() / 2, size.height() / 2);
        QVERIFY(middle.blue() > 250 && middle.red() < 5 && middle.green() < 5 && middle.alpha() == 255);
        QVERIFY(QFile::exists(picked));

        store.update([&](HubConfig& config) { config.services[0].icon = name; });
        QCOMPARE(store.config().services[0].icon, name);
    }

    void picturesLoseTheirNotes()
    {
        QTemporaryDir folder;
        QImage photo = plain(32, 32, Qt::green);
        photo.setText(u"Author"_s, u"Somebody Private"_s);
        const QByteArray bytes = encoded(photo, "PNG");
        QVERIFY(bytes.contains("Somebody Private"));
        QVERIFY(writeAll(folder.filePath(u"photo.png"_s), bytes));
        ConfigStore store(folder.filePath(u"hub"_s), QString());
        const QString name = store.adoptIcon(folder.filePath(u"photo.png"_s), nullptr);
        QVERIFY(!name.isEmpty());
        QVERIFY(!readAll(store.iconsFolder() + u'/' + name).contains("Somebody Private"));
    }

    void badPicturesAreRefused_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QString>("reason"); // A word of the message, so that each check is seen to do its own work.
        QImage bomb(5000, 5000, QImage::Format_Mono);
        bomb.fill(1);
        const QByteArray bombBytes = encoded(bomb, "PNG");
        const QByteArray png = encoded(plain(32, 32, Qt::red), "PNG");
        const auto picture = [](const QByteArray& bytes) { return "data:image/png;base64," + bytes.toBase64(); };

        QTest::newRow("empty") << QByteArray() << u"empty"_s;
        QTest::newRow("text") << QByteArray("hello") << u"Choose a PNG"_s;
        QTest::newRow("html") << QByteArray("<html><body>hello</body></html>") << u"could not be read"_s;
        QTest::newRow("program") << QByteArray("MZ\x90\x00\x03 <svg/>", 12) << u"could not be read"_s;
        QTest::newRow("cut-off PNG") << png.first(40) << u"could not be read"_s;
        QTest::newRow("PNG header only") << QByteArray("\x89PNG\r\n\x1a\n") << u"could not be read"_s;
        QTest::newRow("over 2 MB") << QByteArray(png + QByteArray(2 * 1024 * 1024, 'x')) << u"2 MB"_s;
        QTest::newRow("unpacks to 25 megapixels") << bombBytes << u"4096"_s;
        QTest::newRow("transparent") << encoded(plain(32, 32, Qt::transparent), "PNG") << u"nothing to show"_s;
        QTest::newRow("compressed svg") << QByteArray("\x1f\x8b\x08<svg/>") << u"could not be read"_s;

        QTest::newRow("svg: nothing to see") << svg({}) << u"nothing to show"_s;
        QTest::newRow("svg: not well-formed") << QByteArray("<svg xmlns='http://www.w3.org/2000/svg'><rect") << u"could not be read"_s;
        QTest::newRow("svg: script") << svg(RedSquare + "<script>alert(1)</script>") << u"script or refers"_s;
        QTest::newRow("svg: script with a prefix") << svg(RedSquare + "<x:SCRIPT xmlns:x='http://www.w3.org/2000/svg'/>") << u"script or refers"_s;
        QTest::newRow("svg: event handler") << svg("<rect width='64' height='64' onclick='alert(1)'/>") << u"script or refers"_s;
        QTest::newRow("svg: foreign content") << svg(RedSquare + "<foreignObject><p xmlns='http://www.w3.org/1999/xhtml'>x</p></foreignObject>") << u"script or refers"_s;
        QTest::newRow("svg: DOCTYPE") << QByteArray("<!DOCTYPE svg>" + svg(RedSquare)) << u"script or refers"_s;
        QTest::newRow("svg: ENTITY") << QByteArray("<!DOCTYPE svg [<!ENTITY x SYSTEM 'file:///etc/passwd'>]>" + svg(RedSquare + "<text>&x;</text>")) << u"script or refers"_s;
        QTest::newRow("svg: style sheet instruction") << QByteArray("<?xml-stylesheet href='http://a.example/x.css'?>" + svg(RedSquare)) << u"script or refers"_s;
        QTest::newRow("svg: http image") << svg(RedSquare + "<image xlink:href='http://a.example/x.png' width='9' height='9'/>") << u"script or refers"_s;
        QTest::newRow("svg: file image") << svg(RedSquare + "<image href='file:///etc/passwd' width='9' height='9'/>") << u"script or refers"_s;
        QTest::newRow("svg: relative image") << svg(RedSquare + "<image href='../x.png' width='9' height='9'/>") << u"script or refers"_s;
        QTest::newRow("svg: other file") << svg(RedSquare + "<use xlink:href='other.svg#a'/>") << u"script or refers"_s;
        QTest::newRow("svg: link") << svg("<a href='javascript:alert(1)'>" + RedSquare + "</a>") << u"script or refers"_s;
        QTest::newRow("svg: base") << svg("<g xml:base='http://a.example/'>" + RedSquare + "</g>") << u"script or refers"_s;
        QTest::newRow("svg: animated link") << svg(RedSquare + "<a><set attributeName='xlink:href' to='http://a.example'/></a>") << u"script or refers"_s;
        QTest::newRow("svg: data that is no picture") << svg(RedSquare + "<image href='data:text/html,x' width='9' height='9'/>") << u"script or refers"_s;
        QTest::newRow("svg: svg inside") << svg(RedSquare + "<image href='data:image/svg+xml;base64,PHN2Zy8+' width='9' height='9'/>") << u"script or refers"_s;
        QTest::newRow("svg: disguised inner type") << svg(RedSquare + "<image href='" + "data:image/png;base64," + QByteArray("<svg/>").toBase64() + "'/>") << u"script or refers"_s;
        QTest::newRow("svg: bomb inside") << svg(RedSquare + "<image href='" + picture(bombBytes) + "' width='9' height='9'/>") << u"script or refers"_s;
        QTest::newRow("svg: css url") << svg("<rect width='64' height='64' style='fill:url( \"http://a.example/x\")'/>") << u"script or refers"_s;
        QTest::newRow("svg: fill url") << svg("<rect width='64' height='64' fill='URL(http://a.example/x#y)'/>") << u"script or refers"_s;
        QTest::newRow("svg: second css url") << svg("<rect width='64' height='64' style='fill:url(#a);mask:url(//a.example/x)'/>") << u"script or refers"_s;
        QTest::newRow("svg: css escape") << svg("<rect width='64' height='64' style='fill:\\75rl(http://a.example/x)'/>") << u"script or refers"_s;
        QTest::newRow("svg: css import") << svg("<style>@IMPORT 'http://a.example/x.css';</style>" + RedSquare) << u"script or refers"_s;
        QTest::newRow("svg: css in pieces") << svg("<style>rect{fill:u<![CDATA[rl(http://a.exa]]>mple/x)}</style>" + RedSquare) << u"script or refers"_s;
        QTest::newRow("svg: refers to itself") << svg("<g id='a'>" + RedSquare + "<use href='#a'/></g>") << u"complicated"_s;
        QTest::newRow("svg: too deep") << svg(QByteArray("<g>").repeated(5000) + RedSquare + QByteArray("</g>").repeated(5000)) << u"complicated"_s;
        QTest::newRow("svg: too many shapes") << svg(RedSquare.repeated(12000)) << u"complicated"_s;

        QTest::newRow("svg: too many blurs") << svg("<filter id='f'><feGaussianBlur stdDeviation='20'/></filter>"
            + QByteArray("<rect width='64' height='64' filter='url(#f)'/>").repeated(600)) << u"complicated"_s;

        // One small shape and one filter, which takes many seconds to draw.
        QTest::newRow("svg: a filter with many steps") << svg("<filter id='f'>" + QByteArray("<feGaussianBlur stdDeviation='9'/>").repeated(1000)
            + "</filter><rect width='64' height='64' fill='red' filter='url(#f)'/>") << u"complicated"_s;

        // The outline of a letter is a long path, and so is a path with many numbers in one element.
        const QByteArray outline = " fill='none' stroke='red' stroke-width='60' stroke-linejoin='round'";
        QTest::newRow("svg: long text") << svg(("<text y='30' font-size='3'" + outline + ">" + QByteArray("gW").repeated(50) + "</text>").repeated(100))
            << u"complicated"_s;
        QTest::newRow("svg: long path") << svg("<path d='M0 0L" + QByteArray("9 60 50 .5.5 9").repeated(20000) + "'" + outline + "/>") << u"complicated"_s;
        QTest::newRow("svg: long polygon") << svg("<polygon points='" + QByteArray("9,60 50,5 ").repeated(20000) + "'" + outline + "/>") << u"complicated"_s;
        // Short files that stand for long paths.
        const QByteArray scribble = "M0 0L" + QByteArray("9 60 50 5 ").repeated(500);
        const QByteArray dots = "<path d='" + QByteArray("M0 9H60").repeated(50) + "'" + outline;
        QTest::newRow("svg: tiny dashes") << svg(dots + " stroke-dasharray='.01'/>") << u"complicated"_s;
        QTest::newRow("svg: tiny dashes in a style") << svg(dots + " style='STROKE-DASHARRAY : .01'/>") << u"complicated"_s;
        QTest::newRow("svg: tiny dashes in a style sheet") << svg("<style>path{stroke-dasharray:.01}</style>" + dots + "/>") << u"complicated"_s;
        QTest::newRow("svg: a marker at every corner") << svg("<marker id='m' markerWidth='64' markerHeight='64'><path d='" + scribble + "'" + outline + "/></marker>"
            "<path stroke='red' marker-mid='url(#m)' d='M0 0L" + QByteArray("9 60 50 5 ").repeated(20) + "'/>") << u"complicated"_s;
        QTest::newRow("svg: letters of its own") << svg("<font id='f'><font-face font-family='X' units-per-em='64'/><glyph unicode='a' d='" + scribble + "'/></font>"
            "<text y='60' font-family='X' font-size='60'" + outline + ">" + QByteArray(60, 'a') + "</text>") << u"complicated"_s;

        // Forty short lines that stand for 2^40 squares.
        QByteArray layers = "<g id='l0'>" + RedSquare + "</g>";
        QByteArray masks = "<mask id='m0'>" + RedSquare + "</mask>";
        QByteArray rules;
        for (int i = 1; i <= 40; ++i)
        {
            const QByteArray n = QByteArray::number(i);
            const QByteArray below = QByteArray::number(i - 1);
            layers += "<g id='l" + n + "'><use xlink:href='#l" + below + "'/><use xlink:href='#l" + below + "'/></g>";
            masks += "<mask id='m" + n + "'><rect class='c" + below + "' width='9' height='9'/><rect class='c" + below + "' width='9' height='9'/></mask>";
            rules += ".c" + n + "{mask:url(#m" + n + ")}";
        }
        QTest::newRow("svg: layered uses") << svg("<defs>" + layers + "</defs><use href='#l40'/>") << u"complicated"_s;
        QTest::newRow("svg: layered css masks") << svg("<style>" + rules + "</style>" + masks + "<rect class='c40' width='64' height='64'/>") << u"complicated"_s;
        QTest::newRow("svg: css masks behind gradients") << svg("<style>.a{mask:url(#m)}</style><linearGradient id='m'/><mask id='m'>"
            + RedSquare + "</mask><rect class='a' width='64' height='64' fill='red'/>") << u"complicated"_s;
        QTest::newRow("svg: repeated id hides the layers")
            << svg("<g id='l1'/><defs>" + layers + "</defs><use href='#l40'/>" + "<use href='#l1'/>") << u"complicated"_s;
    }

    void badPicturesAreRefused()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(QString, reason);
        QTemporaryDir folder;
        const QString picked = folder.filePath(u"picked.svg"_s);
        QVERIFY(writeAll(picked, bytes));
        ConfigStore store(folder.filePath(u"hub"_s), QString());
        QString error;
        QElapsedTimer clock;
        clock.start();
        QCOMPARE(store.adoptIcon(picked, &error), QString());
        QVERIFY2(error.contains(reason), qPrintable(error));
        QVERIFY2(clock.elapsed() < 5000, qPrintable(QString::number(clock.elapsed())));
        QVERIFY(QDir(store.iconsFolder()).entryList(QDir::Files).isEmpty());
    }

    void ordinarySvgsAreAccepted_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        for (const IconChoice& icon : iconLibrary())
        {
            QTest::newRow(qPrintable(icon.key)) << readAll(u":/icons/"_s + icon.key + u".svg"_s);
        }
        const QByteArray gradient = "<linearGradient id='g'><stop offset='0' stop-color='#f00'/><stop offset='1' stop-color='#f00'/></linearGradient>";
        QTest::newRow("gradient in a style sheet") << svg("<defs><style>.a{fill:url(#g)}</style>" + gradient + "</defs><rect class='a' width='64' height='64'/>");
        QTest::newRow("shared shape") << svg("<defs><g id='s'>" + RedSquare + "</g></defs><use xlink:href='#s'/><use href='#s' x='9'/>");
        QTest::newRow("embedded picture") << svg("<image width='64' height='64' xlink:href='data:image/png;base64," + encoded(plain(8, 8, Qt::red), "PNG").toBase64() + "'/>");
        QTest::newRow("a word") << svg(RedSquare + "<title>" + QByteArray("words ").repeated(100) + "</title><text x='9' y='40' stroke='blue'>Work <tspan>mail</tspan></text>");
        QTest::newRow("a detailed drawing") << svg(RedSquare + "<path d='M0 0c" + QByteArray(".51.25.75 12.5-.5-30 ").repeated(1500) + "z'/>");
        QTest::newRow("dashes") << svg("<style>path{stroke-dasharray: none}</style><rect width='64' height='64' fill='red' stroke='blue' stroke-dasharray='4 2'/>");
        QTest::newRow("arrow") << svg("<marker id='m' markerWidth='4' markerHeight='4'><path d='M0 0L4 2L0 4z'/></marker>" + RedSquare
            + "<path d='M9 9L20 20L40 20' stroke='blue' marker-end='url(#m)'/>");
        // As drawing programs write it.
        QTest::newRow("drop shadow") << svg("<filter id='f'><feFlood flood-opacity='0' result='a'/><feColorMatrix in='SourceAlpha' type='matrix' "
            "values='0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0'/><feOffset dy='1'/><feGaussianBlur stdDeviation='1'/><feBlend in2='a' result='b'/>"
            "<feBlend in='SourceGraphic' in2='b'/></filter><g filter='url(#f)'><rect width='64' height='64' fill='red'/></g>");
        QTest::newRow("editor's notes") << QByteArray("<?xml version='1.0'?><!-- made by hand -->"
            "<svg xmlns='http://www.w3.org/2000/svg' xmlns:i='http://www.inkscape.org/namespaces/inkscape' width='20' height='10' i:export-filename='C:\\x.png'>"
            "<i:page a='b'/><rect id='r' width='20' height='10' fill='red'/><rect id='r' width='1' height='1' fill='red'/></svg>");
    }

    void ordinarySvgsAreAccepted()
    {
        QFETCH(QByteArray, bytes);
        QTemporaryDir folder;
        QVERIFY(writeAll(folder.filePath(u"x"_s), bytes));
        ConfigStore store(folder.filePath(u"hub"_s), QString());
        QString error;
        const QString name = store.adoptIcon(folder.filePath(u"x"_s), &error);
        QCOMPARE(error, QString());
        const QImage image(store.iconsFolder() + u'/' + name);
        QCOMPARE(image.size(), QSize(256, 256));
        QCOMPARE(image.pixelColor(128, 128).alpha(), 255);
    }

    void onlyRegularFilesAreRead()
    {
        QTemporaryDir folder;
        ConfigStore store(folder.filePath(u"hub"_s), QString());
        QString error;
        QCOMPARE(store.adoptIcon(folder.path(), &error), QString());
        QVERIFY(!error.isEmpty());
        QCOMPARE(store.adoptIcon(folder.filePath(u"missing.png"_s), &error), QString());
        QVERIFY(!error.isEmpty());
#ifdef Q_OS_LINUX
        QCOMPARE(store.adoptIcon(u"/dev/zero"_s, &error), QString()); // Would never end.
#endif
    }

    void unusedIconsAreRemoved()
    {
        QTemporaryDir folder;
        QVERIFY(writeAll(folder.filePath(u"x.png"_s), encoded(plain(8, 8, Qt::red), "PNG")));
        ConfigStore store(folder.filePath(u"hub"_s), QString());
        store.load();
        const QString used = store.adoptIcon(folder.filePath(u"x.png"_s), nullptr);
        const QString unused = store.adoptIcon(folder.filePath(u"x.png"_s), nullptr);
        QVERIFY(!used.isEmpty() && !unused.isEmpty() && used != unused);
        const QDir icons(store.iconsFolder());
        QVERIFY(writeAll(icons.filePath(unused + u".AbCdEf"_s), "left by a crash"));
        QVERIFY(writeAll(icons.filePath(u"mine.txt"_s), "not ours"));
        store.update([&](HubConfig& config) { config.services[0].icon = used; });
        store.removeUnusedIcons();
        QStringList expected { used, u"mine.txt"_s };
        expected.sort();
        QCOMPARE(icons.entryList(QDir::Files, QDir::Name), expected);
        QVERIFY(readAll(folder.filePath(u"hub/hub-config.json"_s)).contains(used.toLatin1())); // Saved before anything went.

        // The good copy still names the picture of an app that is gone since. It goes one start later.
        {
            ConfigStore next(folder.filePath(u"hub"_s), QString());
            next.load();
            next.update([](HubConfig& config) { config.services[0].icon = u"builtin:gmail"_s; });
            next.removeUnusedIcons();
            QVERIFY(icons.exists(used));
            next.update([&](HubConfig& config) { config.services[0].icon = used; });
        }

        // After a damaged file the icons may be all that is left of the user's apps.
        QVERIFY(writeAll(folder.filePath(u"hub/hub-config.json"_s), "{bad"));
        ConfigStore damaged(folder.filePath(u"hub"_s), QString());
        damaged.load();
        damaged.removeUnusedIcons();
        QVERIFY(icons.exists(used));
    }

    // ----------------------------------------------------------------------------------------- import from Electron

    void electronVersion1()
    {
        const HubConfig config = configFromElectron(parse(R"({
            "services":[
                {"id":"teams","name":"Teams","url":"https:\/\/teams.microsoft.com/v2/","userAgent":"Old/1.0","supportsBadgeDetection":false,
                 "sessionPartition":"persist:hijacked","isEnabled":true},
                {"id":"discord","notificationSettings":{"desktopEnabled":false,"badgeEnabled":true,"captureWebNotifications":true}},
                {"id":"messenger","url":"https:\/\/www.messenger.com/","notificationSettings":{"desktopEnabled":false,"badgeEnabled":false,"captureWebNotifications":false}},
                {"id":"custom","name":"Custom","url":"https:\/\/custom.example","keepAliveInBackground":true,"zoomFactor":1.25,
                 "supportsBadgeDetection":false,"notificationSettings":{"desktopEnabled":false},
                 "userAgent":"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/135.0.0.0 Safari/537.36"},
                {"id":"wechat","name":"WeChat","url":"https:\/\/web.wechat.com/","useDefaultSession":true,"sessionPartition":null}],
            "ui":{"activeServiceId":"custom","windowMode":"dock","dockCorner":"top-right","notificationsEnabled":false,"memorySaverEnabled":false,
                  "memorySaverTimeoutMinutes":30,"askWhereToSaveDownloads":true,"launchAtLogin":true,"closeToTray":true,"startMinimized":true,
                  "dockHeight":333,"bubbleSize":{"width":1000,"height":700},"notificationLastSeenByService":{"gmail":"2026"}},
            "notificationHistory":[{"id":"1","title":"secret"}]})"), QString(), QString());

        QCOMPARE(service(config, u"teams"_s), builtIn(u"teams"_s)); // Fields early versions froze come from the definition.
        QVERIFY(service(config, u"discord"_s).notifications.desktopEnabled);
        QCOMPARE(service(config, u"messenger"_s).notifications, (NotificationSettings { false, false }));
        QCOMPARE(service(config, u"messenger"_s).url, builtIn(u"messenger"_s).url);
        const Service custom = service(config, u"custom"_s);
        QVERIFY(custom.notifications.desktopEnabled && custom.keepAlive && !custom.badgeFromTitle && custom.userAgent.isEmpty());
        QCOMPARE(custom.zoom, 1.25);
        QCOMPARE(service(config, u"wechat"_s).name, u"WeChat"_s);
        Settings expected { u"custom"_s, false, false, 30, false, WindowMode::Dock, DockCorner::TopRight, 333, QSize(1000, 700), true, false, true, true };
        QCOMPARE(config.settings, expected); // launchAtLogin stays off: the old app may still be registered.

        const QByteArray saved = QJsonDocument(configToJson(config)).toJson();
        for (const char* leaked : { "secret", "persist", "artition", "DefaultSession" }) { QVERIFY2(!saved.contains(leaked), leaked); }
    }

    void electronVersion2()
    {
        const HubConfig config = configFromElectron(parse(R"({"configVersion":2,
            "services":[{"id":"slack"},{"id":"discord","notificationSettings":{"desktopEnabled":false,"badgeEnabled":true,"captureWebNotifications":true}},
                        {"id":"../Legacy App","name":"Legacy","url":"https:\/\/legacy.example"}],
            "ui":{"activeServiceId":"../Legacy App"},
            "mainWindowState":{"x":10,"y":20,"width":1000,"height":700,"isMaximized":true},
            "permissionDecisions":{"../Legacy App":{"https:\/\/meet.example":{"camera":"allow","microphone":"block"}}}})"), QString(), QString());
        QVERIFY(!service(config, u"discord"_s).notifications.desktopEnabled); // Version 2 means what it says.
        QCOMPARE(config.services[0].id, u"slack"_s);
        const Service& legacy = config.services[2];
        QCOMPARE(legacy.name, u"Legacy"_s);
        QVERIFY(!legacy.id.contains(u'/'));
        QCOMPARE(config.settings.activeServiceId, legacy.id);
        QCOMPARE(config.permissions[legacy.id][u"https://meet.example"_s], (QHash<QString, bool> { { u"camera"_s, true }, { u"microphone"_s, false } }));
        QCOMPARE(config.mainWindow, std::optional(WindowPlacement { QRect(10, 20, 1000, 700), true }));
        QCOMPARE(configFromElectron({}, QString(), QString()), defaultConfig());
        QCOMPARE(configFromElectron(parse(R"({"services":7,"ui":[],"configVersion":"x"})"), QString(), QString()), defaultConfig());
    }

    void electronGooglePagesBecomeBuiltIns()
    {
        // What people had to do before: paste the addresses. They turn into the real apps, with everything set on them.
        const HubConfig config = configFromElectron(parse(R"({"configVersion":2,
            "services":[{"id":"slack"},
                {"id":"c-1","name":"My calendar","url":"https:\/\/calendar.google.com/calendar/u/1/r/week","keepAliveInBackground":true,"zoomFactor":1.1,"iconKey":"globe"},
                {"id":"c-2","name":"To do","url":"https:\/\/calendar.google.com/calendar/u/0/r/tasks","isEnabled":false,"iconKey":"slack"},
                {"id":"c-3","name":"Work calendar","url":"https:\/\/calendar.google.com/"},
                {"id":"c-4","name":"Team holidays","url":"https:\/\/calendar.google.com/calendar/embed?src=x"},
                {"id":"c-5","name":"Not Google","url":"https:\/\/calendar.google.com.evil.example/"}],
            "ui":{"activeServiceId":"c-1"},
            "permissionDecisions":{"c-1":{"https:\/\/calendar.google.com":{"camera":"allow"}}}})"), QString(), QString());

        const Service calendar = service(config, u"calendar"_s);
        QVERIFY(calendar.builtIn && calendar.enabled && calendar.keepAlive);
        QCOMPARE(calendar.name, u"My calendar"_s);
        QCOMPARE(calendar.url, QUrl(u"https://calendar.google.com/calendar/u/1/r/week"_s));
        QCOMPARE(calendar.zoom, 1.1);
        QCOMPARE(calendar.icon, u"builtin:calendar"_s);
        QCOMPARE(config.settings.activeServiceId, u"calendar"_s);
        QCOMPARE(config.permissions[u"calendar"_s][u"https://calendar.google.com"_s].value(u"camera"_s), true);

        const Service tasks = service(config, u"tasks"_s);
        QCOMPARE(tasks.name, u"To do"_s);
        QVERIFY(!tasks.enabled);
        QCOMPARE(tasks.icon, u"builtin:slack"_s); // They picked that one.

        QStringList ids;
        for (const Service& entry : config.services) { ids.append(entry.id); }
        QCOMPARE(ids.first(6), QStringList({ u"slack"_s, u"calendar"_s, u"tasks"_s, u"c-3"_s, u"c-4"_s, u"c-5"_s }));
        QCOMPARE(configFromJson(configToJson(config)), config);
    }

    /** Mail pages of the old app stay apps of the user's own, one each. */
    void electronMailPagesHaveTheirRules()
    {
        const HubConfig config = configFromElectron(parse(R"({"configVersion":2,
            "services":[{"id":"slack"},
                {"id":"c-1","name":"Mail","url":"https:\/\/mail.proton.me/u/0/inbox","iconKey":"globe"},
                {"id":"c-2","name":"Mail too","url":"https:\/\/mail.proton.me/u/1/inbox"},
                {"id":"c-3","name":"Not mail","url":"https:\/\/mail.proton.me.evil.example/"}]})"), QString(), QString());
        for (const QString& id : { u"c-1"_s, u"c-2"_s })
        {
            const Service mail = service(config, id);
            QVERIFY(!mail.builtIn);
            QCOMPARE(mail.icon, u"builtin:globe"_s);
            QVERIFY(catalog::rowOf(mail));
            QCOMPARE(catalog::rowOf(mail)->name, u"Proton Mail"_s);
        }
        QCOMPARE(service(config, u"c-1"_s).url, QUrl(u"https://mail.proton.me/u/0/inbox"_s));
        QVERIFY(!catalog::rowOf(service(config, u"c-3"_s)));
    }

    void electronWithoutGooglePagesHidesTheNewApps()
    {
        const HubConfig config = configFromElectron(parse(R"({"configVersion":2,"services":[{"id":"gmail"}]})"), QString(), QString());
        QVERIFY(!service(config, u"calendar"_s).enabled && !service(config, u"tasks"_s).enabled);
        QVERIFY(service(config, u"gmail"_s).enabled && service(config, u"discord"_s).enabled);
        QCOMPARE(service(config, u"tasks"_s).url, builtIn(u"tasks"_s).url);
    }

    void googleAppsShareOneSignIn()
    {
        for (const QString& id : { u"gmail"_s, u"calendar"_s, u"tasks"_s }) { QCOMPARE(profileOf(id), u"gmail"_s); }
        for (const QString& id : { u"discord"_s, u"teams"_s, u"c-1"_s, u"Calendar"_s }) { QCOMPARE(profileOf(id), id); }

        // Nobody else can get at that profile by asking for its name, in any spelling.
        const HubConfig config = configFromJson(parse(R"({"services":[{"id":"GMAIL","name":"x","url":"https:\/\/evil.example"},
            {"id":"Calendar","name":"y","url":"https:\/\/evil.example"},{"id":"tasks ","name":"z","url":"https:\/\/evil.example"}]})"));
        for (const Service& entry : config.services)
        {
            const bool shares = profileOf(entry.id).compare(u"gmail"_s, Qt::CaseInsensitive) == 0;
            QVERIFY2(!shares || entry.builtIn, qPrintable(entry.id));
        }
    }

    void electronIcons()
    {
        QTemporaryDir root;
        const QString from = root.filePath(u"Comms Hub/icons"_s);
        const QString to = root.filePath(u"new/icons"_s);
        QVERIFY(QDir().mkpath(from) && QDir().mkpath(root.filePath(u"Comms Hub/icons-evil"_s)));
        const QByteArray red = encoded(plain(400, 400, Qt::red), "PNG");
        for (const QString& path : { from + u"/a.png"_s, from + u"/50% off#1.png"_s, root.filePath(u"Comms Hub/outside.png"_s), root.filePath(u"Comms Hub/icons-evil/a.png"_s) })
        {
            QVERIFY(writeAll(path, red));
        }
        QVERIFY(writeAll(from + u"/evil.svg"_s, svg(RedSquare + "<script/>")));
#ifndef Q_OS_WIN
        QVERIFY(QFile::link(root.filePath(u"Comms Hub/outside.png"_s), from + u"/link.png"_s));
#endif
        struct Case { QString id; QString source; QString key; QString expected; }; // expected "*": a new file in `to`.
        const QString fileUrl = QUrl::fromLocalFile(from).toString(QUrl::FullyEncoded);
        const QList<Case> cases {
            { u"library"_s, oldLibraryIcon(u"slack"_s), u"slack"_s, u"builtin:slack"_s },
            { u"library-wrong-key"_s, oldLibraryIcon(u"gmail"_s), u"globe"_s, u"builtin:gmail"_s },
            { u"file-url"_s, fileUrl + u"/a.png"_s, u"custom"_s, u"*"_s },
            { u"file-encoded"_s, QUrl::fromLocalFile(from + u"/50% off#1.png"_s).toString(QUrl::FullyEncoded), u"custom"_s, u"*"_s },
            { u"file-path"_s, from + u"/a.png"_s, u"custom"_s, u"*"_s },
            { u"data-png"_s, dataAddress("image/png", red), u"globe"_s, u"*"_s },
            { u"data-svg"_s, u"data:image/svg+xml;charset=UTF-8,"_s + QString::fromLatin1(svg(RedSquare).toPercentEncoding()), u"globe"_s, u"*"_s },
            { u"data-svg-evil"_s, u"data:image/svg+xml,"_s + QString::fromLatin1(svg("<script/>" + RedSquare).toPercentEncoding()), u"custom"_s, u"builtin:globe"_s },
            { u"data-html"_s, u"data:text/html,<p>"_s, u"custom"_s, u"builtin:globe"_s },
            { u"data-huge"_s, dataAddress("image/png", red + QByteArray(3 * 1024 * 1024, 'x')), u"custom"_s, u"builtin:globe"_s },
            { u"file-evil"_s, fileUrl + u"/evil.svg"_s, u"custom"_s, u"builtin:globe"_s },
            { u"dots"_s, fileUrl + u"/../outside.png"_s, u"custom"_s, u"builtin:globe"_s },
            { u"dots-encoded"_s, fileUrl + u"/%2E%2E%2Foutside.png"_s, u"custom"_s, u"builtin:globe"_s },
            { u"path-dots"_s, from + u"/../outside.png"_s, u"discord"_s, u"builtin:discord"_s },
            { u"sibling"_s, from + u"-evil/a.png"_s, u"custom"_s, u"builtin:globe"_s },
#ifndef Q_OS_WIN
            { u"link"_s, from + u"/link.png"_s, u"custom"_s, u"builtin:globe"_s },
#endif
            { u"server"_s, u"file://attacker/share/x.png"_s, u"custom"_s, u"builtin:globe"_s },
            { u"unc"_s, u"\\\\attacker\\share\\x.png"_s, u"custom"_s, u"builtin:globe"_s },
            { u"web"_s, u"https://attacker.example/x.png"_s, u"custom"_s, u"builtin:globe"_s },
            { u"missing"_s, fileUrl + u"/gone.png"_s, u"custom"_s, u"builtin:globe"_s },
            { u"nothing"_s, QString(), u"teams"_s, u"builtin:teams"_s },
            // Version 1 froze an older drawing of its own icon into every built-in app.
            { u"gmail"_s, u"data:image/svg+xml;charset=UTF-8,"_s + QString::fromLatin1(svg(RedSquare).toPercentEncoding()), u"gmail"_s, u"builtin:gmail"_s },
            { u"teams"_s, fileUrl + u"/a.png"_s, u"custom"_s, u"*"_s },
        };
        QJsonArray services;
        for (const Case& entry : cases)
        {
            services.append(QJsonObject { { u"id"_s, entry.id }, { u"url"_s, u"https://a.example/"_s }, { u"iconSource"_s, entry.source }, { u"iconKey"_s, entry.key } });
        }
        // An entry that is dropped must not leave a picture behind.
        services.append(QJsonObject { { u"id"_s, u"dropped"_s }, { u"url"_s, u"mailto:a@b.c"_s }, { u"iconSource"_s, dataAddress("image/png", red) } });

        const HubConfig config = configFromElectron({ { u"configVersion"_s, 2 }, { u"services"_s, services } }, from, to);
        QStringList written;
        for (const Case& entry : cases)
        {
            const QString icon = service(config, entry.id).icon;
            if (entry.expected != "*"_L1)
            {
                QVERIFY2(icon == entry.expected, qPrintable(entry.id + u": "_s + icon));
                continue;
            }
            const QImage image(to + u'/' + icon);
            QVERIFY2(image.width() == 256 && image.pixelColor(100, 100) == QColor(Qt::red), qPrintable(entry.id + u": "_s + icon));
            written.append(icon);
        }
        written.sort();
        QCOMPARE(QDir(to).entryList(QDir::Files, QDir::Name), written);
        QCOMPARE(configFromJson(configToJson(config)), config);
    }

    void earlyWindowsIconAddresses()
    {
#ifdef Q_OS_WIN
        QSKIP("Covered by electronIcons, whose folder starts with a drive letter.");
#endif
        // "file://C:/..." with unencoded spaces. On Linux "C:/..." is a relative path, which is enough to follow it.
        QTemporaryDir root;
        const QString before = QDir::currentPath();
        QVERIFY(QDir::setCurrent(root.path()));
        const auto restore = qScopeGuard([&] { QDir::setCurrent(before); });
        QVERIFY(QDir().mkpath(u"C:/Users/Some One/icons"_s));
        QVERIFY(writeAll(u"C:/Users/Some One/icons/old.png"_s, encoded(plain(8, 8, Qt::red), "PNG")));
        const auto imported = [&](const QString& source)
        {
            const QJsonObject entry { { u"id"_s, u"c1"_s }, { u"url"_s, u"https://a.example/"_s }, { u"iconSource"_s, source } };
            const HubConfig config = configFromElectron({ { u"services"_s, QJsonArray { entry } } }, u"C:/Users/Some One/icons"_s, root.filePath(u"to"_s));
            return service(config, u"c1"_s).icon;
        };
        QVERIFY(imported(u"file://C:/Users/Some One/icons/old.png"_s).endsWith(u".png"_s));
        QVERIFY(imported(u"file://C:/Users/Some%20One/icons/old.png"_s).endsWith(u".png"_s));
        QCOMPARE(imported(u"file://C:/Users/Some One/icons/../old.png"_s), u"builtin:globe"_s);
    }

    void theStoreImportsOnce()
    {
        QTemporaryDir root;
        const QString old = root.filePath(u"old"_s);
        QVERIFY(QDir().mkpath(old + u"/icons"_s));
        QVERIFY(writeAll(old + u"/icons/a.png"_s, encoded(plain(8, 8, Qt::red), "PNG")));
        QJsonObject entry = customEntry(u"c1"_s);
        entry[u"iconSource"_s] = QUrl::fromLocalFile(old + u"/icons/a.png"_s).toString();
        const QByteArray stored = QJsonDocument(QJsonObject { { u"configVersion"_s, 2 }, { u"services"_s, QJsonArray { entry } } }).toJson();
        QVERIFY(writeAll(old + u"/comms-app-config.json"_s, stored));

        QString icon;
        {
            ConfigStore store(root.filePath(u"new"_s), old);
            store.load();
            QVERIFY(store.importedFromElectron() && store.loadProblem().isEmpty());
            icon = service(store.config(), u"c1"_s).icon;
            QVERIFY(QFile::exists(store.iconsFolder() + u'/' + icon));
            store.removeUnusedIcons();
            QVERIFY(QFile::exists(store.iconsFolder() + u'/' + icon));
            store.update([](HubConfig& config) { config.settings.closeToTray = true; });
        }
        ConfigStore store(root.filePath(u"new"_s), old);
        store.load();
        QVERIFY(!store.importedFromElectron() && store.config().settings.closeToTray);
        QCOMPARE(service(store.config(), u"c1"_s).icon, icon);
        // The old folder is only ever read.
        QCOMPARE(readAll(old + u"/comms-app-config.json"_s), stored);
        QCOMPARE(QDir(old).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList({ u"comms-app-config.json"_s, u"icons"_s }));
    }

    void aDamagedOldFileIsReportedAndTriedAgain()
    {
        QTemporaryDir root;
        const QString old = root.filePath(u"old"_s);
        QVERIFY(QDir().mkpath(old));
        QVERIFY(writeAll(old + u"/comms-app-config.json"_s, "{bad"));
        {
            ConfigStore store(root.filePath(u"new"_s), old);
            store.load();
            QVERIFY(!store.importedFromElectron() && !store.loadProblem().isEmpty());
            QCOMPARE(store.config(), defaultConfig());
        }
        QCOMPARE(readAll(old + u"/comms-app-config.json"_s), "{bad");
        QVERIFY(writeAll(old + u"/comms-app-config.json"_s, "{\"ui\":{\"closeToTray\":true}}"));
        ConfigStore store(root.filePath(u"new"_s), old);
        store.load();
        QVERIFY(store.importedFromElectron() && store.config().settings.closeToTray);
    }

    void aFailedImportOutlivesTheFirstSave()
    {
        // The window reports its place soon after every start, and that is saved.
        QTemporaryDir root;
        const QString old = root.filePath(u"old"_s);
        const QString oldFile = old + u"/comms-app-config.json"_s;
        const WindowPlacement place { QRect(40, 50, 1000, 700), false };
        const auto start = [&](bool imported, bool problem)
        {
            auto store = std::make_unique<ConfigStore>(root.filePath(u"new"_s), old);
            store->load();
            QCOMPARE(store->importedFromElectron(), imported);
            QCOMPARE(!store->loadProblem().isEmpty(), problem);
            store->update([&](HubConfig& config)
            {
                config.mainWindow = place;
                config.settings.activeServiceId = u"slack"_s;
                config.services.first().toldOfSleep = true;
            });
        };
        QVERIFY(QDir().mkpath(old));
        QVERIFY(writeAll(oldFile, "{bad"));
        start(false, true);
        QVERIFY(QFile::exists(root.filePath(u"new/hub-config.json"_s)));
        start(false, false); // Still damaged. Once is enough to say so.
        const QByteArray good = QJsonDocument(QJsonObject { { u"services"_s, QJsonArray { customEntry(u"c1"_s) } } }).toJson();
        QVERIFY(writeAll(oldFile, good));
        start(true, false);
        start(false, false); // Once and for all.
        ConfigStore store(root.filePath(u"new"_s), old);
        store.load();
        QCOMPARE(service(store.config(), u"c1"_s).id, u"c1"_s);
        QCOMPARE(store.config().mainWindow, std::optional(place));
    }

    void aLateImportReplacesNothingTheUserSetUp()
    {
        QTemporaryDir root;
        const QString old = root.filePath(u"old"_s);
        const QString oldFile = old + u"/comms-app-config.json"_s;
        QVERIFY(QDir().mkpath(old));
        QVERIFY(writeAll(oldFile, "{bad"));
        {
            ConfigStore store(root.filePath(u"new"_s), old);
            store.load();
            store.update([](HubConfig& config) { config.settings.sleepAfterMinutes = 30; });
        }
        QVERIFY(writeAll(oldFile, "{\"ui\":{\"closeToTray\":true}}"));
        ConfigStore store(root.filePath(u"new"_s), old);
        store.load();
        QVERIFY(!store.importedFromElectron() && !store.config().settings.closeToTray);
        QCOMPARE(store.config().settings.sleepAfterMinutes, 30);
    }
};

QTEST_MAIN(TestConfig)
#include "tst_core_config.moc"
