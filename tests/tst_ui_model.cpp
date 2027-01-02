/**
 * @file tst_ui_model.cpp
 * @brief What the interface says and in which order, without a single widget: panel, rail, menus and messages.
 */
#include "core/ConfigStore.h"
#include "ui/Format.h"
#include "ui/PanelModel.h"
#include "ui/RailModel.h"
#include "ui/Words.h"
#include "ui_preview.h"

#include <QTest>
#include <QTextDocument>

#include <algorithm>

using namespace hub;
using preview::Application;

namespace
{

constexpr qint64 Mega = 1024 * 1024;

panel::Content contentOf(const HubSnapshot& snapshot)
{
    panel::Model model({ { QStringLiteral("Type"), QStringLiteral("type") }, { QStringLiteral("Other"), QStringLiteral("other") } });
    model.update(snapshot);
    return model.content();
}

QStringList idsOf(const panel::Group* group)
{
    QStringList ids;
    if (group) { for (const panel::Item& item : group->items) { ids.append(item.id); } }
    return ids;
}

QStringList groupsOf(const panel::Section& section)
{
    QStringList ids;
    for (const panel::Group& group : section.groups) { ids.append(group.id); }
    return ids;
}

ServiceRow& find(HubSnapshot& snapshot, const char* id)
{
    const auto found = std::ranges::find_if(snapshot.services, [id](const ServiceRow& row) { return row.service.id == QLatin1String(id); });
    if (found == snapshot.services.end()) { qFatal("no such app"); }
    return *found;
}

} // namespace

class TestUiModel : public QObject
{
    Q_OBJECT

private slots:
    void formatsNumbersAndNames()
    {
        QCOMPARE(format::megabytes(-1), -1);
        QCOMPARE(format::megabytes(0), 0);
        QCOMPARE(format::megabytes(210 * Mega), 210);
        QCOMPARE(format::megabytes(1434 * Mega), 1434); // Never GB: figures compare by their length.
        QCOMPARE(format::count(150), QStringLiteral("150"));
        QCOMPARE(format::stepZoom(1.0, 1), 1.1);
        QCOMPARE(format::stepZoom(2.0, 1), 2.0);
        QCOMPARE(format::stepZoom(0.5, -1), 0.5);
        QCOMPARE(panel::stepDockHeight(420, 1), 440);
        QCOMPARE(panel::stepDockHeight(433, 1), 440);
        QCOMPARE(panel::stepDockHeight(433, -1), 420);
        QCOMPARE(panel::stepDockHeight(720, 1), 720);
        QCOMPARE(panel::stepDockHeight(280, -1), 280);

        QCOMPARE(words::savedFile(QStringLiteral("a.txt"), QStringLiteral("files.example")),
                 QStringLiteral("a.txt\nFrom files.example. Click to show it in its folder."));
        QCOMPARE(words::savedFile(QStringLiteral("a.txt"), {}), QStringLiteral("a.txt\nClick to show it in its folder."));

        // Text from a page: no line breaks, no direction tricks, no mnemonics, no markup.
        QCOMPARE(format::singleLine(QStringLiteral("  a\r\n\tb\u202Ec\u2066 ")), QStringLiteral("a bc"));
        QCOMPARE(format::singleLine(QString(1000, u'x'), 10).size(), 10);
        QCOMPARE(format::menuText(QStringLiteral("R&D")), QStringLiteral("R&&D"));
        QCOMPARE(format::toolTip(QStringLiteral("A & B")), QStringLiteral("A & B"));
        // A word longer than the tooltip is wide can be broken, but not between a letter and its accent.
        const QString word(50, u'n');
        const QString broken = format::toolTip(word);
        QCOMPARE(broken.count(QChar(0x200b)), 2);
        QCOMPARE(QString(broken).remove(QChar(0x200b)), word);
        const QString accents = format::toolTip(QStringLiteral("e\u0301").repeated(30));
        QCOMPARE(accents.indexOf(QChar(0x200b)), 40);
        const QString words = QStringLiteral("several words none of which is long at all, whatever the line");
        QCOMPARE(format::toolTip(words), words);
        // Qt takes this one for markup too, and would then turn the numbers into the character that writes backwards.
        for (const char* text : { "&lt; &#8238;abc", "a &lt; b & c", "&lt;b" })
        {
            const QString tip = format::toolTip(QString::fromLatin1(text));
            QTextDocument shown;
            shown.setHtml(tip);
            QCOMPARE(Qt::mightBeRichText(tip) ? shown.toPlainText() : tip, QString::fromLatin1(text));
        }
        const QString hostile = format::toolTip(QStringLiteral("<img src=x>&"));
        QVERIFY(Qt::mightBeRichText(hostile));
        QVERIFY(hostile.contains(QStringLiteral("&lt;img src=x&gt;&amp;")));
        QVERIFY(!hostile.contains(QStringLiteral("<img")));

        // The end of a long name decides whose site it is, so the front goes. Look-alike letters show.
        QVERIFY(format::shortHost(QUrl(QStringLiteral("https://g\u043Eogle.com/signin"))).startsWith(QStringLiteral("xn--")));
        const QString cut = format::shortHost(QUrl(QStringLiteral("https://accounts.google.com.sign-in.evil.example/")), 24);
        QVERIFY2(cut.startsWith(u'…') && cut.endsWith(QStringLiteral("evil.example")) && cut.size() <= 25, qPrintable(cut));
    }

    void reorderingKeepsHiddenAppsInTheirSlots()
    {
        const HubSnapshot snapshot = preview::sample(); // messenger, third, is hidden
        QCOMPARE(format::moveAmongVisible(snapshot, QStringLiteral("discord"), 1).value().join(u','),
                 QStringLiteral("gmail,slack,messenger,discord,teams,app-1,app-2"));
        QVERIFY(!format::moveAmongVisible(snapshot, QStringLiteral("gmail"), -1));
        QVERIFY(!format::moveAmongVisible(snapshot, QStringLiteral("app-2"), 1));
        QVERIFY(!format::moveAmongVisible(snapshot, QStringLiteral("messenger"), 1));
        QCOMPARE(format::drop(snapshot, QStringLiteral("app-2"), QStringLiteral("gmail")).value().ids.join(u','),
                 QStringLiteral("app-2,gmail,messenger,discord,slack,teams,app-1"));
        QVERIFY(!format::drop(snapshot, QStringLiteral("gmail"), QStringLiteral("gmail")));
        QVERIFY(!format::drop(snapshot, QStringLiteral("gmail"), QStringLiteral("discord")));
    }

    /** A step goes past the whole of a folder, and never out of one's own. What the folder shows is the sum of its apps. */
    void aFolderStandsAmongTheApps()
    {
        HubSnapshot snapshot = preview::sample();           // Messenger, third, is hidden.
        const QString folder = QStringLiteral("folder:1"), slack = QStringLiteral("slack"), teams = QStringLiteral("teams"), wiki = QStringLiteral("app-1");
        snapshot.folders = { { folder, {}, false, { slack, teams, wiki } } };
        const auto moved = [&](const QString& id, int direction) { return format::moveAmongVisible(snapshot, id, direction).value_or(QStringList()).join(u','); };
        QCOMPARE(moved(QStringLiteral("discord"), 1), QStringLiteral("gmail,slack,messenger,teams,app-1,discord,app-2"));
        QCOMPARE(moved(QStringLiteral("app-2"), -1), QStringLiteral("gmail,discord,messenger,app-2,slack,teams,app-1"));
        QCOMPARE(moved(folder, -1), QStringLiteral("gmail,slack,messenger,teams,app-1,discord,app-2"));
        QCOMPARE(moved(teams, -1), QStringLiteral("gmail,discord,messenger,teams,slack,app-1,app-2"));
        QCOMPARE(moved(slack, -1), QString());
        QCOMPARE(moved(wiki, 1), QString());

        const int unread = rail::unread(snapshot);
        QVector<rail::Tile> tiles = rail::tiles(snapshot);
        QCOMPARE(tiles.size(), 4);
        QCOMPARE(tiles[2].unread, 3);
        QVERIFY(tiles[2].trouble && !tiles[2].open && !tiles[2].resting);
        QCOMPARE(tiles[2].tip, QStringLiteral("Slack, Teams, Team wiki"));
        QVERIFY(tiles[2].description.startsWith(QStringLiteral("Slack, Teams, Team wiki, folder, closed, 3 apps, 3 unread, Team wiki: ")));
        snapshot.folders[0].name = QStringLiteral("Work");
        snapshot.folders[0].isOpen = true;
        tiles = rail::tiles(snapshot);
        QCOMPARE(tiles.size(), 7);
        QCOMPARE(tiles[2].description, QStringLiteral("Work, folder, open, 3 apps"));
        QVERIFY(tiles[2].badge.isEmpty() && !tiles[2].trouble);
        QCOMPARE(rail::unread(snapshot), unread);
    }

    /** Its button is in the rail like an app's, and that is all it has of one. */
    void anotherProgramStandsAmongTheApps()
    {
        Application app;
        HubSnapshot& snapshot = app.snapshot;               // Gmail, Discord, Messenger (hidden), Slack, Teams, Team wiki, Calendar
        QCOMPARE(contentOf(snapshot).findGroup(QStringLiteral("apps.programs")), nullptr);
        const QString id = QStringLiteral("program:wechat");
        const int unread = rail::unread(snapshot);
        snapshot.programs = { { QStringLiteral("wechat"), 2 } };
        QCOMPARE(format::railIds(snapshot).join(u','), QStringLiteral("gmail,discord,program:wechat,slack,teams,app-1,app-2"));

        const QVector<rail::Tile> tiles = rail::tiles(snapshot);
        QCOMPARE(tiles.size(), 7);
        const rail::Tile& tile = tiles.at(2);
        QVERIFY(tile.isProgram && tile.badge.isEmpty() && !tile.open && !tile.resting && !tile.loading && !tile.trouble);
        QCOMPARE(tile.service.id, id);
        QVERIFY(tile.service.url.isEmpty());
        QCOMPARE(tile.description, QStringLiteral("WeChat: opens its own window"));
        QCOMPARE(std::ranges::count_if(tiles, &rail::Tile::isProgram), 1);
        QCOMPARE(rail::unread(snapshot), unread);

        // Nothing about sleep, alerts, permissions or an address.
        QStringList menu;
        for (const rail::MenuEntry& entry : rail::menu(snapshot, id))
        {
            menu.append(entry.text);
            if (!entry.text.isEmpty() && entry.entries.empty()) { QVERIFY(entry.enabled && panel::perform(entry.action, snapshot, app)); }
        }
        QCOMPARE(menu, QStringList({ QStringLiteral("Open WeChat"), QString(), QStringLiteral("Put into a folder"), QStringLiteral("Remove") }));
        QCOMPARE(app.calls, QStringList({ QStringLiteral("open program:wechat"), QStringLiteral("drop program:wechat") }));
        snapshot.programs = { { QStringLiteral("wechat"), 2 } };

        // It is moved like the others, and they past it. The hidden one keeps its place.
        QCOMPARE(format::moveAmongVisible(snapshot, id, 1).value().join(u','), QStringLiteral("gmail,discord,slack,messenger,program:wechat,teams,app-1,app-2"));
        QCOMPARE(format::moveAmongVisible(snapshot, QStringLiteral("slack"), -1).value().join(u','),
                 QStringLiteral("gmail,discord,slack,messenger,program:wechat,teams,app-1,app-2"));
        QCOMPARE(format::drop(snapshot, id, QStringLiteral("gmail")).value().ids.join(u','), QStringLiteral("program:wechat,gmail,discord,messenger,slack,teams,app-1,app-2"));
        QCOMPARE(contentOf(snapshot).find(QStringLiteral("app.place"))->value, QStringLiteral("1 of 7"));

        // In the panel it has a group of its own. It has no figure, and the total does not know it.
        const panel::Content content = contentOf(snapshot);
        QCOMPARE(content.sections[1].groups.last().id, QStringLiteral("apps.programs"));
        const panel::Item* item = content.find(QStringLiteral("apps.program:wechat"));
        QVERIFY(item && item->value.isEmpty() && item->megabytes < 0 && item->badge.isEmpty());
        QCOMPARE(item->action, (panel::Action { panel::Verb::OpenProgram, id }));
        QCOMPARE(item->command.action, (panel::Action { panel::Verb::RemoveProgram, id }));
        QCOMPARE(content.sections[1].total, contentOf(preview::sample()).sections[1].total);

        // A key that this version does not know shows nothing.
        snapshot.programs = { { QStringLiteral("other"), 0 } };
        QCOMPARE(rail::tiles(snapshot).size(), 6);
        QVERIFY(rail::menu(snapshot, QStringLiteral("program:other")).isEmpty());
    }

    void oneWordPerState()
    {
        HubSnapshot snapshot = preview::sample();
        const auto describe = [&](const char* id) { return words::describe(find(snapshot, id)); };
        QCOMPARE(describe("gmail"), QStringLiteral("Gmail: 7 unread"));
        QCOMPARE(describe("discord"), QStringLiteral("Discord: 99+ unread"));
        QCOMPARE(describe("slack"), QStringLiteral("Slack: 3 new alerts"));
        QCOMPARE(describe("teams"), QStringLiteral("Teams: asleep, no alerts"));
        QCOMPARE(describe("app-1"), QStringLiteral("Team wiki: didn't load"));
        QCOMPARE(describe("app-2"), QStringLiteral("Calendar: loading…"));
        find(snapshot, "teams").service.name = QStringLiteral("100%1");
        QCOMPARE(describe("teams"), QStringLiteral("100%1: asleep, no alerts"));

        // Only the first reason, in this order.
        ServiceRow row = find(snapshot, "discord");
        QCOMPARE(words::reason(row, true), QStringLiteral("open now"));
        QCOMPARE(words::reason(row, false), QStringLiteral("in a call or sharing"));
        const std::pair<Protection, QString> reasons[] = {
            { Protection::Draft, QStringLiteral("unsent message") }, { Protection::UnloadVeto, QStringLiteral("unsaved changes") },
            { Protection::Media, QStringLiteral("playing sound") }, { Protection::Popup, QStringLiteral("has a window open") }, { Protection::None, QString() } };
        for (const auto& [why, text] : reasons)
        {
            row.state.protection = why;
            QCOMPARE(words::reason(row, false), text);
        }
        row.service.keepAlive = true;
        QCOMPARE(words::reason(row, false), QStringLiteral("stays awake"));
        row.state.protection = Protection::Popup;
        QCOMPARE(words::reason(row, false), QStringLiteral("stays awake"));
        row.state.protection = Protection::Draft; // This is why it has no "Sleep", so it comes first.
        QCOMPARE(words::reason(row, false), QStringLiteral("unsent message"));
        row.state.signedOut = true; // Nobody may believe that alerts arrive when none can.
        QCOMPARE(words::reason(row, false), QStringLiteral("signed out"));
        QCOMPARE(words::reason(row, true), QStringLiteral("signed out"));

        // Failed, offline and signed out are three things: only the first needs the user.
        ServiceRow wiki = find(snapshot, "app-1");
        QCOMPARE(words::trouble(wiki), QStringLiteral("didn't load"));
        wiki.state.offline = true;
        QCOMPARE(words::describe(wiki), QStringLiteral("Team wiki: offline, trying again"));
        ServiceRow slack = find(snapshot, "slack");
        slack.badge = 0;
        slack.state.signedOut = true;
        slack.state.status = ServiceStatus::Sleeping;
        QCOMPARE(words::describe(slack), QStringLiteral("Slack: signed out"));
        QVERIFY(words::isTrouble(words::condition(slack)));
    }

    void aCalendarSaysThatItsRemindersWait()
    {
        ServiceRow row = preview::row(QStringLiteral("calendar"), QStringLiteral("Calendar"), QStringLiteral("https://calendar.google.com/"),
                                      QStringLiteral("builtin:calendar"), ServiceStatus::Sleeping);
        QCOMPARE(words::describe(row), QStringLiteral("Calendar: asleep, no alerts or reminders"));
        QVERIFY(words::fellAsleep(row.service).contains(QStringLiteral("reminders")));
        QCOMPARE(words::fellAsleep(row.service, true), QStringLiteral("Calendar is asleep. No alerts or reminders until you open it."));
        row.service.id = QStringLiteral("app-7"); // The calendar of a second account.
        QCOMPARE(words::describe(row), QStringLiteral("Calendar: asleep, no alerts or reminders"));

        HubSnapshot snapshot = preview::sample();
        snapshot.activeId = QStringLiteral("discord");
        QCOMPARE(contentOf(snapshot).find(QStringLiteral("app.awake"))->tip, QString());
        row.state.status = ServiceStatus::Active;
        snapshot.services.append(row);
        snapshot.activeId = row.service.id;
        QVERIFY(contentOf(snapshot).find(QStringLiteral("app.awake"))->tip.contains(QStringLiteral("reminders")));
    }

    void messagesAreWholeSentences()
    {
        Service service;
        service.name = QStringLiteral("Slack %1\n<b>");
        QCOMPARE(words::fellAsleep(service), QStringLiteral("Slack %1 <b> is asleep. No alerts until you open it."));
        QCOMPARE(words::fellAsleep(service, true), words::fellAsleep(service));
        QVERIFY(words::hasAlerts(service));
        service.id = QStringLiteral("tasks");
        QVERIFY(!words::hasAlerts(service));
        QCOMPARE(words::cannotSleep(QStringLiteral("Slack"), QStringLiteral("a download is running")), QStringLiteral("Slack can't sleep right now: a download is running."));
        QCOMPARE(words::cannotSleep(QStringLiteral("Slack")), QStringLiteral("Slack can't sleep right now."));
        QCOMPARE(words::hid(QStringLiteral("Tasks")), QStringLiteral("Hid Tasks. Show it again under Apps."));
        QCOMPARE(words::isBack(QStringLiteral("Tasks")), QStringLiteral("Tasks is back."));
        QCOMPARE(words::sentTest(QStringLiteral("Gmail")), QStringLiteral("Sent a test alert for Gmail."));
        QCOMPARE(words::noTest(QStringLiteral("Gmail"), false), QStringLiteral("No test alert: pop-up alerts are off for Gmail."));
        QCOMPARE(words::noTest(QStringLiteral("Gmail"), true), QStringLiteral("No test alert: pop-up alerts are off for all apps."));

        Settings settings;
        QStringList closing;
        for (const bool tray : { false, true })
        {
            for (const bool login : { false, true })
            {
                settings.closeToTray = tray;
                settings.launchAtLogin = login;
                closing.append(words::closing(settings));
            }
        }
        QCOMPARE(closing.removeDuplicates(), 0); // Four situations, four sentences.
    }

    void sectionsGroupsAndOrder()
    {
        const panel::Content content = contentOf(preview::mockup());
        QCOMPARE(content.sections.size(), 3);
        QCOMPARE(content.sections[0].title, QStringLiteral("Gmail"));
        QCOMPARE(groupsOf(content.sections[0]).join(u' '), QStringLiteral("app.head app.commands app.background app.page app.leaving"));
        QCOMPARE(idsOf(content.findGroup(QStringLiteral("app.commands"))).join(u' '), QStringLiteral("app.edit app.browser app.test"));
        QCOMPARE(idsOf(content.findGroup(QStringLiteral("app.background"))).join(u' '), QStringLiteral("app.popups app.unread app.awake"));
        QCOMPARE(idsOf(content.findGroup(QStringLiteral("app.page"))).join(u' '), QStringLiteral("app.zoom app.place app.clear"));
        QCOMPARE(idsOf(content.findGroup(QStringLiteral("app.leaving"))).join(u' '), QStringLiteral("app.away")); // Beside nothing else.
        QCOMPARE(groupsOf(content.sections[1]).join(u' '), QStringLiteral("apps.awake apps.asleep apps.unopened"));
        QCOMPARE(content.sections[1].total, QStringLiteral("794"));
        QCOMPARE(content.sections[1].unit, QStringLiteral("MB in use"));
        // Largest memory first, and the program itself last, so that the column adds up.
        QCOMPARE(idsOf(content.findGroup(QStringLiteral("apps.awake"))).join(u' '), QStringLiteral("apps.discord apps.slack apps.gmail apps.calendar apps.itself"));
        int sum = 0;
        for (const panel::Item& item : content.findGroup(QStringLiteral("apps.awake"))->items) { sum += item.megabytes; }
        QCOMPARE(sum, content.sections[1].megabytes);
        QCOMPARE(content.findGroup(QStringLiteral("apps.awake"))->aside, QStringLiteral("sleep after 10 min"));
        QCOMPARE(groupsOf(content.sections[2]).join(u' '),
                 QStringLiteral("settings.background settings.pace settings.appearance settings.protection settings.window settings.starting settings.downloads settings.version"));
        QCOMPARE(idsOf(content.findGroup(QStringLiteral("settings.appearance"))).join(u' '), QStringLiteral("settings.colours settings.theme"));
        QCOMPARE(idsOf(content.findGroup(QStringLiteral("settings.window"))).join(u' '), QStringLiteral("settings.titleBar settings.dockHeight"));
        // The same things for one app and for all of them have the same heading. Which of the two is said, and the switch
        // that silences every app says it by itself.
        QCOMPARE(content.findGroup(QStringLiteral("settings.background"))->title, content.findGroup(QStringLiteral("app.background"))->title);
        QCOMPARE(content.findGroup(QStringLiteral("settings.background"))->aside, QStringLiteral("all apps"));
        QCOMPARE(content.find(QStringLiteral("settings.popups"))->text, QStringLiteral("Pop-up alerts, all apps"));

        QCOMPARE(content.find(QStringLiteral("app.header"))->detail, QStringLiteral("mail.google.com"));
        QCOMPARE(content.find(QStringLiteral("app.header"))->value, QStringLiteral("151 MB"));
        QCOMPARE(content.find(QStringLiteral("app.away"))->text, QStringLiteral("Hide"));
        QCOMPARE(content.find(QStringLiteral("apps.gmail"))->detail, QStringLiteral("open now"));
        QVERIFY(content.find(QStringLiteral("apps.gmail"))->command.text.isEmpty()); // The open app never sleeps.
        QCOMPARE(content.find(QStringLiteral("apps.discord"))->command.text, QStringLiteral("Sleep"));
        QCOMPARE(content.find(QStringLiteral("apps.discord"))->badge, QStringLiteral("12"));

        // Every id once: views find their rows by them.
        QStringList ids;
        const panel::Content sample = contentOf(preview::sample());
        for (const panel::Section& section : sample.sections)
        {
            for (const panel::Group& group : section.groups) { ids += idsOf(&group); }
        }
        QCOMPARE(ids.removeDuplicates(), 0);
    }

    /** A switch for a count that never comes would do nothing. */
    void appsWithoutACountSaySo()
    {
        HubSnapshot snapshot = preview::mockup();
        for (const Service& own : builtInServices())
        {
            find(snapshot, own.id.toLatin1().constData()).service = own;
            snapshot.activeId = own.id;
            const panel::Content content = contentOf(snapshot);
            const panel::Item* unread = content.find(QStringLiteral("app.unread"));
            const bool counts = own.id == QStringLiteral("gmail") || own.id == QStringLiteral("discord") || own.id == QStringLiteral("teams");
            QCOMPARE(unread->kind, counts ? panel::Kind::Switch : panel::Kind::Fact);
            QCOMPARE(unread->value, counts ? QString() : QStringLiteral("only new alerts"));
        }
    }

    void troubleComesFirst()
    {
        HubSnapshot snapshot = preview::sample();
        ServiceRow& wiki = find(snapshot, "app-1");
        wiki.memoryBytes = 17 * Mega;
        const panel::Content content = contentOf(snapshot);
        QCOMPARE(content.sections[1].groups.first().id, QStringLiteral("apps.trouble"));
        QCOMPARE(content.sections[1].groups.last().id, QStringLiteral("apps.hidden"));
        const panel::Item* item = content.find(QStringLiteral("apps.app-1"));
        QCOMPARE(item->detail, QStringLiteral("didn't load"));
        QVERIFY(item->trouble);
        QCOMPARE(item->megabytes, 17);
        QCOMPARE(item->command.action, (panel::Action { panel::Verb::Sleep, QStringLiteral("app-1") })); // Its page holds memory.
        QCOMPARE(content.find(QStringLiteral("apps.messenger"))->command.text, QStringLiteral("Show"));
        QCOMPARE(content.find(QStringLiteral("apps.messenger"))->action.verb, panel::Verb::None);

        // Signed out while it is said to stay awake: the row says what that is worth.
        for (const char* id : { "gmail", "discord" })
        {
            find(snapshot, id).state.signedOut = true;
            snapshot.activeId = QString::fromLatin1(id);
            const panel::Content signedOut = contentOf(snapshot);
            QCOMPARE(signedOut.find(QStringLiteral("app.header"))->value, QStringLiteral("signed out"));
            QVERIFY(signedOut.find(QStringLiteral("app.header"))->trouble);
            const QString said = signedOut.find(QStringLiteral("app.awake"))->tip + signedOut.findGroup(QStringLiteral("app.background"))->note;
            QVERIFY(said.contains(QStringLiteral("no alerts until you sign in")));
        }
    }

    /** What an app does when nobody uses it: three words where it can be checked, the switch everywhere else. */
    void whenNobodyUsesIt()
    {
        HubSnapshot snapshot = preview::sample();
        ServiceRow& gmail = find(snapshot, "gmail");
        const auto now = [&] { return contentOf(snapshot); };
        const auto line = [&] { return now().findGroup(QStringLiteral("app.background"))->note; };
        const auto choose = [&](WhenUnused way)
        {
            gmail.service.keepAlive = way == WhenUnused::StayAwake;
            gmail.service.shortChecks = gmail.isChecked = way == WhenUnused::Check;
        };

        for (const ServiceRow& row : preview::sample().services)
        {
            if (!row.service.enabled) { continue; }
            snapshot.activeId = row.service.id;
            const panel::Content content = now();
            const panel::Item* item = content.find(QStringLiteral("app.awake"));
            const bool isGmail = row.service.id == QStringLiteral("gmail");
            QCOMPARE(item->kind, isGmail ? panel::Kind::Choice : panel::Kind::Switch);
            QCOMPARE(item->text, isGmail ? QStringLiteral("When not in use") : QStringLiteral("Stay awake for alerts"));
            QCOMPARE(line().isEmpty(), !isGmail);
        }

        snapshot.activeId = QStringLiteral("gmail");
        QStringList words;
        const panel::Content content = now();
        for (const panel::Option& option : content.find(QStringLiteral("app.awake"))->options) { words.append(option.text); }
        QCOMPARE(words.join(u'|'), QStringLiteral("Sleep|Check every 5 min|Stay awake"));

        const std::tuple<WhenUnused, int, QString> ways[] = {
            { WhenUnused::Sleep, 0, QStringLiteral("No alerts until you open it.") },
            { WhenUnused::Check, 1, QStringLiteral("On trial: alerts about 5 min late, little memory.") },
            { WhenUnused::StayAwake, 2, QStringLiteral("Alerts at once. More memory.") } };
        for (const auto& [way, chosen, text] : ways)
        {
            choose(way);
            QCOMPARE(now().find(QStringLiteral("app.awake"))->chosen, chosen);
            QCOMPARE(line(), text);
            gmail.state.signedOut = true;
            QCOMPARE(line(), QStringLiteral("Signed out: no alerts until you sign in."));
            gmail.state.signedOut = false;
        }

        // It sleeps only if apps do. One that is checked does in any case.
        snapshot.settings.memorySaver = false;
        choose(WhenUnused::Sleep);
        QCOMPARE(line(), QStringLiteral("Stays awake: \"Put idle apps to sleep\" is off."));
        choose(WhenUnused::Check);
        QCOMPARE(line(), QStringLiteral("On trial: alerts about 5 min late, little memory."));

        // What keeps it from being checked, and only what the user can know of.
        const std::pair<LookPause, QString> pauses[] = { { LookPause::NoNetwork, QStringLiteral("no network") }, { LookPause::Metered, QStringLiteral("metered network") },
            { LookPause::BatterySaver, QStringLiteral("battery saver") }, { LookPause::LittleMemory, QStringLiteral("little memory") } };
        for (const auto& [why, text] : pauses)
        {
            gmail.checkPause = why;
            QCOMPARE(line(), QStringLiteral("Checks paused: %1.").arg(text));
            QCOMPARE(words::isNowChecked(gmail), QStringLiteral("Gmail is asleep. Checks paused: %1.").arg(text));
        }
        gmail.state.signedOut = true;                       // That holds longer than any pause.
        QCOMPARE(words::isNowChecked(gmail), QStringLiteral("Gmail is asleep. Signed out: no alerts until you sign in."));
        gmail.state.signedOut = false;
        gmail.checkPause = LookPause::Unsaid;
        QCOMPARE(line(), QStringLiteral("On trial: alerts about 5 min late, little memory."));
        QCOMPARE(words::isNowChecked(gmail), QStringLiteral("Gmail is asleep and checked every 5 min."));
        gmail.cantBeChecked = true;
        QCOMPARE(line(), QStringLiteral("Can't be checked right now. Still trying."));
        QCOMPARE(words::isNowChecked(gmail), QStringLiteral("Gmail is asleep. Can't be checked right now. Still trying."));
        gmail.isChecked = false; // HubApp says so once nobody would hear of a mail.
        QCOMPARE(line(), QStringLiteral("Not checked: alerts and unread count are off."));

        // With another address it is not Gmail any more.
        gmail.service.url = QUrl(QStringLiteral("https://example.com/"));
        QCOMPARE(now().find(QStringLiteral("app.awake"))->kind, panel::Kind::Switch);
        QVERIFY(!now().find(QStringLiteral("app.awake"))->on);
    }

    /** Where no alert can come, no choice promises one. */
    void noPromiseOfAlertsThatAreOff()
    {
        HubSnapshot snapshot = preview::sample();
        snapshot.activeId = QStringLiteral("gmail");
        ServiceRow& gmail = find(snapshot, "gmail");
        struct Case { bool isForApp; bool isForAll; bool isCounted; const char* sleep; const char* check; const char* awake; };
        constexpr const char* Count[] = { "Asleep until you open it.", "On trial: count about 5 min late, little memory.", "Unread count at once, no alerts. More memory." };
        constexpr const char* Neither[] = { Count[0], "Not checked: alerts and unread count are off.", "Alerts and unread count are off. More memory." };
        constexpr const char* Alerts[] = { "No alerts until you open it.", "On trial: alerts about 5 min late, little memory.", "Alerts at once. More memory." };
        for (const Case& one : { Case { true, true, true, Alerts[0], Alerts[1], Alerts[2] }, Case { true, true, false, Alerts[0], Alerts[1], Alerts[2] },
                                 Case { false, true, true, Count[0], Count[1], Count[2] }, Case { true, false, true, Count[0], Count[1], Count[2] },
                                 Case { false, true, false, Neither[0], Neither[1], Neither[2] }, Case { true, false, false, Neither[0], Neither[1], Neither[2] } })
        {
            gmail.service.notifications = { one.isForApp, one.isCounted };
            snapshot.settings.notificationsEnabled = one.isForAll;
            for (const auto& [way, text] : { std::pair(WhenUnused::Sleep, one.sleep), std::pair(WhenUnused::Check, one.check), std::pair(WhenUnused::StayAwake, one.awake) })
            {
                gmail.service.keepAlive = way == WhenUnused::StayAwake;
                gmail.service.shortChecks = way == WhenUnused::Check;
                gmail.isChecked = way == WhenUnused::Check && (one.isCounted || (one.isForApp && one.isForAll)); // As HubApp says it.
                QCOMPARE(contentOf(snapshot).findGroup(QStringLiteral("app.background"))->note, QLatin1String(text));
            }
        }
    }

    void checkedAppsStandByThemselves()
    {
        HubSnapshot snapshot = preview::mockup();
        snapshot.activeId = QStringLiteral("calendar");
        ServiceRow& gmail = find(snapshot, "gmail");
        gmail.badge = 7;
        gmail.service.keepAlive = false;
        gmail.service.shortChecks = gmail.isChecked = true;
        const auto tip = [&] { return contentOf(snapshot).find(QStringLiteral("apps.gmail"))->command.tip; };

        // Awake, it is like the others. Its "Sleep" promises something else.
        gmail.state.status = ServiceStatus::Idle;
        QVERIFY(!contentOf(snapshot).findGroup(QStringLiteral("apps.checked")));
        QCOMPARE(tip(), QStringLiteral("Put Gmail to sleep: frees 151 MB, checked every 5 min"));
        gmail.checkPause = LookPause::Metered;
        QCOMPARE(tip(), QStringLiteral("Put Gmail to sleep: frees 151 MB, checks paused"));
        QCOMPARE(words::describe(gmail), QStringLiteral("Gmail: 7 unread"));
        gmail.state.signedOut = true;                       // Then nobody checks it.
        QCOMPARE(tip(), QStringLiteral("Put Gmail to sleep: frees 151 MB, no alerts until you sign in"));
        gmail.state.signedOut = false;
        gmail.checkPause = LookPause::None;
        gmail.memoryBytes = -1;
        QCOMPARE(tip(), QStringLiteral("Put Gmail to sleep: checked every 5 min"));

        // Checked from the start on, so whether it has ever been opened makes no difference.
        gmail.state.hasView = false;
        for (const ServiceStatus status : { ServiceStatus::Sleeping, ServiceStatus::Unloaded })
        {
            gmail.state.status = status;
            gmail.checkPause = LookPause::None;
            gmail.cantBeChecked = false;
            const auto group = [&] { return *contentOf(snapshot).findGroup(QStringLiteral("apps.checked")); };
            QCOMPARE(groupsOf(contentOf(snapshot).sections[1]).join(u' '), QStringLiteral("apps.awake apps.checked apps.asleep apps.unopened"));
            QCOMPARE(group().title, QStringLiteral("Checked"));
            QCOMPARE(group().aside, QStringLiteral("every 5 min, else asleep"));
            QCOMPARE(group().items.size(), 1);
            QCOMPARE(group().items[0].badge, QStringLiteral("7"));
            QCOMPARE(group().items[0].detail, QString());
            QCOMPARE(words::describe(gmail), QStringLiteral("Gmail: 7 unread, checked every 5 min"));
            QVERIFY(rail::tiles(snapshot)[0].resting && !rail::tiles(snapshot)[0].trouble);
            gmail.cantBeChecked = true;
            QCOMPARE(group().items[0].detail, QStringLiteral("can't be checked right now"));
            QVERIFY(!group().items[0].trouble);
            QCOMPARE(words::describe(gmail), QStringLiteral("Gmail: 7 unread, can't be checked right now"));
            gmail.checkPause = LookPause::BatterySaver; // Nobody even tries.
            QCOMPARE(group().aside, QStringLiteral("paused: battery saver"));
            QCOMPARE(group().items[0].detail, QString());
            QCOMPARE(words::describe(gmail), QStringLiteral("Gmail: 7 unread, checks paused"));
        }
        gmail.state.signedOut = true;                       // That is worse, and nobody checks it then.
        QVERIFY(!contentOf(snapshot).findGroup(QStringLiteral("apps.checked")));
        QCOMPARE(words::describe(gmail), QStringLiteral("Gmail: 7 unread, signed out"));
    }

    void nothingIsLostByAClickOnSleep()
    {
        // The reason stands in place of the command, in the list and in the menu, whatever else keeps the app awake.
        HubSnapshot snapshot = preview::sample();
        ServiceRow& slack = find(snapshot, "slack");
        const auto check = [&](const QString& reason, const QString& detail)
        {
            const panel::Content content = contentOf(snapshot);
            const panel::Item* item = content.find(QStringLiteral("apps.slack"));
            QCOMPARE(item->detail, detail);
            QVERIFY(item->command.text.isEmpty());
            const rail::MenuEntry entry = rail::menu(snapshot, QStringLiteral("slack"))[1];
            QCOMPARE(entry.text, QStringLiteral("Can't sleep: ") + reason);
            QVERIFY(!entry.enabled);
        };
        const std::pair<Protection, QString> reasons[] = { { Protection::Capture, QStringLiteral("in a call or sharing") },
            { Protection::Draft, QStringLiteral("unsent message") }, { Protection::UnloadVeto, QStringLiteral("unsaved changes") } };
        for (const auto& [why, text] : reasons)
        {
            slack.state.protection = why;
            for (const bool pinned : { false, true })
            {
                slack.service.keepAlive = pinned;
                check(text, text);
            }
        }
        slack.state.signedOut = true;
        check(QStringLiteral("unsaved changes"), QStringLiteral("signed out, unsaved changes"));
        slack.state.signedOut = false;

        // What only keeps it awake does not forbid it.
        for (const Protection why : { Protection::Media, Protection::Popup, Protection::KeepAlive, Protection::None })
        {
            slack.state.protection = why;
            QCOMPARE(contentOf(snapshot).find(QStringLiteral("apps.slack"))->command.text, QStringLiteral("Sleep"));
            QVERIFY(rail::menu(snapshot, QStringLiteral("slack"))[1].enabled);
        }
    }

    void figuresStandStill()
    {
        constexpr qint64 mega = 1024 * 1024;
        HubSnapshot snapshot = preview::mockup();
        panel::Model model({});
        const auto value = [&](const char* id) { return model.content().find(QLatin1String(id))->value; };
        const auto total = [&] { return model.content().sections[1].total; };
        // One measurement: the whole is what its parts add up to.
        const auto measured = [&]
        {
            snapshot.totalMemoryBytes = snapshot.shellMemoryBytes;
            for (const ServiceRow& row : snapshot.services) { snapshot.totalMemoryBytes += std::max<qint64>(0, row.memoryBytes); }
            return model.update(snapshot);
        };
        QVERIFY(measured());
        QCOMPARE(total(), QStringLiteral("794"));
        // Small changes, up and down, one after the other: nothing to draw.
        for (const int change : { 8, -8, 5 })
        {
            find(snapshot, "slack").memoryBytes = (193 + change) * mega;
            snapshot.shellMemoryBytes = (118 + change) * mega;
            QVERIFY(!measured());
        }
        // 5 % of a large one.
        find(snapshot, "discord").memoryBytes = 244 * mega;
        QVERIFY(!measured());
        find(snapshot, "discord").memoryBytes = 245 * mega;
        find(snapshot, "gmail").memoryBytes = 300 * mega;
        QVERIFY(measured());
        QCOMPARE(value("apps.discord"), QStringLiteral("245"));
        QCOMPARE(value("apps.gmail"), QStringLiteral("300"));
        QCOMPARE(value("app.header"), QStringLiteral("300 MB")); // The same app has the same figure everywhere.
        QCOMPARE(total(), QStringLiteral("955"));

        // An app that falls asleep leaves the list and the total in one step, before the next measurement.
        find(snapshot, "discord").state.status = ServiceStatus::Sleeping;
        find(snapshot, "discord").state.hasView = false;
        find(snapshot, "discord").memoryBytes = -1;
        QVERIFY(model.update(snapshot));
        QCOMPARE(total(), QStringLiteral("710"));
        QCOMPARE(value("apps.itself"), QStringLiteral("118"));
        // Awake again it is new: whatever is measured then counts.
        find(snapshot, "discord").state.status = ServiceStatus::Idle;
        find(snapshot, "discord").state.hasView = true;
        find(snapshot, "discord").memoryBytes = 241 * mega;
        QVERIFY(measured());
        QCOMPARE(value("apps.discord"), QStringLiteral("241"));

        // A process that two apps share counts once in the total, and the column still adds up.
        snapshot.shellMemoryBytes = 118 * mega;
        QVERIFY(!measured());
        snapshot.totalMemoryBytes -= 40 * mega;
        QVERIFY(model.update(snapshot));
        QCOMPARE(value("apps.itself"), QStringLiteral("78"));
        QCOMPARE(total(), QString::number(241 + 193 + 300 + 99 + 78));
    }

    /** Pages are measured one after the other: a first total without most of them would grow tenfold in a moment. */
    void theTotalWaitsForEveryPage()
    {
        HubSnapshot snapshot = preview::mockup();
        QVector<qint64> known;
        for (ServiceRow& row : snapshot.services) { known.append(std::exchange(row.memoryBytes, -1)); }
        panel::Model model({});
        const auto total = [&] { return model.content().sections[1].total; };
        const auto measure = [&](qsizetype i)
        {
            snapshot.services[i].memoryBytes = known.at(i);
            snapshot.totalMemoryBytes = snapshot.shellMemoryBytes;
            for (const ServiceRow& row : snapshot.services) { snapshot.totalMemoryBytes += std::max<qint64>(0, row.memoryBytes); }
            model.update(snapshot);
        };
        snapshot.totalMemoryBytes = snapshot.shellMemoryBytes;
        model.update(snapshot);
        QVERIFY(total().isEmpty());
        for (qsizetype i = 0; i < known.size(); ++i)
        {
            QVERIFY(total().isEmpty() || i > 5);            // Slack, the sixth, is the last one with a page.
            measure(i);
        }
        QCOMPARE(total(), QStringLiteral("794"));
        // From then on there is always one: an app that is opened later adds its figure when it is known.
        find(snapshot, "teams").state.hasView = true;
        find(snapshot, "teams").state.status = ServiceStatus::Loading;
        model.update(snapshot);
        QCOMPARE(total(), QStringLiteral("794"));
    }

    void theOrderRestsWhileThePanelIsOpen()
    {
        HubSnapshot snapshot = preview::mockup();
        panel::Model model({});
        QVERIFY(model.update(snapshot));
        QVERIFY(!model.update(snapshot)); // Nothing new, nothing to draw.
        const auto order = [&] { return idsOf(model.content().findGroup(QStringLiteral("apps.awake"))).join(u' '); };
        const QString before = order();
        find(snapshot, "calendar").memoryBytes = 900 * Mega;
        QVERIFY(model.update(snapshot));
        QCOMPARE(order(), before); // A measurement moves no row away under the pointer.
        QCOMPARE(model.content().find(QStringLiteral("apps.calendar"))->value, format::count(900));
        find(snapshot, "slack").state.status = ServiceStatus::Sleeping; // A change of group does.
        QVERIFY(model.update(snapshot));
        QCOMPARE(order(), QStringLiteral("apps.calendar apps.discord apps.gmail apps.itself"));
        QCOMPARE(idsOf(model.content().findGroup(QStringLiteral("apps.asleep"))).join(u' '), QStringLiteral("apps.tasks apps.messenger apps.slack"));
    }

    void settingsFollowTheirSwitches()
    {
        HubSnapshot snapshot = preview::mockup();
        snapshot.settings.notificationsEnabled = false;
        snapshot.settings.memorySaver = false;
        snapshot.settings.askWhereToSave = true;
        snapshot.autostartSupported = false;
        snapshot.dockSupported = false;
        snapshot.dockUnavailableReason = QStringLiteral("Not on\nWayland.");
        snapshot.settings.appearance = Appearance::Dark;
        const panel::Content content = contentOf(snapshot);
        QCOMPARE(content.find(QStringLiteral("app.popups"))->kind, panel::Kind::Fact); // A switch without effect is none.
        QVERIFY(!content.find(QStringLiteral("settings.sleepAfter"))->enabled);
        QVERIFY(content.find(QStringLiteral("settings.slow"))->on);
        QCOMPARE(content.findGroup(QStringLiteral("apps.awake"))->aside, QString());
        QCOMPARE(content.findGroup(QStringLiteral("settings.downloads"))->note, QString());
        QCOMPARE(content.find(QStringLiteral("settings.atLogin"))->kind, panel::Kind::Fact);
        const panel::Item* dock = content.find(QStringLiteral("settings.dockHeight"));
        QCOMPARE(dock->kind, panel::Kind::Fact);
        QVERIFY(dock->value.contains(QStringLiteral("Not on Wayland.")) || dock->detail.contains(QStringLiteral("Not on Wayland.")));
        QCOMPARE(content.findGroup(QStringLiteral("settings.appearance"))->note, QString());
        HubSnapshot elsewhere = snapshot;
        elsewhere.canSlowPages = false;
        QVERIFY(!contentOf(elsewhere).findGroup(QStringLiteral("settings.pace")));
        HubSnapshot readable = snapshot;
        readable.dockNote = QStringLiteral("Others can\nread it.");
        const panel::Content said = contentOf(readable);
        QCOMPARE(said.findGroup(QStringLiteral("settings.appearance"))->note, QStringLiteral("Others can read it."));
        const panel::Item* colours = content.find(QStringLiteral("settings.colours"));
        QCOMPARE(colours->options.at(colours->chosen).text, QStringLiteral("Dark"));

        snapshot.update.status = UpdateInfo::Status::Available;
        snapshot.update.latestVersion = QStringLiteral("9.0");
        const panel::Content newer = contentOf(snapshot);
        QCOMPARE(newer.find(QStringLiteral("settings.version"))->detail, QStringLiteral("9.0 is available"));
        QCOMPARE(newer.find(QStringLiteral("settings.version"))->command.action.verb, panel::Verb::OpenUpdate);
        QVERIFY(!newer.find(QStringLiteral("settings.installUpdates"))); // This copy could not do it.

        // One line more, and only when there is something to say.
        QVERIFY(!newer.find(QStringLiteral("settings.engine")));
        snapshot.engineLacksFixes = true;
        const panel::Content old = contentOf(snapshot);
        const panel::Item* engine = old.find(QStringLiteral("settings.engine"));
        QVERIFY(engine);
        QCOMPARE(engine->text + u' ' + engine->detail, QStringLiteral("Web engine misses security fixes"));
        QVERIFY(engine->trouble && !engine->tip.isEmpty());
    }

    /** What the panel says while an update comes, and the one button that fits. */
    void anUpdateOnItsWay()
    {
        using Status = UpdateInfo::Status;
        using panel::Verb;
        struct Case { Status status; bool canInstall; bool isByItself; const char* detail; const char* button; Verb verb; bool trouble; };
        const Case cases[] = {
            { Status::Available, true, true, "2.1.0 is available", "Install", Verb::InstallUpdate, false },
            { Status::Available, false, true, "2.1.0 is available", "Open release page", Verb::OpenUpdate, false },
            { Status::Fetching, true, true, "getting 2.1.0…", "", Verb::None, false },
            { Status::Installing, true, true, "installing 2.1.0…", "", Verb::None, false },
            { Status::Ready, true, true, "2.1.0 is ready", "Restart now", Verb::RestartForUpdate, false },
            { Status::Ready, true, false, "2.1.0 is ready", "Install now", Verb::RestartForUpdate, false },
            { Status::InstallFailed, true, true, "2.1.0 was not installed", "Open release page", Verb::OpenUpdate, true },
            { Status::Altered, false, true, "2.1.0 has been altered. Do not install it.", "", Verb::None, true },
        };
        Application app;
        app.snapshot = preview::mockup();
        for (const Case& one : cases)
        {
            app.snapshot.update = { one.status, QStringLiteral("2.1.0"), QStringLiteral("The\nreason."), one.canInstall, one.isByItself };
            const panel::Content content = contentOf(app.snapshot);
            const panel::Item* item = content.find(QStringLiteral("settings.version"));
            QCOMPARE(item->detail, QString::fromUtf8(one.detail));
            QCOMPARE(item->tip, QStringLiteral("The reason."));
            QCOMPARE(item->command.text, QString::fromLatin1(one.button));
            QCOMPARE(item->command.action.verb, one.verb);
            QCOMPARE(item->trouble, one.trouble);
            QCOMPARE(content.find(QStringLiteral("settings.installUpdates")) != nullptr, one.isByItself);
        }
        const auto act = [&](const panel::Action& action) { app.calls.clear(); panel::perform(action, app.snapshot, app); return app.calls.join(u' '); };
        QCOMPARE(act({ Verb::InstallUpdate }), QStringLiteral("installUpdate"));
        QCOMPARE(act({ Verb::RestartForUpdate }), QStringLiteral("restartForUpdate"));
        QVERIFY(app.snapshot.settings.installUpdates);
        app.snapshot.update.isByItself = true;
        const panel::Item toggle = *contentOf(app.snapshot).find(QStringLiteral("settings.installUpdates"));
        QVERIFY(toggle.on);
        QCOMPARE(act(toggle.action), QStringLiteral("settings"));
        QVERIFY(!app.snapshot.settings.installUpdates);
    }

    /** Whatever becomes of the sign-ins on the disk, the settings say it, and never more than is true. */
    void whatBecomesOfTheSignIns()
    {
        using State = DiskProtection::State;
        using Key = DiskProtection::Key;
        using Obstacle = DiskProtection::Obstacle;
        HubSnapshot snapshot = preview::mockup();
        const auto group = [&](const DiskProtection& now)
        {
            snapshot.protection = now;
            const panel::Content content = contentOf(snapshot);
            const panel::Group* found = content.findGroup(QStringLiteral("settings.protection"));
            return found ? *found : panel::Group();
        };
        QVERIFY(group({}).id.isEmpty());                    // Nobody has looked.

        QList<DiskProtection> all;
        for (const State state : { State::Encrypted, State::WhileAsleep })
        {
            for (const Key key : { Key::Account, Key::Keyring, Key::OpenKeyring, Key::FileForNow, Key::File, Key::Passphrase }) { all.append({ .state = state, .key = key }); }
        }
        const qsizetype encrypted = all.size();
        all.append({ .state = State::Off });
        all.append({ .state = State::NotHere });
        all.append({ .state = State::NoKeyPlace });
        all.append({ .state = State::NextTime });
        for (const Obstacle obstacle : { Obstacle::NoPackage, Obstacle::NoDevice, Obstacle::Refused, Obstacle::NoHelper, Obstacle::StillUsed, Obstacle::OldKernel, Obstacle::Other })
        {
            all.append({ .state = State::NoMount, .obstacle = obstacle });
        }
        QSet<QString> notes;
        for (qsizetype i = 0; i < all.size(); ++i)
        {
            const panel::Group shown = group(all.at(i));
            QCOMPARE(shown.title, QStringLiteral("Sign-ins on this disk"));
            QVERIFY(!shown.note.isEmpty());
            QVERIFY2(!notes.contains(shown.note), qPrintable(shown.note));
            notes.insert(shown.note);
            const bool isOn = i < encrypted;
            const bool byPassphrase = isOn && all.at(i).key == Key::Passphrase;
            const bool isOff = all.at(i).state == State::Off;
            QStringList ids;
            if (all.at(i).state != State::NotHere) { ids += QStringLiteral("settings.encrypt"); }
            if (!isOn && !isOff) { ids += QStringLiteral("settings.notEncrypted"); }
            if (isOn) { ids += QStringLiteral("settings.openedWith"); }
            if (byPassphrase) { ids += QStringLiteral("settings.passphrase"); }
            QCOMPARE(idsOf(&shown).join(u' '), ids.join(u' '));
            QCOMPARE(shown.note.startsWith(QStringLiteral("Stored encrypted")) || shown.note.startsWith(QStringLiteral("Encrypted ten minutes")), isOn);
            if (all.at(i).state != State::NotHere)          // Also where it can't be done right now: the user wants it, and can stop wanting it.
            {
                QCOMPARE(shown.items.first().on, !isOff);
                QVERIFY(shown.items.first().enabled);
            }
            if (isOn) { QCOMPARE(shown.items.at(1).chosen, byPassphrase ? 1 : 0); }
            else if (!isOff) { QCOMPARE(shown.items.last().text, QStringLiteral("Not encrypted")); }
        }
        const QString off = group({ .state = State::Off }).note;
        QVERIFY2(off.size() < 90, qPrintable(off));         // One short line for everybody who does not want it.
        // What can be copied and opened is said, and what helps.
        for (const Key key : { Key::OpenKeyring, Key::File })
        {
            const QString note = group({ .state = State::Encrypted, .key = key }).note;
            QVERIFY2(note.contains(QStringLiteral("home folder can be opened")) && note.contains(QStringLiteral("passphrase")), qPrintable(note));
        }
        const QString refused = group({ .state = State::NoMount, .obstacle = Obstacle::Refused, .detail = QStringLiteral("fusermount3: too many\nmounts") }).note;
        QVERIFY2(refused.contains(QStringLiteral(" (fusermount3: too many mounts).")) && refused.contains(QStringLiteral("work as before")), qPrintable(refused));

        // Apps that wait, apps where it did not work, and what an older version has left on the disk.
        DiskProtection now { .state = State::Encrypted, .key = Key::Keyring };
        const QString plain = group(now).note;
        now.waiting = { QStringLiteral("Slack"), QStringLiteral("Te\nams") };
        now.left = { QStringLiteral("Gmail") };
        now.neededBytes = qint64(3) << 30;
        now.hasTraces = true;
        const panel::Group busy = group(now);
        QCOMPARE(idsOf(&busy).join(u' '), QStringLiteral("settings.encrypt settings.openedWith settings.encrypting settings.leftOver"));
        QCOMPARE(busy.items.at(2).detail, QStringLiteral("Slack, Te ams"));
        QCOMPARE(busy.items.at(3).detail, QStringLiteral("Gmail"));
        QVERIFY2(busy.note.startsWith(plain) && busy.note.contains(QLocale().toString(3.0, 'f', 1)) && busy.note.contains(QStringLiteral("free parts of the disk")), qPrintable(busy.note));
        QVERIFY(busy.note.contains(QStringLiteral("The next start tries again.")));
        now.neededBytes = 0;
        QVERIFY(group(now).note.contains(QStringLiteral("could not be encrypted")));
        notes += { busy.note, group(now).note };

        // On Windows an app is encrypted again and again, and each of these can come up while the program runs.
        now = { .state = State::WhileAsleep, .key = Key::Account };
        const QString asleep = group(now).note;
        QVERIFY2(asleep.contains(QStringLiteral("Until then programs you run can read")), qPrintable(asleep));
        now.left = { QStringLiteral("Gmail") };
        now.neededBytes = qint64(3) << 30;
        now.atQuit = { QStringLiteral("Teams"), QStringLiteral("Sla\nck") };
        now.unreadable = { QStringLiteral("Discord") };
        const panel::Group troubled = group(now);
        QCOMPARE(idsOf(&troubled).join(u' '), QStringLiteral("settings.encrypt settings.openedWith settings.leftOver settings.atQuit settings.unreadable"));
        QCOMPARE(troubled.items.at(2).detail, QStringLiteral("Gmail"));
        QCOMPARE(troubled.items.at(3).detail, QStringLiteral("Teams, Sla ck"));
        QCOMPARE(troubled.items.at(4).detail, QStringLiteral("Discord"));
        QVERIFY2(troubled.note.startsWith(asleep) && troubled.note.contains(QStringLiteral("tries again later, and when you quit")), qPrintable(troubled.note));
        QVERIFY(!troubled.note.contains(QStringLiteral("next start")));
        QVERIFY2(troubled.note.contains(QStringLiteral("can't be opened")), qPrintable(troubled.note));
        notes.insert(troubled.note);
        now = { .state = State::WhileAsleep, .key = Key::Account, .elsewhere = { QStringLiteral("Gmail"), words::removedApp() } };
        const panel::Group elsewhere = group(now);
        QCOMPARE(idsOf(&elsewhere).join(u' '), QStringLiteral("settings.encrypt settings.openedWith settings.elsewhere"));
        QCOMPARE(elsewhere.items.at(2).detail, QStringLiteral("Gmail, a removed app"));
        QVERIFY2(elsewhere.note.contains(QStringLiteral("never encrypted")) && !elsewhere.note.contains(QStringLiteral("tries again")), qPrintable(elsewhere.note));
        notes.insert(elsewhere.note);

        const QString hindrance = QStringLiteral("The data of Slack could not be decrypted.");
        notes.insert(group({ .state = State::Off, .hindrance = hindrance }).note);
        QVERIFY(notes.contains(off + u' ' + hindrance));

        // A new version that may still have to give way, and the wish to stop with it.
        for (const State state : { State::Off, State::Encrypted, State::WhileAsleep, State::NextTime })
        {
            const QString before = group({ .state = state }).note;
            const panel::Group tried = group({ .state = state, .isOnTrial = true });
            for (const panel::Item& item : tried.items) { QVERIFY(item.kind == panel::Kind::Fact || !item.enabled); }
            QVERIFY2(tried.note.startsWith(before) && tried.note.contains(QStringLiteral("half a minute")), qPrintable(tried.note));
            QCOMPARE(tried.items.size(), group({ .state = state }).items.size());
            notes.insert(tried.note);
        }
        now = { .state = State::Encrypted, .key = Key::Passphrase, .isChanging = true, .isLeaving = true };
        const panel::Group leaving = group(now);
        QVERIFY2(leaving.note.contains(QStringLiteral("The next start decrypts them.")), qPrintable(leaving.note));
        QVERIFY(!leaving.items.first().on);
        for (const panel::Item& item : leaving.items) { QVERIFY(!item.enabled || !item.command.enabled); }
        notes.insert(leaving.note);

        for (const QString& note : std::as_const(notes))
        {
            for (const char* word : { "secure", "safe", "protected from", "%1", "  ", ".." }) { QVERIFY2(!note.contains(QLatin1StringView(word), Qt::CaseInsensitive), qPrintable(note)); }
            QVERIFY2(note.endsWith(u'.'), qPrintable(note));
        }

        // While it is being changed there is nothing more to choose.
        now = { .state = State::Encrypted, .key = Key::Passphrase, .isChanging = true };
        QVERIFY(!group(now).items.at(0).enabled && !group(now).items.at(1).enabled && !group(now).items.at(2).command.enabled);
        now = { .state = State::Encrypted, .key = Key::Passphrase, .isOnTrial = true };
        QVERIFY(!group(now).items.at(0).enabled && !group(now).items.at(1).enabled && !group(now).items.at(2).command.enabled);

        // And it says what it is about, with the switch where the user has just put it.
        using Doing = DiskProtection::Doing;
        const panel::Group on = group({ .state = State::Off, .isChanging = true, .doing = Doing::SavesKey });
        QVERIFY(on.items.first().on && !on.items.first().enabled);
        QCOMPARE(on.note, QStringLiteral("Saving the key…"));
        QVERIFY(!group({ .state = State::Encrypted, .isChanging = true, .doing = Doing::SavesKey }).items.first().on);
        const panel::Group looks = group({ .state = State::Encrypted, .key = Key::Keyring, .isChanging = true, .doing = Doing::LooksForRoom });
        QVERIFY(looks.items.first().on && looks.note == plain);
        QCOMPARE(group({ .state = State::Encrypted, .key = Key::Keyring, .isChanging = true, .doing = Doing::ChangesPassphrase }).note, QStringLiteral("Changing the passphrase…"));
    }

    /** Whatever keeps the system from it: whoever has encrypted sign-ins hears that nothing is lost, and what helps. All others that their apps go on. */
    void saysWhatKeepsTheSystemFromIt()
    {
        using Obstacle = DiskProtection::Obstacle;
        for (const Obstacle what : { Obstacle::NoPackage, Obstacle::NoDevice, Obstacle::Refused, Obstacle::NoHelper, Obstacle::StillUsed, Obstacle::OldKernel, Obstacle::Other })
        {
            for (const QString& detail : { QString(), QStringLiteral("fusermount3: mount failed: Operation not permitted."), QStringLiteral("two\nlines") })
            {
                const QString atStart = words::notOpened(what, detail);
                const QString asked = (words::obstacle(what, detail) + u' ' + words::whatHelps(what, true)).trimmed();
                QVERIFY2(!asked.contains(QStringLiteral("start")), qPrintable(asked)); // The next one does nothing by itself.
                QVERIFY2(atStart.contains(QStringLiteral("Nothing is lost")), qPrintable(atStart));
                for (const QString& said : { atStart, asked })
                {
                    QVERIFY2(said.endsWith(u'.') && !said.contains(QStringLiteral("..")) && !said.contains(QStringLiteral(".)")) && !said.contains(QStringLiteral("()")), qPrintable(said));
                    QVERIFY2(said.count(QStringLiteral(". ")) > 0, qPrintable(said)); // What is wrong is one sentence, and what follows from it another.
                }
                QVERIFY(words::obstacleBriefly(what).size() < 30);
            }
        }
        QCOMPARE(words::obstacle(Obstacle::Refused, QStringLiteral("fusermount3: Operation not permitted")),
                 QStringLiteral("This system does not allow it, as in most containers (fusermount3: Operation not permitted). Your apps work as before, without encryption."));
    }

    /** What to do about one profile that can't be decrypted depends on whose it is. */
    void saysWhatToDoAboutOneThatCanNotBeDecrypted()
    {
        const QString google = words::notReadable({ QStringLiteral("Gmail"), QStringLiteral("Calendar"), QStringLiteral("Tasks") }, false);
        QVERIFY2(google.contains(QStringLiteral("the data of Gmail, Calendar and Tasks can't")) && google.contains(QStringLiteral("sign out of them and clear their data")), qPrintable(google));
        const QString slack = words::notReadable({ QStringLiteral("Slack") }, false);
        QVERIFY2(slack.contains(QStringLiteral("sign out of it and clear its data")), qPrintable(slack));
        const QString own = words::notReadable({ QStringLiteral("My\nown") }, true);
        QVERIFY2(own.contains(QStringLiteral("the data of My own can't")) && own.contains(QStringLiteral("remove that app with its data")), qPrintable(own));
        const QString held = words::inUse({ QStringLiteral("Alpha") });
        QVERIFY2(held.contains(QStringLiteral("a file of Alpha open")) && held.contains(QStringLiteral("in a moment")) && !held.contains(QStringLiteral("clear")), qPrintable(held));
        const QString left = words::leftAtQuit({ QStringLiteral("Gmail"), QStringLiteral("My\nown") });
        QVERIFY2(left.contains(QStringLiteral("Gmail and My own stayed unencrypted")) && left.contains(QStringLiteral("tries again")), qPrintable(left));

#ifdef Q_OS_WIN
        QVERIFY(words::beforeDecrypting(false, {}).constFirst().contains(QStringLiteral("ask again"))); // They would, and nobody may be surprised.
        QCOMPARE(words::beforeDecrypting(false, {}).size(), 3);
#else
        QCOMPARE(words::beforeDecrypting(false, {}).size(), 2);
#endif
        QVERIFY(words::beforeDecrypting(false, { QStringLiteral("Work") }).contains(QStringLiteral("The damaged file of Work is deleted.")));
        QVERIFY(words::beforeDecrypting(true, { QStringLiteral("Work"), QStringLiteral("Slack") }).contains(QStringLiteral("The damaged files of Work and Slack are deleted.")));
    }

    void withoutAnOpenApp()
    {
        HubSnapshot snapshot = preview::mockup();
        snapshot.activeId.clear();
        QCOMPARE(contentOf(snapshot).sections[0].groups.first().items.first().kind, panel::Kind::Note);
        for (ServiceRow& row : snapshot.services) { row.service.enabled = false; }
        const panel::Content content = contentOf(snapshot);
        QCOMPARE(content.sections.first().id, QStringLiteral("apps"));
        QCOMPARE(content.findGroup(QStringLiteral("apps.hidden"))->items.size(), 7);
        QVERIFY(content.find(QStringLiteral("apps.discord"))->badge.isEmpty()); // Nobody counts for a hidden app.
    }

    void actionsReachTheApplication()
    {
        Application app;
        app.snapshot = preview::sample();
        const auto act = [&](const char* id, auto pick)
        {
            const panel::Content content = contentOf(app.snapshot);
            const panel::Item* item = content.find(QString::fromLatin1(id));
            app.calls.clear();
            if (!item) { return QStringLiteral("no such item"); }
            const bool done = panel::perform(pick(*item), app.snapshot, app);
            return done ? app.calls.join(u'|') : QStringLiteral("not here");
        };
        const auto itself = [](const panel::Item& item) { return item.action; };
        const auto command = [](const panel::Item& item) { return item.command.action; };
        const auto less = [](const panel::Item& item) { return item.less.action; };
        const auto more = [](const panel::Item& item) { return item.more.action; };
        const auto reset = [](const panel::Item& item) { return item.reset.action; };

        QCOMPARE(act("app.reload", command), QStringLiteral("no such item")); // The title bar and the menu have it.
        app.calls.clear();
        QVERIFY(panel::perform({ panel::Verb::Reload, QStringLiteral("gmail") }, app.snapshot, app));
        QCOMPARE(app.calls, QStringList { QStringLiteral("reload 0") });
        QCOMPARE(act("app.permissions", command), QStringLiteral("no such item"));
        app.snapshot.services[0].hasRememberedPermissions = true;
        QCOMPARE(act("app.permissions", command), QStringLiteral("resetPermissions gmail"));
        QCOMPARE(idsOf(contentOf(app.snapshot).findGroup(QStringLiteral("app.leaving"))).join(u' '), QStringLiteral("app.away"));
        QCOMPARE(act("app.edit", command), QStringLiteral("not here")); // It needs a window to ask in.
        QCOMPARE(act("app.browser", command), QStringLiteral("browser gmail"));
        QCOMPARE(act("app.test", command), QStringLiteral("testAlert gmail"));
        QCOMPARE(act("app.popups", itself), QStringLiteral("notifications gmail 0 1"));
        QCOMPARE(act("app.unread", itself), QStringLiteral("notifications gmail 0 0"));
        const auto option = [](int which) { return [which](const panel::Item& item) { return item.choose(which); }; };
        QCOMPARE(act("app.awake", option(2)), QStringLiteral("unused gmail awake"));
        QCOMPARE(act("app.awake", option(1)), QStringLiteral("unused gmail check"));
        QCOMPARE(act("app.awake", option(0)), QStringLiteral("unused gmail sleep"));
        app.snapshot.activeId = QStringLiteral("discord");
        QCOMPARE(act("app.awake", itself), QStringLiteral("unused discord awake"));
        QCOMPARE(act("app.awake", itself), QStringLiteral("unused discord sleep"));
        app.snapshot.activeId = QStringLiteral("gmail");
        QCOMPARE(act("app.zoom", more), QStringLiteral("zoom gmail 1.1"));
        QCOMPARE(act("app.zoom", reset), QStringLiteral("zoom gmail 1"));
        QCOMPARE(act("app.place", more), QStringLiteral("reorder discord,gmail,messenger,slack,teams,app-1,app-2"));
        QCOMPARE(act("app.place", less), QStringLiteral("reorder gmail,discord,messenger,slack,teams,app-1,app-2"));
        QCOMPARE(act("app.clear", command), QStringLiteral("clearData gmail"));
        QCOMPARE(act("apps.slack", command), QStringLiteral("sleep slack"));
        QCOMPARE(act("apps.teams", itself), QStringLiteral("select teams"));
        QCOMPARE(act("apps.messenger", command), QStringLiteral("enable messenger 1"));
        QCOMPARE(act("settings.version", command), QStringLiteral("checkUpdates"));
        const auto thisComputer = [](const panel::Item& item) { return item.choose(0); };
        const auto passphrase = [](const panel::Item& item) { return item.choose(1); };
        QCOMPARE(act("settings.openedWith", thisComputer), QString()); // As it is.
        QCOMPARE(act("settings.openedWith", passphrase), QStringLiteral("passphrase %1").arg(int(PassphraseStep::Set)));
        app.snapshot.protection.key = DiskProtection::Key::Passphrase;
        QCOMPARE(act("settings.openedWith", passphrase), QString());
        QCOMPARE(act("settings.openedWith", thisComputer), QStringLiteral("passphrase %1").arg(int(PassphraseStep::Remove)));
        QCOMPARE(act("settings.passphrase", command), QStringLiteral("passphrase %1").arg(int(PassphraseStep::Change)));
        QCOMPARE(act("settings.encrypt", itself), QStringLiteral("decrypt"));
        app.snapshot.protection = { .state = DiskProtection::State::Off };
        QCOMPARE(act("settings.encrypt", itself), QStringLiteral("encrypt"));

        QCOMPARE(act("settings.sleep", itself), QStringLiteral("settings"));
        QVERIFY(!app.snapshot.settings.memorySaver);
        QCOMPARE(act("settings.keepRunning", itself), QStringLiteral("settings"));
        QVERIFY(app.snapshot.settings.closeToTray);
        QVERIFY(!app.snapshot.settings.memorySaver); // One switch never undoes another.
        QCOMPARE(act("settings.sleepAfter", [](const panel::Item& item) { return item.choose(0); }), QStringLiteral("settings"));
        QCOMPARE(app.snapshot.settings.sleepAfterMinutes, contentOf(app.snapshot).find(QStringLiteral("settings.sleepAfter"))->options.first().value.toInt());
        QCOMPARE(act("settings.slow", itself), QStringLiteral("settings"));
        QVERIFY(!app.snapshot.settings.slowUnusedPages && !contentOf(app.snapshot).find(QStringLiteral("settings.slow"))->on);
        QCOMPARE(act("settings.slow", itself), QStringLiteral("settings"));
        QVERIFY(app.snapshot.settings.slowUnusedPages);
        QCOMPARE(act("settings.colours", [](const panel::Item& item) { return item.choose(1); }), QStringLiteral("settings"));
        QCOMPARE(app.snapshot.settings.appearance, Appearance::Light);
        QCOMPARE(act("settings.colours", [](const panel::Item& item) { return item.choose(1); }), QString()); // The same again: nothing.
        QCOMPARE(act("settings.theme", [](const panel::Item& item) { return item.choose(1); }), QStringLiteral("settings"));
        QCOMPARE(app.snapshot.settings.theme, QStringLiteral("other"));
        QCOMPARE(act("settings.dockHeight", more), QStringLiteral("settings"));
        QCOMPARE(app.snapshot.settings.dockHeight, 440);
        QCOMPARE(act("settings.titleBar", itself), QStringLiteral("settings"));
        QVERIFY(app.snapshot.settings.systemTitleBar);

        // One step, because the application may ask first: whoever says no keeps the app as it is, awake included.
        app.setWhenUnused(QStringLiteral("slack"), WhenUnused::StayAwake);
        app.calls.clear();
        QVERIFY(panel::perform({ panel::Verb::Hide, QStringLiteral("slack") }, app.snapshot, app));
        QCOMPARE(app.calls.join(u'|'), QStringLiteral("enable slack 0"));
        // An app that is gone by now.
        app.calls.clear();
        panel::perform({ panel::Verb::Zoom, QStringLiteral("gone"), 1 }, app.snapshot, app);
        panel::perform({ panel::Verb::UnreadCount, QStringLiteral("gone"), true }, app.snapshot, app);
        panel::perform({ panel::Verb::Move, QStringLiteral("gone"), 1 }, app.snapshot, app);
        QCOMPARE(app.calls, QStringList());
    }

    void railTilesAndMenu()
    {
        HubSnapshot snapshot = preview::sample();
        find(snapshot, "app-1").hasRememberedPermissions = true;
        const QVector<rail::Tile> tiles = rail::tiles(snapshot);
        QCOMPARE(tiles.size(), 6); // The hidden one has no place.
        QVERIFY(tiles[0].open);
        QCOMPARE(tiles[1].badge, QStringLiteral("99+"));
        QVERIFY(tiles[2].description.contains(QStringLiteral("3 new alerts")));
        QVERIFY(tiles[3].resting && !tiles[3].trouble);
        QVERIFY(tiles[4].trouble && !tiles[4].resting);
        QVERIFY(tiles[5].loading);
        QCOMPARE(tiles[1].description, words::describe(find(snapshot, "discord")));

        const auto labels = [&](const char* id)
        {
            QStringList result;
            for (const rail::MenuEntry& entry : rail::menu(snapshot, QString::fromLatin1(id))) { result.append(entry.text.isEmpty() ? QStringLiteral("-") : entry.text); }
            return result.join(u'|');
        };
        QCOMPARE(labels("gmail"), QStringLiteral("Reload|Sleep|-|Check every 5 min|Stay awake for alerts|Pop-up alerts|-|Edit…|Open in browser|Put into a folder|-|Hide"));
        QCOMPARE(labels("app-1"), QStringLiteral("Reload|Sleep|-|Stay awake for alerts|Pop-up alerts|-|Edit…|Open in browser|Reset site permissions|Put into a folder|-|Remove…"));
        QVERIFY(!rail::menu(snapshot, QStringLiteral("gmail"))[1].enabled); // The open app never sleeps.
        QVERIFY(rail::menu(snapshot, QStringLiteral("app-1"))[1].enabled);  // Its page failed, but still holds memory.
        QVERIFY(rail::menu(snapshot, QStringLiteral("gone")).isEmpty());
        // One tick at most. A press on that one takes it away, on the other it moves there.
        const auto ticks = [&](const QStringList& presses)
        {
            preview::Application app;
            for (const QString& press : presses)
            {
                for (const rail::MenuEntry& entry : rail::menu(app.snapshot, QStringLiteral("gmail")))
                {
                    if (entry.text == press) { panel::perform(entry.action, app.snapshot, app); }
                }
            }
            const QVector<rail::MenuEntry> menu = rail::menu(app.snapshot, QStringLiteral("gmail"));
            return QStringLiteral("%1%2").arg(menu[3].checked.value_or(false)).arg(menu[4].checked.value_or(false));
        };
        const QString check = QStringLiteral("Check every 5 min"), awake = QStringLiteral("Stay awake for alerts");
        QCOMPARE(ticks({}), QStringLiteral("00"));
        QCOMPARE(ticks({ check }), QStringLiteral("10"));
        QCOMPARE(ticks({ check, check }), QStringLiteral("00"));
        QCOMPARE(ticks({ check, awake }), QStringLiteral("01"));
        QCOMPARE(ticks({ awake, check }), QStringLiteral("10"));
        QCOMPARE(ticks({ check, awake, awake }), QStringLiteral("00"));
        QCOMPARE(rail::moreApps(0), QStringLiteral("More apps"));
        QCOMPARE(rail::moreApps(120), QStringLiteral("More apps: 99+ unread"));
        QCOMPARE(rail::openDock(0), QStringLiteral("Open Comms Hub dock"));
        QCOMPARE(rail::openDock(8), QStringLiteral("Open Comms Hub dock: 8 unread"));
        const int before = rail::unread(snapshot);
        ServiceRow more = *std::find_if(snapshot.services.cbegin(), snapshot.services.cend(), [](const ServiceRow& row) { return row.service.enabled; });
        more.badge = 7;
        snapshot.services.append(more);
        QCOMPARE(rail::unread(snapshot), before + 7);
        snapshot.services.last().service.enabled = false;   // Switched off, it is not in the rail either.
        QCOMPARE(rail::unread(snapshot), before);
    }
};

QTEST_GUILESS_MAIN(TestUiModel)
#include "tst_ui_model.moc"
