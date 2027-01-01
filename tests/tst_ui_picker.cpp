/**
 * @file tst_ui_picker.cpp
 * @brief Adding an app: what a word finds, without a widget, and then the sheet with the mouse and the keyboard.
 */
#include "core/Catalog.h"
#include "core/Programs.h"
#include "core/ConfigStore.h"
#include "core/Geometry.h"
#include "ui/PickerModel.h"
#include "ui/Words.h"
#include "ui/controls/Input.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/Text.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/window/PageFrame.h"
#include "ui_driver.h"

#include <QAccessible>
#include <QFile>
#include <QPixmapCache>
#include <QRadioButton>
#include <QScrollBar>

using namespace driver;

namespace
{

QStringList namesOf(const picker::Content& content)
{
    QStringList names;
    for (const picker::Row* row : content.rows()) { names.append(row->name); }
    return names;
}

ServiceRow added(const char* id, const QString& name, const char* address, bool enabled = true)
{
    ServiceRow entry = preview::row(QLatin1String(id), name, QLatin1String(address), QStringLiteral("builtin:globe"),
                                    enabled ? ServiceStatus::Idle : ServiceStatus::Disabled);
    entry.service.enabled = enabled;
    return entry;
}

/** The seven that come with the program, Tasks hidden, and Yahoo Mail added. */
HubSnapshot seven()
{
    HubSnapshot snapshot = preview::mockup();
    snapshot.services[2].service.enabled = false;
    snapshot.services.append(added("app-1", QStringLiteral("Yahoo Mail"), "https://mail.yahoo.com/"));
    return snapshot;
}

/** The open sheet, and what one can press in it. */
struct Adding
{
    Shell shell;
    QPointer<ServiceDialog> dialog;

    explicit Adding(const HubSnapshot& snapshot = seven(), QSize size = { 1280, 820 }) : shell(false, size, snapshot)
    {
        shell.window->editService(QString());
        dialog = shell.window->findChild<ServiceDialog*>();
        QVERIFY(dialog);
        QVERIFY(QTest::qWaitForWindowExposed(dialog));
    }

    /** The field with the focus, which is also asked for when it has none. */
    Input* field(int index = 0) const { return dialog->findChildren<Input*>().value(index); }
    AppPickerView* picker() const { return dialog->findChild<AppPickerView*>(); }
    AppFormView* form() const { return dialog->findChild<AppFormView*>(); }
    void type(const QString& text) const
    {
        field()->clear();
        QTest::keyClicks(field(), text);
    }
    /** Once the sheet listens to the mouse again. */
    void clickOn(const char* name) const
    {
        settle();
        QAbstractButton* button = buttonNamed(dialog, QString::fromUtf8(name));
        QVERIFY2(button, name);
        QTRY_COMPARE(hitAt(button), button);
        click(button);
        settle();
    }
    /** Whoever has the keyboard gets the key. */
    void press(Qt::Key key, Qt::KeyboardModifiers modifiers = {}) const { QTest::keyClick(dialog->focusWidget(), key, modifiers); }
    QString focus() const { return dialog->focusWidget() ? dialog->focusWidget()->accessibleName() : QString(); }
    QList<QAbstractButton*> rows() const
    {
        QList<QAbstractButton*> all;
        if (!picker()) { return all; }
        for (QAbstractButton* button : picker()->findChildren<QAbstractButton*>()) { if (button->isVisible() && button->accessibleName() != QStringLiteral("Close")) { all.append(button); } }
        return all;
    }
};

} // namespace

class TestUiPicker : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<ThemeHost> m_host;

private slots:
    void initTestCase_data() { eachTheme(); }
    void initTestCase() { m_host = std::make_unique<ThemeHost>([this] { return m_scale; }); }
    void init()
    {
        QFETCH_GLOBAL(QString, theme);
        wear(theme);
    }
    void cleanup()
    {
        expectNoWindows();
        m_scale = 1.0;
    }
    void cleanupTestCase() { m_host.reset(); }

    // ------------------------------------------------------------------------------------------------------- the model

    void whatStandsThereAtFirst()
    {
        const picker::Content content = picker::content(seven(), QString());
        QVERIFY(!content.searching);
        QCOMPARE(content.groups.size(), 2);
        QCOMPARE(content.groups.at(0).title, QStringLiteral("Mail and messages"));
        QCOMPARE(namesOf(content), QStringList({ QStringLiteral("Gmail"), QStringLiteral("Outlook"), QStringLiteral("Outlook for work"), QStringLiteral("Yahoo Mail"),
                                                 QStringLiteral("iCloud Mail"), QStringLiteral("Proton Mail"), QStringLiteral("AOL Mail"), QStringLiteral("GMX"),
                                                 QStringLiteral("WEB.DE"), QStringLiteral("Fastmail"), QStringLiteral("Google Messages"), QStringLiteral("WeChat"),
                                                 QStringLiteral("Tasks") }));
        QCOMPARE(content.description, QStringLiteral("12 ready-made apps below"));
        QCOMPARE(content.hint, QStringLiteral("Anything else: type or paste its web address above."));
        const QVector<const picker::Row*> rows = content.rows();
        QCOMPARE(rows.at(0)->spoken, QStringLiteral("Gmail, one more"));
        QCOMPARE(rows.at(2)->spoken, QStringLiteral("Outlook for work or school"));
        QCOMPARE(rows.at(3)->note, QStringLiteral("one more"));
        QCOMPARE(rows.at(5)->note, QString());
        QCOMPARE(rows.at(10)->spoken, QStringLiteral("Google Messages"));
        QCOMPARE(rows.at(11)->spoken, QStringLiteral("WeChat, opens its own window"));
        QCOMPARE(rows.at(12)->spoken, QStringLiteral("Tasks, hidden, shows it again"));
        QCOMPARE(rows.at(12)->app, QStringLiteral("tasks"));

        // Nothing hidden: no group for it. Spaces are nothing typed.
        HubSnapshot all = seven();
        all.services[2].service.enabled = true;
        QCOMPARE(picker::content(all, QStringLiteral("  ")).groups.size(), 1);
        QVERIFY(!picker::content(all, QStringLiteral("  ")).searching);

        // A ready-made app that is hidden can still be added once more. The group below shows it again.
        HubSnapshot hidden = seven();
        hidden.services[0].service.enabled = false;
        const picker::Content both = picker::content(hidden, {});
        QCOMPARE(both.groups.at(0).rows.at(0).kind, picker::Row::Kind::Offer);
        QCOMPARE(both.groups.at(0).rows.at(0).note, QStringLiteral("one more"));
        QCOMPARE(both.groups.at(1).rows.at(0).app, QStringLiteral("gmail"));
    }

    void aHiddenOneIsFoundFirst_data()
    {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<bool>("first");
        QTest::newRow("name") << QStringLiteral("gmail") << true;
        QTest::newRow("its own name") << QStringLiteral("priv") << true;
        QTest::newRow("company") << QStringLiteral("google mail") << true;
        QTest::newRow("mail address") << QStringLiteral("name@gmail.com") << true;
        QTest::newRow("domain") << QStringLiteral("gmail.com") << true;
        QTest::newRow("host") << QStringLiteral("mail.google.com") << true;
        QTest::newRow("a place in it") << QStringLiteral("https://mail.google.com/mail/u/1/") << false; // Meant for a new one.
    }
    void aHiddenOneIsFoundFirst()
    {
        QFETCH(QString, typed);
        QFETCH(bool, first);
        HubSnapshot snapshot = seven();
        snapshot.services[0].service.enabled = false;
        snapshot.services[0].service.name = QStringLiteral("Private");
        const picker::Content content = picker::content(snapshot, typed);
        const QVector<const picker::Row*> rows = content.rows();
        const auto kind = [&](picker::Row::Kind wanted) { return std::ranges::find_if(rows, [&](const picker::Row* row) { return row->kind == wanted; }) - rows.begin(); };
        QCOMPARE(kind(picker::Row::Kind::Hidden), first ? 0 : 1);
        if (typed != QStringLiteral("priv")) { QCOMPARE(kind(picker::Row::Kind::Offer), first ? 1 : 0); }
        QCOMPARE(std::ranges::count_if(rows, [](const picker::Row* row) { return row->kind == picker::Row::Kind::Hidden; }), 1);
        if (typed == QStringLiteral("gmail"))
        {
            QCOMPARE(rows.at(0)->note, QStringLiteral("hidden"));
            QCOMPARE(rows.at(1)->note, QStringLiteral("one more"));
            snapshot.services[0].service.name = QStringLiteral("Gmail");
            const picker::Start start = picker::start(*rows.at(1), snapshot);
            QCOMPARE(start.draft.name, QStringLiteral("Gmail 2"));
            QCOMPARE(start.nameHint, QStringLiteral("You already have Gmail, hidden. This one gets a sign-in of its own. A name like “Gmail work” tells them apart."));
        }
    }

    void whatAWordFinds_data()
    {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QStringList>("found");
        const auto finds = [](const char* typed, const QStringList& found) { QTest::newRow(typed) << QString::fromUtf8(typed) << found; };
        finds("proton", { "Proton Mail" });
        finds("PRO", { "Proton Mail" });
        finds("  proton  mail ", { "Proton Mail" });
        finds("proton m", { "Proton Mail" });
        finds("hotmail", { "Outlook" });
        finds("outlook", { "Outlook", "Outlook for work" });
        finds("work", { "Outlook for work" });
        finds("school", { "Outlook for work" });
        finds("google mail", { "Gmail" });
        finds("apple", { "iCloud Mail" });
        finds("web", { "WEB.DE" });
        finds("teams", { "Teams" });                        // Not in the list, but known.
        finds("task", { "Tasks", "Tasks" });                // Hidden, and once more.
        // Those named so first, and what one has already behind the others.
        const QStringList all { "iCloud Mail", "Proton Mail", "AOL Mail", "Gmail", "Yahoo Mail", "Outlook", "Outlook for work", "GMX", "WEB.DE", "Fastmail" };
        finds("mail", all);
        finds("email", { "Outlook", "Outlook for work", "iCloud Mail", "Proton Mail", "AOL Mail", "GMX", "WEB.DE", "Fastmail", "Gmail", "Yahoo Mail" });
        finds("pro mai", { "Proton Mail" });
        finds("mail proton", { "Proton Mail" });
        finds("work mail", { "Outlook for work" });
        finds("microsoft", { "Outlook", "Outlook for work", "Teams" });
        finds("web de", { "WEB.DE" });
        finds("facebook", { "Messenger" });
        // One's texts. "mail" does not mean them, see above.
        for (const char* word : { "messages", "message", "google messages", "android messages", "text", "texts", "Text messages", "texting", "SMS", "mms", "rcs", "android", "phone" })
        {
            finds(word, { "Google Messages" });
        }
        finds("messenger", { "Messenger" });
        finds("google", { "Tasks", "Calendar", "Tasks", "Google Messages", "Gmail" });
        finds("google chat", { "google chat" });            // Something else of Google's.
        finds("messages.google.com", { "Google Messages" });
        finds("messages.google.com/web/conversations", { "Google Messages" });
        finds("messages.google.com.evil.example", { "messages.google.com.evil.example" });
        for (const char* apples : { "imessage", "iMsg" }) { finds(apples, { QString::fromUtf8(apples) }); } // It has no page on the web.
        for (const char* wechat : { "wechat", "WeC", "we chat", "chat", "weixin", "微信", "tencent" }) { finds(wechat, { "WeChat" }); }
        finds("we", { "WEB.DE", "WeChat" });
        finds("web.wechat.com", { "web.wechat.com" });      // Its page is an address like any other.
        // Names nobody knows. None of them is the address of a computer in the house.
        for (const char* name : { "ail", "whatsapp", "intranet", "1", "my wiki", "St. Mary", "a/b testing", "Dr.: notes" }) { finds(name, { QString::fromUtf8(name) }); }
        // Addresses.
        finds("yahoo.com", { "Yahoo Mail", "yahoo.com" });  // The provider's name first, then what was written.
        finds("www.yahoo.de", { "Yahoo Mail", "www.yahoo.de" });
        finds("yahoo.com/news", { "yahoo.com" });           // A page of it, not one's mail.
        finds("http://mail.yahoo.com", { "Yahoo Mail", "mail.yahoo.com" });
        finds("proton.m", { "Proton Mail", "proton.m" });
        finds("a.mail.example", { "a.mail.example" });
        finds("www.facebook.com", { "www.facebook.com" });
        finds("yahoo.co.jp", { "yahoo.co.jp" });            // Another company.
        finds("gmx.com", { "GMX", "gmx.com" });
        finds("mail.yahoo.com", { "Yahoo Mail" });
        finds("mail.yahoo.com/d/folders/1", { "Yahoo Mail" });
        finds("https://mail.proton.me/u/0/inbox", { "Proton Mail" });
        finds("https://navigator.gmx.net/mail?sid=1", { "GMX" });
        finds("example.com", { "example.com" });
        finds("example.com:8443/x", { "example.com:8443" });
        finds("192.168.0.4", { "192.168.0.4" });
        finds("localhost:3000", { "localhost:3000" });
        finds("intranet/", { "intranet" });
        finds("http://intranet", { "intranet" });
        finds("mail.proton.me.evil.example", { "mail.proton.me.evil.example" });
        finds("https://mail.рroton.me/", { "mail.xn--roton-uye.me" }); // A Cyrillic letter.
        finds("https://my wiki", {});
        finds("htps://example.com", {});
        finds("example..com", {});
        finds("https://user@host.example", {});
        finds("javascript:alert(1)", {});
        finds("file:///etc/passwd", {});
        // Mail addresses.
        finds("name@yahoo.com", { "Yahoo Mail" });
        finds("Name@Hotmail.com", { "Outlook" });
        finds("name@pm.me", { "Proton Mail" });
        finds("name@pro", { "Proton Mail" });
        finds("Name <name@web.de>", { "WEB.DE" });
        finds("name@aim.com", { "AOL Mail" });
        finds("name@yahoo.co.jp", {});
        finds("name@", {});
        finds("name@example.com", {});
        finds("name@yahoo.com.example.com", {});
        finds("@", {});
    }

    void whatAWordFinds()
    {
        QFETCH(QString, typed);
        QFETCH(QStringList, found);
        const picker::Content content = picker::content(seven(), typed);
        QVERIFY(content.searching);
        QCOMPARE(namesOf(content), found);
        QVERIFY(content.answer.isEmpty() || found.isEmpty());
        QVERIFY(content.answer.isEmpty() || content.hint.isEmpty()); // One sentence at a time.
        // The groups stay, so that the sheet knows how high it is.
        QCOMPARE(content.groups.size(), 2);
    }

    void whatItSays()
    {
        const auto say = [](const char* typed) { return picker::content(seven(), QString::fromUtf8(typed)); };
        QCOMPARE(say("my wiki").answer, QString());
        QCOMPARE(say("my wiki").hint, QStringLiteral("Nothing ready-made by that name."));
        QCOMPARE(say("my wiki").rows().front()->note, QStringLiteral("its web address comes next"));
        QCOMPARE(say("name@Example.com").answer, QStringLiteral("Not known here: example.com. Type the address of its web mail."));
        QVERIFY(namesOf(say("Name <name@example.com>")).isEmpty()); // A mail address is no name.
        QVERIFY(!say("name@<b>x</b>.example").answer.contains(QStringLiteral("name@")));
        QCOMPARE(say("name@exam").answer, QString());       // Half typed.
        QCOMPARE(say("example.com").hint, QStringLiteral("Opens this address as an app of its own."));
        QCOMPARE(say("proton").hint, QStringLiteral("Anything else: type or paste its web address above."));
        QVERIFY(!say("https://user@host.example").answer.isEmpty());
        QVERIFY(say("https://user@host.example").answer != words::notReadyMade());

        // What Enter takes. "o" and "ou" find as many, but not the same.
        QCOMPARE(say("proton").heard, QStringLiteral("Proton Mail, 1 match"));
        QCOMPARE(say("yahoo").heard, QStringLiteral("Yahoo Mail, one more, 1 match"));
        QCOMPARE(say("outlook").heard, QStringLiteral("Outlook, 2 matches"));
        QCOMPARE(say("example.com").heard, QStringLiteral("Taken as a web address"));
        QCOMPARE(say("my wiki").heard, QStringLiteral("Nothing ready-made by that name. Enter takes it as a name, and the web address comes next."));
        QCOMPARE(say("name@exam").heard, QStringLiteral("No match yet"));
        QCOMPARE(say("proton").description, say("proton").heard);
        QCOMPARE(say("").heard, QString());

        // Whatever somebody pastes: quick, and no longer than a line.
        const picker::Content endless = picker::content(seven(), QString(10'000, u'x'));
        QVERIFY(namesOf(endless).join(QString()).size() <= 81);
        const picker::Content strange = picker::content(seven(), QStringLiteral("a\u202Eb\nc.example.com"));
        for (const picker::Row* row : strange.rows()) { QVERIFY(!row->name.contains(QChar(0x202E))); }
    }

    void whatTheFormBeginsWith()
    {
        const auto begin = [](const char* typed) { return picker::start(*picker::content(seven(), QString::fromUtf8(typed)).rows().front(), seven()); };
        picker::Start start = begin("name@proton.me");
        QCOMPARE(start.draft.name, QStringLiteral("Proton Mail"));
        QCOMPARE(start.draft.address, QStringLiteral("https://mail.proton.me/"));
        QCOMPARE(start.draft.icon, QStringLiteral("builtin:globe")); // The address decides; nothing new gets into the settings.
        QVERIFY(start.draft.id.isEmpty() && start.draft.enabled);
        QVERIFY(start.nameHint.isEmpty());

        start = begin("gmail");
        QCOMPARE(start.draft.name, QStringLiteral("Gmail 2"));
        QCOMPARE(start.draft.icon, QStringLiteral("builtin:gmail"));
        QCOMPARE(start.nameHint, QStringLiteral("You already have Gmail. This one gets a sign-in of its own. A name like “Gmail work” tells them apart."));
        HubSnapshot two = seven();
        two.services.append(added("app-2", QStringLiteral("gmail 2"), "https://example.com/"));
        QCOMPARE(picker::start(*picker::content(two, QStringLiteral("gmail")).rows().front(), two).draft.name, QStringLiteral("Gmail 3"));

        QCOMPARE(begin("https://mail.proton.me/u/1/inbox").draft.address, QStringLiteral("https://mail.proton.me/u/1/inbox"));
        QCOMPARE(begin("www.example.com/start").draft.name, QStringLiteral("example.com"));
        QCOMPARE(begin("www.example.com/start").draft.address, QStringLiteral("https://www.example.com/start"));
        QCOMPARE(begin("http://intranet").draft.name, QStringLiteral("intranet"));
        start = begin("  Team   wiki ");
        QCOMPARE(start.draft.name, QStringLiteral("Team wiki"));
        QCOMPARE(start.draft.address, QString());
        QCOMPARE(start.draft.icon, QStringLiteral("builtin:globe"));
        QCOMPARE(begin("Gmail 2").draft.name, QStringLiteral("Gmail 2"));

        // Nothing new gets into the settings for it.
        start = begin("text messages");
        QCOMPARE(start.draft.name, QStringLiteral("Google Messages"));
        QCOMPARE(start.draft.address, QStringLiteral("https://messages.google.com/web/"));
        QCOMPARE(start.draft.icon, QStringLiteral("builtin:globe"));
        QVERIFY(!start.draft.keepAlive);                    // As Discord and Messenger begin.
        for (const char* front : { "messages.google.com", "https://messages.google.com/", "http://messages.google.com" })
        {
            QCOMPARE(begin(front).draft.address, QStringLiteral("https://messages.google.com/web/"));
        }
        QCOMPARE(begin("https://messages.google.com/web/conversations/7").draft.address, QStringLiteral("https://messages.google.com/web/conversations/7"));

        // The front page of a host may only tell about the app.
        for (const char* front : { "discord.com", "https://discord.com/", "http://discord.com" }) { QCOMPARE(begin(front).draft.address, QStringLiteral("https://discord.com/app")); }
        QCOMPARE(begin("https://mail.google.com/?x=1").draft.address, QStringLiteral("https://mail.google.com/?x=1"));

        // GMX has a front page for each country, and the one that is typed says which.
        QCOMPARE(begin("name@gmx.net").draft.address, QStringLiteral("https://www.gmx.net/"));
        QCOMPARE(begin("name@gmx.at").draft.address, QStringLiteral("https://www.gmx.at/"));
        QCOMPARE(begin("name@gmx.com").draft.address, QStringLiteral("https://www.gmx.com/"));
        QCOMPARE(begin("gmx.co.uk").draft.address, QStringLiteral("https://www.gmx.com/"));
        QCOMPARE(begin("yahoo.com").draft.address, QStringLiteral("https://mail.yahoo.com/"));
        QCOMPARE(begin("mail.proton.me.evil.example").draft.icon, QStringLiteral("builtin:globe"));
        QCOMPARE(begin("https://mail.рroton.me/").draft.address, QStringLiteral("https://mail.xn--roton-uye.me/"));

        // An inner address of these two holds the number of a session. The country that was typed stays.
        QCOMPARE(begin("https://navigator.gmx.net/mail?sid=1234").draft.address, QStringLiteral("https://www.gmx.net/"));
        QCOMPARE(begin("https://www.gmx.com/mail/?sid=1234#x").draft.address, QStringLiteral("https://www.gmx.com/"));
        QCOMPARE(begin("https://navigator.web.de/mail?sid=1234").draft.address, QStringLiteral("https://web.de/"));
    }

    void adviceForEachProvider()
    {
        const auto advice = [](const char* address) { return words::advice(QUrl(QString::fromLatin1(address))); };
        for (const catalog::App& app : catalog::all())
        {
            const QString said = words::advice(app.address);
            QCOMPARE(said.isEmpty(), app.key == QLatin1StringView("gmail") || (!app.offered && app.title != catalog::Title::None));
            // What is said must agree with what the program does.
            QCOMPARE(said.contains(QStringLiteral("no unread count")), app.title == catalog::Title::None);
            QVERIFY(said.size() < 140);
        }
        QVERIFY(advice("https://www.gmx.net/").endsWith(QStringLiteral("change the address to www.gmx.com.")));
        for (const char* sure : { "https://www.gmx.com/", "https://www.gmx.at/", "https://www.gmx.ch/" }) { QVERIFY(!advice(sure).contains(QStringLiteral("www.gmx.com"))); }
        QVERIFY(advice("https://mail.proton.me.evil.example/").isEmpty());
    }

    // ------------------------------------------------------------------------------------------------ icons and colours

    void iconsAreDrawnAndDiffer()
    {
        QCOMPARE(iconLibrary().size(), 8);                  // The form's pictures, and what an older version knows.
        QStringList keys;
        for (const catalog::App& app : catalog::all()) { keys.append(app.key); }
        for (const programs::Program& program : programs::all()) { keys.append(program.key); }
        QVector<QImage> drawn;
        for (const QString& key : std::as_const(keys))
        {
            QFile file(QStringLiteral(":/icons/%1.svg").arg(key));
            QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(key));
            const QByteArray svg = file.readAll();
            for (const char* beyondTiny : { "<filter", "<mask", "<clipPath", "<style", "<image", "<script", "href=\"http" }) { QVERIFY2(!svg.contains(beyondTiny), qPrintable(key)); }
            Service service;
            service.icon = QStringLiteral("builtin:") + key;
            const QImage image = servicePixmap(service, {}, 24, 1.0, {}).toImage().convertToFormat(QImage::Format_ARGB32);
            QCOMPARE(image.size(), QSize(24, 24));
            for (qsizetype other = 0; other < drawn.size(); ++other)
            {
                int different = 0;
                for (int y = 0; y < 24; ++y)
                {
                    for (int x = 0; x < 24; ++x)
                    {
                        const QColor a = image.pixelColor(x, y);
                        const QColor b = drawn.at(other).pixelColor(x, y);
                        if (std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue()) + std::abs(a.alpha() - b.alpha()) > 90) { ++different; }
                    }
                }
                QVERIFY2(different > 90, qPrintable(key + QStringLiteral(" and ") + keys.at(other) + QStringLiteral(": %1").arg(different)));
            }
            drawn.append(image);
        }
    }

    void theAddressDecidesThePicture()
    {
        const auto drawn = [](const QString& name, const char* address, const char* icon = "builtin:globe", bool builtIn = false)
        {
            Service service;
            service.name = name;
            service.url = QUrl(QString::fromLatin1(address));
            service.icon = QLatin1String(icon);
            service.builtIn = builtIn;
            return servicePixmap(service, {}, 32, 1.0, {}).toImage();
        };
        const QString mine = QStringLiteral("E-mail");      // Adds nothing to the provider's name, see below.
        const QImage proton = drawn(mine, "https://mail.proton.me/u/0/", "builtin:proton");
        QCOMPARE(drawn(mine, "https://mail.proton.me/u/0/"), proton); // Also for whoever typed it by hand long ago.
        QVERIFY(drawn(mine, "https://mail.proton.me.evil.example/") != proton);
        QVERIFY(drawn(mine, "http://mail.proton.me/") != proton);
        QCOMPARE(drawn(mine, "https://mail.proton.me/", "builtin:slack"), drawn(mine, "https://example.com/", "builtin:slack")); // A chosen one stays.
        QCOMPARE(drawn(mine, "https://mail.proton.me/", "builtin:globe", true), drawn(mine, "https://example.com/", "builtin:globe", true));
        // A second Gmail without a picture keeps its letter: that one is there to choose, and somebody did not.
        QVERIFY(drawn(mine, "https://mail.google.com/mail/") != drawn(mine, "https://mail.google.com/mail/", "builtin:gmail"));
    }

    /** Several accounts of one provider have the same picture. A small sign says which is which. */
    void accountsCanBeToldApart()
    {
        const auto drawn = [](const char* name, const char* address, const char* icon = "builtin:globe", bool builtIn = false, int side = 32)
        {
            Service service;
            service.name = QString::fromUtf8(name);
            service.url = QUrl(QString::fromLatin1(address));
            service.icon = QLatin1String(icon);
            service.builtIn = builtIn;
            return servicePixmap(service, {}, side, 1.0, {}).toImage();
        };
        const auto yahoo = [&](const char* name) { return drawn(name, "https://mail.yahoo.com/"); };
        const QImage plain = yahoo("Yahoo Mail");
        for (const char* same : { "yahoo", "Yahoo! Mail", "Mail", "E-Mail", "mail.yahoo.com", "ymail", "", "  ", "\u2014" }) { QVERIFY2(yahoo(same) == plain, same); }
        const QImage second = yahoo("Yahoo Mail 2");
        QVERIFY(second != plain);
        QCOMPARE(yahoo("2"), second);
        QVERIFY(yahoo("Yahoo Mail 3") != second);
        QVERIFY(yahoo("Yahoo work") != plain && yahoo("Yahoo work") != second);
        QCOMPARE(yahoo("Yahoo Work"), yahoo("work"));
        // At the lower left alone. A count and a failure stand at the right.
        for (int y = 0; y < 32; ++y) { for (int x = 0; x < 32; ++x) { if (x >= 18 || y < 14) { QCOMPARE(second.pixel(x, y), plain.pixel(x, y)); } } }

        QCOMPARE(drawn("Outlook for work", "https://outlook.office.com/mail/"), drawn("Outlook", "https://outlook.office.com/mail/"));
        QVERIFY(drawn("Gmail 2", "https://mail.google.com/mail/", "builtin:gmail") != drawn("Gmail", "https://mail.google.com/mail/", "builtin:gmail"));
        // Neither those that come with the program, nor a picture that somebody chose, nor one too small to read.
        QCOMPARE(drawn("Post", "https://mail.google.com/mail/", "builtin:gmail", true), drawn("Gmail", "https://mail.google.com/mail/", "builtin:gmail", true));
        QCOMPARE(drawn("Work", "https://mail.yahoo.com/", "builtin:slack"), drawn("Slack", "https://mail.yahoo.com/", "builtin:slack"));
        QCOMPARE(drawn("Work", "https://mail.yahoo.com/", "builtin:globe", false, 16), drawn("Yahoo", "https://mail.yahoo.com/", "builtin:globe", false, 16));
    }

    void coloursCanBeSeen()
    {
        QFETCH_GLOBAL(QString, theme);
        for (const Appearance appearance : { Appearance::Dark, Appearance::Light })
        {
            wear(theme, appearance);
            const Colours& colours = theme::colours();
            for (const catalog::App& app : catalog::all())
            {
                Service service;
                service.id = QStringLiteral("app-1");
                service.name = app.name;
                service.url = app.address;
                service.icon = catalog::iconOf(app);
                const QColor mark = theme::current().appColour(service);
                if (!app.offered || app.key == QLatin1StringView("gmail")) { continue; }
                // It has one in the table. All others get theirs by their name.
                for (const char* other : { "a", "b", "c" })
                {
                    service.name = QLatin1String(other);
                    QCOMPARE(theme::current().appColour(service), mark);
                }
                for (const QColor& ground : { colours.frame, colours.group, colours.chosen })
                {
                    QVERIFY2(contrast(mark, ground) >= 3.0, qPrintable(app.name + QStringLiteral(" %1").arg(contrast(mark, ground))));
                }
            }
        }
    }

    /** In the rail, with the catalogue's icons and with letters: a sleeping app is seen, and seen to sleep. */
    void aSleepingAppIsSeen()
    {
        QFETCH_GLOBAL(QString, theme);
        QList<Service> services;
        const auto add = [&services](const QString& name, const QUrl& url, const QString& icon)
        {
            Service service;
            service.id = name;
            service.name = name;
            service.url = url;
            service.icon = icon;
            services.append(service);
        };
        for (const catalog::App& app : catalog::all()) { add(app.name, app.address, catalog::iconOf(app)); }
        for (char letter = 'A'; letter <= 'Z'; ++letter)
        {
            const QString name = QChar::fromLatin1(letter);
            add(name, QUrl(QStringLiteral("https://%1.example/").arg(name)), QStringLiteral("letter"));
        }
        for (const Appearance appearance : { Appearance::Dark, Appearance::Light })
        {
            wear(theme, appearance);
            const Theme& look = theme::current();
            const QColor ground = look.colours().frame;
            const double side = look.measure(look.measures().tileIcon);
            const QSize size(qRound(side) + 4, qRound(side) + 4);
            const auto draw = [&](const Service& service, bool resting)
            {
                QImage image(size * 2, QImage::Format_RGB32);
                image.setDevicePixelRatio(2);
                image.fill(ground);
                rail::Tile tile;
                tile.service = service;
                tile.resting = resting;
                QPainter painter(&image);
                look.paintTile(painter, QRectF(QPointF(0, 0), size), tile, {}, { .rest = resting ? 1.0 : 0.0 });
                painter.end();
                return image;
            };
            // Type is paler on its light ground.
            const double wanted = !look.setting().dark && theme == QLatin1String("type") ? 1.7 : 3.0;
            for (const Service& service : std::as_const(services))
            {
                double weights[2] {};                       // How much there is of it, by size and by colour.
                std::vector<double> contrasts;
                for (const bool resting : { false, true })
                {
                    const QImage image = draw(service, resting);
                    contrasts.clear();
                    for (int y = 0; y < image.height(); ++y)
                    {
                        for (int x = 0; x < image.width(); ++x)
                        {
                            const QColor pixel = image.pixelColor(x, y);
                            contrasts.push_back(contrast(pixel, ground));
                            weights[resting] += std::abs(pixel.red() - ground.red()) + std::abs(pixel.green() - ground.green()) + std::abs(pixel.blue() - ground.blue());
                        }
                    }
                }
                // By the strongest part that is as large as a stroke of it: the rest of a picture may be as light as the ground.
                std::ranges::sort(contrasts, std::greater<>());
                const double seen = contrasts[size_t(side * side * 4 * .75 * .75 * .02)];
                const QString what = QStringLiteral("%1, %2: %3 to 1, %4 of the awake one").arg(service.name, look.setting().dark ? QStringLiteral("dark") : QStringLiteral("light")).arg(seen).arg(weights[1] / weights[0]);
                QVERIFY2(seen >= wanted, qPrintable(what));
                QVERIFY2(weights[1] < weights[0] * .65, qPrintable(what));
            }
        }
    }

    // ------------------------------------------------------------------------------------------------------- the sheet

    void aWordAndEnterTwice()
    {
        Adding adding;
        QCOMPARE(adding.focus(), QStringLiteral("Name or web address"));
        QVERIFY(!adding.form());
        const int height = adding.dialog->height();
        const int width = adding.dialog->width();
        const QPoint place = adding.dialog->pos();
        adding.type(QStringLiteral("pro"));
        QCOMPARE(adding.rows().size(), 1);
        QCOMPARE(adding.dialog->height(), height);          // Nothing jumps while one types.
        adding.press(Qt::Key_Return);
        settle();
        QVERIFY(!adding.picker());
        QVERIFY(adding.form());
        QCOMPARE(adding.dialog->width(), width);
        QCOMPARE(adding.dialog->pos(), place);
        QCOMPARE(adding.field(0)->text(), QStringLiteral("Proton Mail"));
        QCOMPARE(adding.field(0)->selectedText(), QStringLiteral("Proton Mail"));
        QCOMPARE(adding.focus(), QStringLiteral("Name"));
        QCOMPARE(adding.field(1)->text(), QStringLiteral("https://mail.proton.me/"));
        QVERIFY(shows<Label>(adding.dialog, QStringLiteral("Tick “Keep me signed in”")));
        auto* picture = buttonNamed<QRadioButton>(adding.dialog, QStringLiteral("Proton Mail"));
        QVERIFY(picture && picture->isChecked());
        QCOMPARE(adding.dialog->findChildren<QRadioButton*>().size(), 8);

        // A held Enter is one Enter.
        QKeyEvent held(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"), true);
        QApplication::sendEvent(adding.dialog->focusWidget(), &held);
        settle();
        QVERIFY(adding.dialog);
        QVERIFY(adding.shell.app.calls.isEmpty());

        adding.press(Qt::Key_Return);
        settle();
        QVERIFY(!adding.dialog);
        QCOMPARE(adding.shell.app.calls, QStringList(QStringLiteral("save Proton Mail")));
        QCOMPARE(adding.shell.app.lastDraft.name, QStringLiteral("Proton Mail"));
        QCOMPARE(adding.shell.app.lastDraft.address, QStringLiteral("https://mail.proton.me/"));
        QCOMPARE(adding.shell.app.lastDraft.icon, QStringLiteral("builtin:globe"));
        QVERIFY(adding.shell.app.lastDraft.id.isEmpty());
    }

    /** There is no form for it: nothing can be named or typed that would lead anywhere else. */
    void aProgramGoesStraightIntoTheRail()
    {
        Adding adding;
        adding.clickOn("WeChat, opens its own window");
        QVERIFY(!adding.dialog);
        QCOMPARE(adding.shell.app.calls, QStringList { QStringLiteral("add program:wechat") });
        QCOMPARE(adding.shell.app.snapshot.programs.size(), 1);

        // Once more by the keyboard. There is one button for it, however often one asks.
        const picker::Content content = picker::content(adding.shell.app.snapshot, QStringLiteral("wechat"));
        QCOMPARE(content.found.size(), 1);
        QCOMPARE(content.found.front().note, QStringLiteral("added"));
        QCOMPARE(content.heard, QStringLiteral("WeChat, added, opens its own window, 1 match"));
        Adding again(adding.shell.app.snapshot);
        again.type(QStringLiteral("wechat"));
        again.press(Qt::Key_Return);
        settle();
        QVERIFY(!again.dialog);
        QCOMPARE(again.shell.app.calls, QStringList { QStringLiteral("add program:wechat") });
    }

    /** Half of the sheet is enough for each of them, also for somebody who has them all. */
    void theyStandInTwoColumns()
    {
        HubSnapshot all = seven();
        for (const catalog::App& app : catalog::all()) { all.services.append(added(app.key.data(), app.name, app.address.toString().toLatin1().constData())); }
        for (const HubSnapshot& snapshot : { seven(), all })
        {
            Adding adding(snapshot);
            QSet<int> columns;
            for (const QAbstractButton* row : adding.rows()) { columns.insert(row->x()); }
            QCOMPARE(columns.size(), 2);
            adding.dialog->reject();
            settle();
        }
    }

    void anyOtherAddress()
    {
        Adding adding;
        adding.type(QStringLiteral("example.com"));
        adding.press(Qt::Key_Return);
        settle();
        QCOMPARE(adding.field(0)->selectedText(), QStringLiteral("example.com"));
        QVERIFY(buttonNamed<QRadioButton>(adding.dialog, QStringLiteral("Generic Web App"))->isChecked());
        // The picture follows the address, and so does the advice.
        adding.field(1)->clear();
        QTest::keyClicks(adding.field(1), QStringLiteral("www.gmx.com"));
        QVERIFY(buttonNamed<QRadioButton>(adding.dialog, QStringLiteral("GMX")));
        QVERIFY(shows<Label>(adding.dialog, QStringLiteral("It gives no unread count and no alerts here.")));
        adding.field(1)->clear();
        QTest::keyClicks(adding.field(1), QStringLiteral("example.com"));
        adding.press(Qt::Key_Return);
        QCOMPARE(adding.shell.app.lastDraft.address, QStringLiteral("example.com"));
        settle();
        QVERIFY(!adding.dialog);
    }

    void aMailAddressGoesNowhere()
    {
        Adding adding;
        adding.type(QStringLiteral("name@yahoo.com"));
        adding.press(Qt::Key_Return);
        settle();
        adding.press(Qt::Key_Return);
        settle();
        const ServiceDraft& draft = adding.shell.app.lastDraft;
        QCOMPARE(draft.name, QStringLiteral("Yahoo Mail 2"));
        for (const QString& saved : { draft.id, draft.name, draft.address, draft.icon, draft.iconFile, adding.shell.app.calls.join(u' ') }) { QVERIFY(!saved.contains(u'@')); }
    }

    void nothingFound()
    {
        Adding adding;
        adding.press(Qt::Key_Return);                       // Nothing typed yet: it means nothing.
        settle();
        QVERIFY(adding.picker());
        adding.type(QStringLiteral("name@example.com"));
        QVERIFY(adding.rows().isEmpty());
        QVERIFY(shows<Label>(adding.dialog, words::noMailbox(QStringLiteral("example.com"))));
        QCOMPARE(adding.field()->accessibleDescription(), words::noMailbox(QStringLiteral("example.com")));
        for (const Qt::Key key : { Qt::Key_Return, Qt::Key_Enter, Qt::Key_Down }) { adding.press(key); }
        settle();
        QVERIFY(adding.dialog && adding.picker());
        QVERIFY(adding.shell.app.calls.isEmpty());
        adding.press(Qt::Key_Escape);
        settle();
        QVERIFY(!adding.dialog);
    }

    /** As before there was a first step: the name, Tab, the address, Enter. */
    void aNameNobodyKnows()
    {
        for (const Qt::Key on : { Qt::Key_Tab, Qt::Key_Return })
        {
            Adding adding;
            adding.type(QStringLiteral("Team wiki"));
            QCOMPARE(adding.rows().size(), 1);
            QVERIFY(shows<Label>(adding.dialog, words::notReadyMade()));
            adding.press(on);
            QVERIFY(adding.form());
            QTest::keyClicks(adding.dialog->focusWidget(), QStringLiteral("wiki.example.com")); // At once, without a wait.
            settle();
            QCOMPARE(adding.field(0)->text(), QStringLiteral("Team wiki"));
            QCOMPARE(adding.field(1)->text(), QStringLiteral("wiki.example.com"));
            adding.press(Qt::Key_Return);
            settle();
            QVERIFY(!adding.dialog);
            QCOMPARE(adding.shell.app.lastDraft.name, QStringLiteral("Team wiki"));
            QCOMPARE(adding.shell.app.lastDraft.address, QStringLiteral("wiki.example.com"));
        }

        // Without an address nothing is added.
        Adding adding;
        adding.type(QStringLiteral("whatsapp"));
        adding.press(Qt::Key_Return);
        adding.press(Qt::Key_Return);
        settle();
        QVERIFY(adding.form());
        QCOMPARE(adding.focus(), QStringLiteral("Web address"));
        QVERIFY(adding.shell.app.calls.isEmpty());
        adding.dialog->reject();
    }

    void anotherSearchFromWhereverOneIs()
    {
        Adding adding;
        adding.type(QStringLiteral("yahoo"));
        adding.press(Qt::Key_Tab);
        QTest::keyClicks(adding.dialog->focusWidget(), QStringLiteral("gmail"));
        QCOMPARE(adding.field()->text(), QStringLiteral("gmail")); // Not "yahoogmail".
        adding.press(Qt::Key_Tab);
        adding.press(Qt::Key_Tab);
        QCOMPARE(adding.focus(), QStringLiteral("Close"));
        QTest::keyClicks(adding.dialog->focusWidget(), QStringLiteral("gmx"));
        QCOMPARE(adding.field()->text(), QStringLiteral("gmx"));
        // Who went to the rows with an arrow is still searching for the same.
        adding.field()->clear();
        adding.press(Qt::Key_O);
        adding.press(Qt::Key_Down);
        QTest::keyClicks(adding.dialog->focusWidget(), QStringLiteral("utl"));
        QCOMPARE(adding.field()->text(), QStringLiteral("outl"));
        adding.dialog->reject();
    }

    void backAndForthKeepsTheForm()
    {
        Adding adding;
        adding.type(QStringLiteral("proton"));
        adding.press(Qt::Key_Return);
        QTest::keyClicks(adding.dialog->focusWidget(), QStringLiteral("Work"));
        adding.clickOn("Back");
        adding.press(Qt::Key_Return);
        settle();
        QCOMPARE(adding.field(0)->text(), QStringLiteral("Work"));
        adding.clickOn("Back");
        adding.type(QStringLiteral("gmx"));
        adding.press(Qt::Key_Return);
        settle();
        QCOMPARE(adding.field(0)->text(), QStringLiteral("GMX"));
        QCOMPARE(adding.field(1)->text(), QStringLiteral("https://www.gmx.net/"));
        adding.dialog->reject();
    }

    /** Pressed twice, the second Space is no letter of the name. */
    void aDoubleSpace()
    {
        Adding adding;
        adding.press(Qt::Key_Down);
        adding.press(Qt::Key_Down);
        adding.press(Qt::Key_Space);
        QVERIFY(adding.form());
        adding.press(Qt::Key_Space);
        settle();
        QCOMPARE(adding.field(0)->text(), QStringLiteral("Outlook"));
        QTest::keyClicks(adding.dialog->focusWidget(), QStringLiteral("My mail"));
        QCOMPARE(adding.field(0)->text(), QStringLiteral("My mail"));
        adding.dialog->reject();
    }

    void aSecondOneAndAHiddenOne()
    {
        {
            Adding adding;
            adding.clickOn("Gmail, one more");
            settle();
            QCOMPARE(adding.field(0)->text(), QStringLiteral("Gmail 2"));
            QVERIFY(shows<Label>(adding.dialog, QStringLiteral("You already have Gmail.")));
            QVERIFY(buttonNamed<QRadioButton>(adding.dialog, QStringLiteral("Gmail"))->isChecked());
            QCOMPARE(adding.dialog->findChildren<QRadioButton*>().size(), 8);
            adding.press(Qt::Key_Return);
            QCOMPARE(adding.shell.app.lastDraft.icon, QStringLiteral("builtin:gmail"));
        }
        settle();
        HubSnapshot snapshot = seven();
        snapshot.services[0].service.enabled = false;
        snapshot.activeId = QStringLiteral("slack");
        for (const char* name : { "Gmail, hidden, shows it again", "Tasks, hidden, shows it again" })
        {
            Adding adding(snapshot);
            QVERIFY(buttonNamed(adding.dialog, QStringLiteral("Gmail, one more")));
            click(buttonNamed(adding.dialog, QLatin1String(name)));
            settle();
            QVERIFY(!adding.dialog);
            const QString id = QString::fromLatin1(name).startsWith(u'G') ? QStringLiteral("gmail") : QStringLiteral("tasks");
            QCOMPARE(adding.shell.app.calls, QStringList({ QStringLiteral("enable %1 1").arg(id), QStringLiteral("select ") + id }));
            QCOMPARE(adding.shell.app.snapshot.services.size(), 8); // Shown, not added.
        }

        // The program may take the window away in the middle of it.
        Adding adding(snapshot);
        adding.shell.app.onCall = [&](const QString&) { adding.shell.app.hosts.clear(); adding.shell.window.reset(); };
        click(buttonNamed(adding.dialog, QStringLiteral("Tasks, hidden, shows it again")));
        settle();
        QVERIFY(!adding.dialog);
    }

    void backKeepsWhatWasTyped()
    {
        Adding adding;
        adding.type(QStringLiteral("outlook"));
        adding.press(Qt::Key_Down);
        QCOMPARE(adding.focus(), QStringLiteral("Outlook for work or school"));
        adding.press(Qt::Key_Return);
        settle();
        QCOMPARE(adding.field(0)->text(), QStringLiteral("Outlook for work"));
        adding.clickOn("Back");
        settle();
        QVERIFY(adding.picker() && !adding.form());
        QCOMPARE(adding.field()->text(), QStringLiteral("outlook"));
        QCOMPARE(adding.rows().size(), 2);
        // It is as high as when it was opened, even though it began with a search this time.
        const int height = adding.dialog->height();
        adding.field()->clear();
        QCOMPARE(adding.dialog->height(), height);
        QCOMPARE(adding.rows().size(), 13);
        adding.press(Qt::Key_Escape);
        settle();
        QVERIFY(!adding.dialog);
        QVERIFY(adding.shell.app.calls.isEmpty());

        // Editing has neither a first step nor a way there.
        Shell shell;
        shell.window->editService(QStringLiteral("app-1"));
        auto* dialog = shell.window->findChild<ServiceDialog*>();
        QVERIFY(dialog->findChild<AppFormView*>() && !dialog->findChild<AppPickerView*>());
        QVERIFY(!buttonNamed(dialog, QStringLiteral("Back")));
        dialog->reject();
    }

    void theKeyboardAlone()
    {
        Adding adding;
        QCOMPARE(adding.field()->accessibleDescription(), QStringLiteral("12 ready-made apps below"));
        // One stop for the list, however long it is.
        adding.press(Qt::Key_Tab);
        QCOMPARE(adding.focus(), QStringLiteral("Gmail, one more"));
        adding.press(Qt::Key_Tab);
        QCOMPARE(adding.focus(), QStringLiteral("Close"));
        adding.press(Qt::Key_Tab);
        QCOMPARE(adding.focus(), QStringLiteral("Name or web address"));

        // Arrows go where they point: two columns, read downwards.
        adding.press(Qt::Key_Down);
        QCOMPARE(adding.focus(), QStringLiteral("Gmail, one more"));
        adding.press(Qt::Key_Down);
        QCOMPARE(adding.focus(), QStringLiteral("Outlook"));
        adding.press(Qt::Key_Right);
        QCOMPARE(adding.focus(), QStringLiteral("GMX"));
        adding.press(Qt::Key_Left);
        QCOMPARE(adding.focus(), QStringLiteral("Outlook"));
        adding.press(Qt::Key_End);
        QCOMPARE(adding.focus(), QStringLiteral("Tasks, hidden, shows it again"));
        adding.press(Qt::Key_Down);
        QCOMPARE(adding.focus(), QStringLiteral("Tasks, hidden, shows it again"));
        adding.press(Qt::Key_Up);
        QCOMPARE(adding.focus(), QStringLiteral("Proton Mail"));
        adding.press(Qt::Key_Tab);
        adding.press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(adding.focus(), QStringLiteral("Proton Mail")); // Where one was.
        adding.press(Qt::Key_Home);
        QCOMPARE(adding.focus(), QStringLiteral("Gmail, one more"));
        adding.press(Qt::Key_Up);
        QCOMPARE(adding.focus(), QStringLiteral("Name or web address"));

        // A letter on a row belongs to the search.
        adding.press(Qt::Key_Down);
        QTest::keyClicks(adding.dialog->focusWidget(), QStringLiteral("f"));
        QCOMPARE(adding.focus(), QStringLiteral("Name or web address"));
        QTest::keyClicks(adding.dialog->focusWidget(), QStringLiteral("ast"));
        QCOMPARE(adding.field()->text(), QStringLiteral("fast"));
        adding.press(Qt::Key_Tab);
        QCOMPARE(adding.focus(), QStringLiteral("Fastmail"));
        adding.press(Qt::Key_Space);
        settle();
        QVERIFY(adding.form());
        adding.press(Qt::Key_Escape);
        settle();
        QVERIFY(!adding.dialog);
    }

    void rowsAreButtonsForAScreenReader()
    {
        Adding adding;
        QCOMPARE(adding.rows().size(), 13);
        for (QAbstractButton* row : adding.rows())
        {
            QAccessibleInterface* spoken = QAccessible::queryAccessibleInterface(row);
            QVERIFY(spoken);
            QCOMPARE(spoken->role(), QAccessible::Button);
            QVERIFY(!spoken->text(QAccessible::Name).isEmpty());
            QCOMPARE(row->focusPolicy() & Qt::ClickFocus, 0);
        }
    }

    void theListFollowsTheApplication()
    {
        Adding adding;
        adding.type(QStringLiteral("t"));
        QVERIFY(buttonNamed(adding.dialog, QStringLiteral("Tasks, hidden, shows it again")));
        // Meanwhile it is shown, from another window; then it goes.
        adding.shell.app.setServiceEnabled(QStringLiteral("tasks"), true);
        QVERIFY(!buttonNamed(adding.dialog, QStringLiteral("Tasks, hidden, shows it again")));
        QVERIFY(buttonNamed(adding.dialog, QStringLiteral("Tasks, one more")));
        QCOMPARE(adding.rows().size(), 4);                  // It, Teams, what one has one's texts in, and what Tencent makes.
        QCOMPARE(adding.field()->text(), QStringLiteral("t"));
        QVERIFY(adding.field()->hasFocus() || adding.dialog->focusWidget() == adding.field());
        adding.field()->clear();
        QCOMPARE(adding.rows().size(), 12);

        // The one with the keyboard goes: the field takes over.
        adding.shell.app.setServiceEnabled(QStringLiteral("tasks"), false);
        adding.press(Qt::Key_Down);
        adding.press(Qt::Key_End);
        QCOMPARE(adding.focus(), QStringLiteral("Tasks, hidden, shows it again"));
        adding.shell.app.setServiceEnabled(QStringLiteral("tasks"), true);
        QCOMPARE(adding.focus(), QStringLiteral("Name or web address"));
        adding.dialog->reject();
    }

    void anotherLookInBothSteps()
    {
        QFETCH_GLOBAL(QString, theme);
        Adding adding;
        adding.type(QStringLiteral("outlook"));
        adding.field()->setCursorPosition(3);
        const auto others = [&] { for (const ThemeEntry& entry : ThemeHost::table()) { if (entry.id != theme) { wear(entry.id, Appearance::Light); } } };
        others();
        settle();
        QCOMPARE(adding.field()->text(), QStringLiteral("outlook"));
        QCOMPARE(adding.field()->cursorPosition(), 3);
        QCOMPARE(adding.focus(), QStringLiteral("Name or web address"));
        QCOMPARE(adding.rows().size(), 2);
        adding.press(Qt::Key_Down);
        wear(theme);
        settle();
        QCOMPARE(adding.focus(), QStringLiteral("Outlook for work or school"));
        adding.press(Qt::Key_Return);
        settle();
        others();
        settle();
        QCOMPARE(adding.field(0)->selectedText(), QStringLiteral("Outlook for work"));
        QVERIFY(buttonNamed(adding.dialog, QStringLiteral("Back")));
        QVERIFY(buttonNamed<QRadioButton>(adding.dialog, QStringLiteral("Outlook for work"))->isChecked());
        adding.dialog->reject();
    }

    /** A click on a row opens the form under the pointer. The second one of a double click must not press anything there. */
    void aDoubleClick()
    {
        Adding adding;
        QAbstractButton* gmail = buttonNamed(adding.dialog, QStringLiteral("Gmail, one more"));
        const QPoint at = gmail->mapTo(adding.dialog, gmail->rect().center());
        click(gmail);
        QCOMPARE(adding.dialog->childAt(at), nullptr);
        for (int y = 0; y < adding.dialog->height(); y += 10) { QVERIFY(!adding.dialog->childAt(QPoint(adding.dialog->width() / 2, y))); }
        QTRY_VERIFY(adding.dialog->childAt(QPoint(adding.dialog->width() / 2, adding.dialog->height() / 2)));
        adding.dialog->reject();
    }

    void everySizeOfWindowAndText()
    {
        for (const QSize window : { geometry::MainMinimum, QSize(800, 560), QSize(800, 600), QSize(1440, 960) })
        {
            const bool tight = window == geometry::MainMinimum; // There it may stand out of the window, for two rows and a half.
            for (const double scale : { 1.0, 1.25, 1.5 })
            {
                withText(scale);
                Adding adding(seven(), window);
                const QString what = QStringLiteral("%1 x %2 at %3").arg(window.width()).arg(window.height()).arg(scale);
                const auto* page = adding.shell.window->findChild<const PageFrame*>();
                const int room = window.height() - page->mapTo(adding.shell.window.get(), QPoint(0, 0)).y() - 2 * ServiceDialog::Apart;
                auto* scroll = adding.picker()->findChild<QScrollArea*>();
                const int row = theme::current().measure(34);
                const bool low = scroll->verticalScrollBar()->maximum() > 0;
                QVERIFY2(adding.dialog->height() <= (tight ? theme::current().measure(310) : room), qPrintable(what));
                QVERIFY2(scroll->viewport()->height() * 2 >= (tight ? 5 : 6) * row, qPrintable(what)); // The heading and two apps.
                if (scale == 1.0 && window.height() > 560) { QVERIFY2(!low, qPrintable(what)); } // Only in the lowest ones it scrolls.

                // Nothing is cut off, nothing lies on something else, and the last one can be reached.
                const QList<QAbstractButton*> rows = adding.rows();
                const bool two = rows.at(0)->width() < rows.at(0)->parentWidget()->width() * 3 / 4;
                for (const QAbstractButton* one : rows)
                {
                    QVERIFY2(one->toolTip().isEmpty(), qPrintable(what + one->accessibleName())); // It has one when its name is cut.
                    QVERIFY2(one->parentWidget()->rect().contains(one->geometry()), qPrintable(what + one->accessibleName()));
                    for (const QAbstractButton* other : rows) { QVERIFY2(one == other || !one->geometry().intersects(other->geometry()), qPrintable(what)); }
                }
                QCOMPARE(two, rows.at(1)->x() == rows.at(0)->x() && rows.at(6)->x() > rows.at(0)->x());
                adding.press(Qt::Key_Down);
                adding.press(Qt::Key_End);
                const QRect last(rows.last()->mapTo(scroll->viewport(), QPoint(0, 0)), rows.last()->size());
                QVERIFY2(scroll->viewport()->rect().contains(last), qPrintable(what));

                // What was found stands at the top, and the sheet stays as it is.
                const QSize before = adding.dialog->size();
                adding.type(QStringLiteral("mail"));
                QCOMPARE(adding.dialog->size(), before);
                QCOMPARE(scroll->verticalScrollBar()->value(), 0);
                adding.dialog->reject();
                settle();
            }
        }
        withText(1.0);
    }

    /** The form is higher than what stood there. The sheet goes up instead of hanging out of its window. */
    void aHigherStepStaysInTheWindow()
    {
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            withText(scale);
            for (const bool moved : { false, true })
            {
                Adding adding(seven(), { 800, 560 });
                QVERIFY(!adding.dialog->isFramed());
                adding.shell.window->move(100, 40);
                adding.dialog->reject();
                settle();
                adding.shell.window->editService(QString());
                adding.dialog = adding.shell.window->findChild<ServiceDialog*>();
                QTest::qWait(300);                          // It has arrived.
                const QPoint before = adding.dialog->pos() + (moved ? QPoint(30, 0) : QPoint());
                if (moved) { adding.dialog->move(before); }
                const int height = adding.dialog->height();
                adding.type(QStringLiteral("gmail"));
                adding.press(Qt::Key_Return);
                settle();
                const QRect over = adding.shell.window->geometry();
                const QRect now = adding.dialog->geometry();
                const QString what = QStringLiteral("text %1, %2 to %3 high, from %4 to %5").arg(scale).arg(height).arg(now.height()).arg(before.y()).arg(now.y());
                QCOMPARE(now.x(), before.x());
                if (moved) { QVERIFY2(now.y() == before.y(), qPrintable(what)); } // Where somebody has put it.
                else { QVERIFY2(now.y() <= before.y() && (now.bottom() <= over.bottom() || now.y() <= over.top()), qPrintable(what)); }
                adding.dialog->reject();
                settle();
            }
        }
        withText(1.0);
    }

    /** A list that ends with a whole row looks as if that were all. */
    void aLowListEndsInTheMiddleOfARow()
    {
        int low = 0;
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            withText(scale);
            for (int height = 560; height <= 800; height += 48)
            {
                Adding adding(seven(), { 800, height });
                auto* scroll = adding.picker()->findChild<QScrollArea*>();
                const QSize before = adding.dialog->size();
                for (const QString& typed : { QString(), QStringLiteral("mail"), QStringLiteral("a") })
                {
                    if (!typed.isEmpty()) { adding.type(typed); }
                    QCOMPARE(adding.dialog->size(), before);
                    if (scroll->verticalScrollBar()->maximum() == 0) { continue; }
                    ++low;
                    double part = 0;                        // Of the last row in sight.
                    for (const QAbstractButton* one : adding.rows())
                    {
                        const double shown = double(scroll->viewport()->height() - one->mapTo(scroll->viewport(), QPoint(0, 0)).y()) / one->height();
                        if (shown > 0 && shown < 1) { part = shown; }
                    }
                    QVERIFY2(part > .4 && part < .6, qPrintable(QStringLiteral("%1 high at %2, \"%3\": %4").arg(height).arg(scale).arg(typed).arg(part)));
                }
                adding.dialog->reject();
                settle();
            }
        }
        QVERIFY2(low > 10, qPrintable(QString::number(low)));
        withText(1.0);
    }

    /** Rows that go on are not cut off there as if they were the last ones. */
    void whereTheRowsGoOn()
    {
        withText(1.5);
        Adding adding(seven(), { 800, 560 });
        const QList<Veil*> veils = adding.picker()->findChildren<Veil*>();
        QCOMPARE(veils.size(), 2);
        auto* bar = adding.picker()->findChild<QScrollArea*>()->verticalScrollBar();
        QVERIFY(bar->maximum() > 0);
        const auto seen = [&] { return QPair(veils.at(0)->isVisible(), veils.at(1)->isVisible()); };
        QCOMPARE(seen(), QPair(false, true));
        bar->setValue(bar->maximum() / 2);
        QCOMPARE(seen(), QPair(true, true));
        bar->setValue(bar->maximum());
        QCOMPARE(seen(), QPair(true, false));
        adding.type(QStringLiteral("proton"));
        QCOMPARE(seen(), QPair(false, false));
        QCOMPARE(hitAt(adding.rows().front()), adding.rows().front());
        adding.dialog->reject();
        withText(1.0);
    }

    void fromTheDock()
    {
        Dock dock(seven());
        dock.dock->setActive(true);
        dock.dock->editService(QString());
        QPointer<ServiceDialog> dialog;
        for (QWidget* widget : QApplication::topLevelWidgets()) { if (auto* one = qobject_cast<ServiceDialog*>(widget)) { dialog = one; } }
        QVERIFY(dialog);
        QVERIFY(QTest::qWaitForWindowExposed(dialog));
        // The dock is low, the screen is not.
        QCOMPARE(dialog->findChild<QScrollArea*>()->verticalScrollBar()->maximum(), 0);
        QVERIFY(dialog->screen()->availableGeometry().contains(dialog->geometry()));
        click(buttonNamed(dialog, QStringLiteral("Tasks, hidden, shows it again")));
        QCOMPARE(dock.app.calls.mid(dock.app.calls.size() - 2), QStringList({ QStringLiteral("enable tasks 1"), QStringLiteral("select tasks") }));
        settle();
        QVERIFY(!dialog);
    }

    void openedOftenLeavesNothing()
    {
        Shell shell(false, { 1280, 820 }, seven());
        const int interval = QApplication::doubleClickInterval();
        QApplication::setDoubleClickInterval(1);
        const auto once = [&]
        {
            shell.window->editService(QString());
            auto* dialog = shell.window->findChild<ServiceDialog*>();
            QTest::keyClicks(dialog->findChild<Input*>(), QStringLiteral("out"));
            QTest::keyClick(dialog->findChild<Input*>(), Qt::Key_Return);
            settle();
            QAbstractButton* back = buttonNamed(dialog, QStringLiteral("Back"));
            QTRY_COMPARE(hitAt(back), back);
            click(back);
            dialog->reject();
            settle();
        };
        once();
        const qsizetype widgets = QApplication::allWidgets().size();
        const qsizetype children = shell.window->findChildren<QObject*>().size();
        for (int turn = 0; turn < 200; ++turn) { once(); }
        QCOMPARE(QApplication::allWidgets().size(), widgets);
        QCOMPARE(shell.window->findChildren<QObject*>().size(), children);
        QApplication::setDoubleClickInterval(interval);
    }

    /** With COMMSHUB_SHOTS: every state in both colours, and all icons side by side. */
    void pictures()
    {
        const QString folder = qEnvironmentVariable("COMMSHUB_SHOTS");
        if (folder.isEmpty()) { QSKIP("COMMSHUB_SHOTS is not set."); }
        QFETCH_GLOBAL(QString, theme);
        for (const Appearance appearance : { Appearance::Dark, Appearance::Light })
        {
            const QString place = theme + (appearance == Appearance::Dark ? QStringLiteral("/dark/") : QStringLiteral("/light/"));
            QVERIFY(QDir(folder).mkpath(place));
            const auto save = [&](QWidget* what, const char* name)
            {
                QTest::qWait(350);
                QPixmap picture = what->grab();
                if (what->isWindow() && what->parentWidget())
                {
                    // On the window it stands over, as on a screen that is large enough.
                    QWidget* over = what->parentWidget()->window();
                    const auto* page = over->findChild<const PageFrame*>();
                    QPixmap both = over->grab();
                    QPainter painter(&both);
                    painter.drawPixmap(theme::current().sheetPosition(what->size(), over->rect(), QRect(page->mapTo(over, QPoint(0, 0)), page->size()), over->rect()), picture);
                    painter.end();
                    picture = both;
                }
                QVERIFY(picture.save(QDir(folder).filePath(place + QLatin1String(name) + QStringLiteral(".png"))));
            };
            withText(1.0, appearance);
            HubSnapshot snapshot = preview::mockup();
            snapshot.services[2].service.enabled = false;
            {
                Adding adding(snapshot, { 960, 640 });
                save(adding.dialog, "01-opens");
                adding.type(QStringLiteral("mail"));
                save(adding.dialog, "02-searching");
                adding.type(QStringLiteral("proton"));
                save(adding.dialog, "03-one-match");
                adding.press(Qt::Key_Return);
                save(adding.dialog, "04-filled-in");
                adding.clickOn("Back");
                adding.type(QStringLiteral("gmail"));
                save(adding.dialog, "05-there-already");
                adding.press(Qt::Key_Return);
                save(adding.dialog, "06-a-second-one");
                adding.clickOn("Back");
                adding.type(QStringLiteral("wiki.example.com"));
                save(adding.dialog, "07-another-address");
                adding.press(Qt::Key_Return);
                save(adding.dialog, "08-another-address-filled-in");
                adding.clickOn("Back");
                adding.type(QStringLiteral("Team wiki"));
                save(adding.dialog, "09-nothing-found");
                adding.press(Qt::Key_Tab);
                save(adding.dialog, "10-its-address-comes-next");
                adding.clickOn("Back");
                adding.type(QStringLiteral("name@web.de"));
                save(adding.dialog, "11-mail-address");
                adding.field()->clear();
                adding.press(Qt::Key_Down);
                adding.press(Qt::Key_Down);
                save(adding.dialog, "12-with-the-keyboard");
                adding.dialog->reject();
            }
            settle();
            {
                HubSnapshot more = preview::mockup();
                more.services.append(added("app-1", QStringLiteral("Yahoo Mail"), "https://mail.yahoo.com/"));
                more.services.append(added("app-2", QStringLiteral("Proton Mail"), "https://mail.proton.me/"));
                more.services.append(added("app-3", QStringLiteral("iCloud Mail"), "https://www.icloud.com/mail/"));
                more.services.append(added("app-4", QStringLiteral("Proton work"), "https://mail.proton.me/"));
                more.services[7].badge = 4;
                more.services[8].badge = 2;
                more.services[8].state.status = ServiceStatus::Active;
                more.activeId = QStringLiteral("app-2");
                more.services[0].state.status = ServiceStatus::Idle;
                {
                    Shell shell(true, { 1100, 760 }, more);
                    save(shell.window.get(), "13-rail-with-four-more");
                }
                Adding adding(more, { 960, 700 });
                save(adding.dialog, "17-with-four-more");
                adding.dialog->reject();
            }
            settle();
            {
                Adding adding(snapshot, { 800, 560 });
                save(adding.dialog, "14-narrow-window");
                adding.dialog->reject();
            }
            settle();
            withText(1.5, appearance);
            {
                Adding adding(snapshot, { 1200, 780 });
                save(adding.dialog, "15-text-at-150");
                adding.dialog->reject();
                settle();
                Adding low(snapshot, { 800, 560 });
                save(low.dialog, "16-text-at-150-narrow-window");
                low.dialog->reject();
            }
            settle();
            withText(1.0, appearance);
        }
        if (theme == ThemeHost::table().front().id) { sheetOfIcons(QDir(folder).filePath(QStringLiteral("icons.png"))); }
    }

private:
    void withText(double scale, Appearance appearance = Appearance::Dark)
    {
        QFETCH_GLOBAL(QString, theme);
        m_scale = scale;
        wear(theme, appearance);
    }

    /** All icons at 24, 32 and 48 pixels on both grounds, the old ones in the last rows. */
    static void sheetOfIcons(const QString& path)
    {
        constexpr int Line = 72;
        constexpr int Half = 400;
        const auto apps = catalog::all();
        QImage sheet(QSize(2 * Half, int(apps.size()) * Line + 40) * 2, QImage::Format_RGB32);
        sheet.setDevicePixelRatio(2);
        QPainter painter(&sheet);
        for (const bool dark : { true, false })
        {
            const int left = dark ? 0 : Half;
            painter.fillRect(QRect(left, 0, Half, int(apps.size()) * Line + 40), dark ? QColor(0x14, 0x14, 0x16) : QColor(0xf6, 0xf6, 0xf4));
            painter.setPen(dark ? QColor(0xe8, 0xe8, 0xe6) : QColor(0x1a, 0x1a, 0x1c));
            painter.setFont(theme::current().font(Text::Small));
            int column = left + 24;
            for (const int side : { 24, 32, 48 })
            {
                painter.drawText(QRect(column, 8, side + 28, 20), Qt::AlignLeft | Qt::AlignVCenter, QString::number(side));
                column += side + 28;
            }
            int top = 20;
            for (const catalog::App& app : apps)
            {
                Service service;
                service.icon = QStringLiteral("builtin:") + app.key;
                int x = left + 24;
                for (const int side : { 24, 32, 48 })
                {
                    paintServiceIcon(painter, QRectF(x, top + (Line - side) / 2, side, side), service, theme::current().iconLook(false));
                    x += side + 28;
                }
                painter.setFont(theme::current().font(Text::Body));
                painter.drawText(QRect(x, top, left + Half - x, Line), Qt::AlignVCenter, app.name);
                top += Line;
            }
        }
        painter.end();
        QVERIFY(sheet.save(path));
    }

    double m_scale = 1.0;
};

QTEST_MAIN(TestUiPicker)
#include "tst_ui_picker.moc"
