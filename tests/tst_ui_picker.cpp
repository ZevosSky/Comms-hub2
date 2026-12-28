/**
 * @file tst_ui_picker.cpp
 * @brief Adding an app: what a word finds, without a widget, and then the sheet with the mouse and the keyboard.
 */
#include "core/Catalog.h"
#include "core/ConfigStore.h"
#include "ui/PickerModel.h"
#include "ui/Words.h"
#include "ui/controls/Input.h"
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
        QCOMPARE(content.groups.at(0).title, QStringLiteral("Mail"));
        QCOMPARE(namesOf(content), QStringList({ QStringLiteral("Gmail"), QStringLiteral("Outlook"), QStringLiteral("Outlook for work"), QStringLiteral("Yahoo Mail"),
                                                 QStringLiteral("iCloud Mail"), QStringLiteral("Proton Mail"), QStringLiteral("AOL Mail"), QStringLiteral("GMX"),
                                                 QStringLiteral("WEB.DE"), QStringLiteral("Fastmail"), QStringLiteral("Tasks") }));
        QCOMPARE(content.description, QStringLiteral("10 ready-made mail apps below"));
        QCOMPARE(content.hint, QStringLiteral("Anything else: type or paste its web address above."));
        const QVector<const picker::Row*> rows = content.rows();
        QCOMPARE(rows.at(0)->spoken, QStringLiteral("Gmail, added"));
        QCOMPARE(rows.at(2)->spoken, QStringLiteral("Outlook for work or school"));
        QCOMPARE(rows.at(3)->note, QStringLiteral("added"));
        QCOMPARE(rows.at(5)->note, QString());
        QCOMPARE(rows.at(10)->spoken, QStringLiteral("Tasks, hidden, shows it again"));
        QCOMPARE(rows.at(10)->app, QStringLiteral("tasks"));

        // Nothing hidden: no group for it. Spaces are nothing typed.
        HubSnapshot all = seven();
        all.services[2].service.enabled = true;
        QCOMPARE(picker::content(all, QStringLiteral("  ")).groups.size(), 1);
        QVERIFY(!picker::content(all, QStringLiteral("  ")).searching);

        // A ready-made app that is hidden: its row shows it again. Two of a kind, one of them in sight: "added".
        HubSnapshot hidden = seven();
        hidden.services[0].service.enabled = false;
        QCOMPARE(picker::content(hidden, {}).rows().at(0)->note, QStringLiteral("hidden"));
        QCOMPARE(picker::content(hidden, {}).rows().at(0)->app, QStringLiteral("gmail"));
        hidden.services.append(added("app-2", QStringLiteral("Second"), "https://mail.google.com/mail/"));
        QCOMPARE(picker::content(hidden, {}).rows().at(0)->note, QStringLiteral("added"));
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
        finds("task", { "Tasks" });                         // Hidden: once, not twice.
        finds("mail", { "Gmail", "Yahoo Mail", "iCloud Mail", "Proton Mail", "AOL Mail" });
        finds("ail", { "ail" });                            // Not the beginning of a word, so perhaps a host.
        // Addresses.
        finds("yahoo.com", { "Yahoo Mail", "yahoo.com" });  // The provider's name first, then what was written.
        finds("mail.yahoo.com", { "Yahoo Mail" });
        finds("mail.yahoo.com/d/folders/1", { "Yahoo Mail" });
        finds("https://mail.proton.me/u/0/inbox", { "Proton Mail" });
        finds("https://navigator.gmx.net/mail?sid=1", { "GMX" });
        finds("example.com", { "example.com" });
        finds("example.com:8443/x", { "example.com:8443" });
        finds("192.168.0.4", { "192.168.0.4" });
        finds("localhost:3000", { "localhost:3000" });
        finds("intranet", { "intranet" });
        finds("mail.proton.me.evil.example", { "mail.proton.me.evil.example" });
        finds("https://mail.рroton.me/", { "mail.xn--roton-uye.me" }); // A Cyrillic letter.
        finds("my wiki", {});
        finds("https://user@host.example", {});
        finds("javascript:alert(1)", {});
        finds("file:///etc/passwd", {});
        // Mail addresses.
        finds("name@yahoo.com", { "Yahoo Mail" });
        finds("Name@Hotmail.com", { "Outlook" });
        finds("name@pm.me", { "Proton Mail" });
        finds("name@pro", { "Proton Mail" });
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
        QCOMPARE(say("my wiki").answer, QStringLiteral("Nothing ready-made by that name. Type its web address instead."));
        QCOMPARE(say("name@Example.com").answer, QStringLiteral("Nothing ready-made for example.com. Type the address of its web mail."));
        QVERIFY(!say("name@<b>x</b>.example").answer.contains(QStringLiteral("name@")));
        QCOMPARE(say("name@exam").answer, QString());       // Half typed.
        // One word can be a computer in the house. More likely it is an app we do not know.
        QCOMPARE(say("intranet").hint, words::notReadyMade());
        QCOMPARE(say("example.com").hint, QStringLiteral("Anything else: type or paste its web address above."));
        QVERIFY(!say("https://user@host.example").answer.isEmpty());
        QVERIFY(say("https://user@host.example").answer != words::notReadyMade());

        QCOMPARE(say("proton").heard, QStringLiteral("1 match"));
        QCOMPARE(say("outlook").heard, QStringLiteral("2 matches"));
        QCOMPARE(say("example.com").heard, QStringLiteral("Taken as a web address"));
        QCOMPARE(say("my wiki").heard, words::notReadyMade());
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
        QCOMPARE(begin("intranet").draft.name, QStringLiteral("intranet"));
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
            QCOMPARE(said.isEmpty(), !app.offered || app.key == QLatin1StringView("gmail"));
            // What is said must agree with what the program does.
            if (app.offered) { QCOMPARE(said.contains(QStringLiteral("no unread count")), app.title == catalog::Title::None); }
            QVERIFY(said.size() < 140);
        }
        QVERIFY(advice("https://www.gmx.net/").endsWith(QStringLiteral("change the address to www.gmx.com.")));
        QVERIFY(!advice("https://www.gmx.com/").contains(QStringLiteral("www.gmx.com")));
        QVERIFY(advice("https://mail.proton.me.evil.example/").isEmpty());
    }

    // ------------------------------------------------------------------------------------------------ icons and colours

    void iconsAreDrawnAndDiffer()
    {
        QCOMPARE(iconLibrary().size(), 8);                  // The form's pictures, and what an older version knows.
        QVector<QImage> drawn;
        for (const catalog::App& app : catalog::all())
        {
            QFile file(QStringLiteral(":/icons/%1.svg").arg(app.key));
            QVERIFY2(file.open(QIODevice::ReadOnly), app.key.data());
            const QByteArray svg = file.readAll();
            for (const char* beyondTiny : { "<filter", "<mask", "<clipPath", "<style", "<image", "<script", "href=\"http" }) { QVERIFY2(!svg.contains(beyondTiny), app.key.data()); }
            Service service;
            service.icon = QStringLiteral("builtin:") + app.key;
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
                QVERIFY2(different > 90, qPrintable(app.name + QStringLiteral(" and ") + catalog::all()[size_t(other)].name + QStringLiteral(": %1").arg(different)));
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
        const QString mine = QStringLiteral("Mine");
        const QImage proton = drawn(mine, "https://mail.proton.me/u/0/", "builtin:proton");
        QCOMPARE(drawn(mine, "https://mail.proton.me/u/0/"), proton); // Also for whoever typed it by hand long ago.
        QVERIFY(drawn(mine, "https://mail.proton.me.evil.example/") != proton);
        QVERIFY(drawn(mine, "http://mail.proton.me/") != proton);
        QCOMPARE(drawn(mine, "https://mail.proton.me/", "builtin:slack"), drawn(mine, "https://app.slack.com/", "builtin:slack")); // A chosen one stays.
        QCOMPARE(drawn(mine, "https://mail.proton.me/", "builtin:globe", true), drawn(mine, "https://example.com/", "builtin:globe", true));
        // A second Gmail without a picture keeps its letter: that one is there to choose, and somebody did not.
        QVERIFY(drawn(mine, "https://mail.google.com/mail/") != drawn(mine, "https://mail.google.com/mail/", "builtin:gmail"));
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
                for (const QColor& ground : { colours.frame, colours.group, colours.chosen })
                {
                    QVERIFY2(contrast(mark, ground) >= 3.0, qPrintable(app.name + QStringLiteral(" %1").arg(contrast(mark, ground))));
                }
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
        adding.type(QStringLiteral("my wiki"));
        QVERIFY(adding.rows().isEmpty());
        QVERIFY(shows<Label>(adding.dialog, words::notReadyMade()));
        QCOMPARE(adding.field()->accessibleDescription(), words::notReadyMade());
        for (const Qt::Key key : { Qt::Key_Return, Qt::Key_Enter, Qt::Key_Down }) { adding.press(key); }
        settle();
        QVERIFY(adding.dialog && adding.picker());
        QVERIFY(adding.shell.app.calls.isEmpty());
        adding.press(Qt::Key_Escape);
        settle();
        QVERIFY(!adding.dialog);
    }

    void aSecondOneAndAHiddenOne()
    {
        {
            Adding adding;
            adding.clickOn("Gmail, added");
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
        QCOMPARE(adding.rows().size(), 11);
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
        QCOMPARE(adding.field()->accessibleDescription(), QStringLiteral("10 ready-made mail apps below"));
        // One stop for the list, however long it is.
        adding.press(Qt::Key_Tab);
        QCOMPARE(adding.focus(), QStringLiteral("Gmail, added"));
        adding.press(Qt::Key_Tab);
        QCOMPARE(adding.focus(), QStringLiteral("Close"));
        adding.press(Qt::Key_Tab);
        QCOMPARE(adding.focus(), QStringLiteral("Name or web address"));

        // Arrows go where they point: two columns, read downwards.
        adding.press(Qt::Key_Down);
        QCOMPARE(adding.focus(), QStringLiteral("Gmail, added"));
        adding.press(Qt::Key_Down);
        QCOMPARE(adding.focus(), QStringLiteral("Outlook"));
        adding.press(Qt::Key_Right);
        QCOMPARE(adding.focus(), QStringLiteral("AOL Mail"));
        adding.press(Qt::Key_Left);
        QCOMPARE(adding.focus(), QStringLiteral("Outlook"));
        adding.press(Qt::Key_End);
        QCOMPARE(adding.focus(), QStringLiteral("Tasks, hidden, shows it again"));
        adding.press(Qt::Key_Down);
        QCOMPARE(adding.focus(), QStringLiteral("Tasks, hidden, shows it again"));
        adding.press(Qt::Key_Up);
        QCOMPARE(adding.focus(), QStringLiteral("iCloud Mail"));
        adding.press(Qt::Key_Tab);
        adding.press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(adding.focus(), QStringLiteral("iCloud Mail")); // Where one was.
        adding.press(Qt::Key_Home);
        QCOMPARE(adding.focus(), QStringLiteral("Gmail, added"));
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
        QCOMPARE(adding.rows().size(), 11);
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
        const qsizetype before = adding.rows().size();
        QVERIFY(buttonNamed(adding.dialog, QStringLiteral("Tasks, hidden, shows it again")));
        // Meanwhile it is shown, from another window; then it goes.
        adding.shell.app.setServiceEnabled(QStringLiteral("tasks"), true);
        QVERIFY(!buttonNamed(adding.dialog, QStringLiteral("Tasks, hidden, shows it again")));
        QVERIFY(buttonNamed(adding.dialog, QStringLiteral("Tasks, added")));
        QCOMPARE(adding.rows().size(), before);
        QCOMPARE(adding.field()->text(), QStringLiteral("t"));
        QVERIFY(adding.field()->hasFocus() || adding.dialog->focusWidget() == adding.field());
        adding.field()->clear();
        QCOMPARE(adding.rows().size(), 10);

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
        QAbstractButton* gmail = buttonNamed(adding.dialog, QStringLiteral("Gmail, added"));
        const QPoint at = gmail->mapTo(adding.dialog, gmail->rect().center());
        click(gmail);
        QCOMPARE(adding.dialog->childAt(at), nullptr);
        for (int y = 0; y < adding.dialog->height(); y += 10) { QVERIFY(!adding.dialog->childAt(QPoint(adding.dialog->width() / 2, y))); }
        QTRY_VERIFY(adding.dialog->childAt(QPoint(adding.dialog->width() / 2, adding.dialog->height() / 2)));
        adding.dialog->reject();
    }

    void everySizeOfWindowAndText()
    {
        for (const QSize window : { QSize(800, 560), QSize(1440, 960) })
        {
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
                QVERIFY2(adding.dialog->height() <= room, qPrintable(what));
                QVERIFY2(scroll->viewport()->height() >= 3 * row, qPrintable(what)); // The heading and two apps.
                if (scale == 1.0) { QVERIFY2(!low, qPrintable(what)); }

                // Nothing is cut off, nothing lies on something else, and the last one can be reached.
                const QList<QAbstractButton*> rows = adding.rows();
                const bool two = rows.at(0)->width() < rows.at(0)->parentWidget()->width() * 3 / 4;
                for (const QAbstractButton* one : rows)
                {
                    QVERIFY2(one->toolTip().isEmpty(), qPrintable(what + one->accessibleName())); // It has one when its name is cut.
                    QVERIFY2(one->parentWidget()->rect().contains(one->geometry()), qPrintable(what + one->accessibleName()));
                    for (const QAbstractButton* other : rows) { QVERIFY2(one == other || !one->geometry().intersects(other->geometry()), qPrintable(what)); }
                }
                QCOMPARE(two, rows.at(1)->x() == rows.at(0)->x() && rows.at(5)->x() > rows.at(0)->x());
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
                adding.type(QStringLiteral("team wiki"));
                save(adding.dialog, "09-nothing-found");
                adding.type(QStringLiteral("intranet"));
                save(adding.dialog, "10-one-word");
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
                more.services[7].badge = 4;
                more.services[8].badge = 2;
                more.services[8].state.status = ServiceStatus::Active;
                more.activeId = QStringLiteral("app-2");
                more.services[0].state.status = ServiceStatus::Idle;
                Shell shell(true, { 1100, 760 }, more);
                save(shell.window.get(), "13-rail-with-three-more");
            }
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
