/**
 * @file tst_ui_shell.cpp
 * @brief The main window, driven with the mouse and the keyboard against a fake application.
 */
#include "Screens.h"
#include "boxes/Box.h"
#include "ui/Format.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/Text.h"
#include "ui/controls/WordChoice.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/window/Messages.h"
#include "ui/window/PageFrame.h"
#include "ui_driver.h"

#include <QAbstractAnimation>
#include <QAccessible>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTimer>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace driver;

/** How many of the signs that something loads are moving. */
qsizetype signsUnderWay(const QWidget& window)
{
    return std::ranges::count_if(window.findChildren<Beat*>(), [](const Beat* sign) { return sign->phase() >= 0.0; });
}

class TestUiShell : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<ThemeHost> m_host;

private slots:
    void initTestCase_data() { eachTheme(); }
    void initTestCase() { m_host = std::make_unique<ThemeHost>([] { return 1.0; }); }
    void init()
    {
        QFETCH_GLOBAL(QString, theme);
        wear(theme);
    }
    void cleanup() { expectNoWindows(); }
    void cleanupTestCase() { m_host.reset(); }

    void showsTheSnapshot()
    {
        Shell shell;
        QCOMPARE(railOrder(shell.window.get()), QStringList({ QStringLiteral("gmail"), QStringLiteral("discord"), QStringLiteral("slack"),
                                                              QStringLiteral("teams"), QStringLiteral("app-1"), QStringLiteral("app-2") }));
        QCOMPARE(tile(shell.window.get(), QStringLiteral("discord"))->accessibleName(), QStringLiteral("Discord: 99+ unread"));
        QVERIFY(buttonNamed(shell.window.get(), QStringLiteral("Back"))->isEnabled());
        QVERIFY(!buttonNamed(shell.window.get(), QStringLiteral("Forward"))->isEnabled());

        // A new badge must reach the screen, an unchanged snapshot must not cost a repaint.
        AppTile* slack = tile(shell.window.get(), QStringLiteral("slack"));
        const QImage before = slack->grab().toImage();
        shell.app.snapshot.services[3].badge = 0;
        shell.app.draw();
        QCOMPARE(slack->accessibleName(), QStringLiteral("Slack"));
        QVERIFY(slack->grab().toImage() != before);

        // Removing, hiding and adding apps.
        shell.app.snapshot.services.removeAt(1);
        shell.app.snapshot.services[1].service.enabled = true;
        shell.app.draw();
        settle();
        QCOMPARE(railOrder(shell.window.get()).first(3).join(u','), QStringLiteral("gmail,messenger,slack"));
        QCOMPARE(shell.window->findChildren<AppTile*>().size(), 6);
    }

    void renderCreatesNothingWhenNothingIsNew()
    {
        Shell shell;
        FakePage page;
        shell.window->showPage(&page);
        shell.app.snapshot.services.last().state.status = ServiceStatus::Idle; // An app that loads has a pulse.
        shell.app.draw();
        settle();
        QTest::qWait(300); // The panel and the plate have arrived.
        const qsizetype objects = shell.window->findChildren<QObject*>().size();

        struct PaintCounter : QObject
        {
            int paints = 0;
            QStringList who;
            QHash<QObject*, int> each;
            bool eventFilter(QObject* watched, QEvent* event) override
            {
                if (event->type() == QEvent::Paint)
                {
                    ++paints;
                    ++each[watched];
                    who.append(QString::fromLatin1(watched->metaObject()->className()));
                }
                return false;
            }
        } counter;
        qApp->installEventFilter(&counter);
        for (int round = 0; round < 200; ++round) { shell.app.draw(); }
        settle();
        QVERIFY2(counter.paints == 0, qPrintable(counter.who.join(u' ')));

        QElapsedTimer clock;
        clock.start();
        for (int round = 0; round < 200; ++round)
        {
            shell.app.snapshot.services[0].badge = round;
            shell.app.snapshot.services[0].memoryBytes = round * qint64(1024 * 1024);
            shell.app.draw();
        }
        const qint64 spent = clock.elapsed();
        settle();
        qApp->removeEventFilter(&counter);
        QTest::qWait(300); // A total that changed has faded in.
        QCOMPARE(shell.window->findChildren<QObject*>().size(), objects);
        // Changed parts are repainted together, not once per call.
        QVERIFY(!counter.each.isEmpty());
        QVERIFY2(std::ranges::max(counter.each) <= 2, qPrintable(counter.who.join(u' ')));
        QVERIFY2(spent < 2000, qPrintable(QStringLiteral("200 renders took %1 ms").arg(spent)));
        shell.window->showPage(nullptr);
    }

    void openingAndClosingLeavesNothingBehind()
    {
        // A leak checker cannot see objects that pile up below a living parent, so they are counted.
        Shell shell(false);
        MainWindow* window = shell.window.get();
        FakePage page;
        Application dockApp;
        ScreenWatch screens;
        FakeDockStage stage(screens);
        std::unique_ptr<DockUi> dock(DockUi::create(dockApp, stage, nullptr));
        const auto round = [&]
        {
            window->toggleSidebar();
            window->editService(QStringLiteral("app-1"));
            window->findChild<ServiceDialog*>()->reject();
            window->showPage(&page);
            window->openFind();
            window->showPlaceholder({ .title = QStringLiteral("Opening"), .busy = true });
            AppTile* button = tile(window, QStringLiteral("discord"));
            QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(9, 9), button->mapToGlobal(QPoint(9, 9)));
            QApplication::sendEvent(button, &event);
            QApplication::activePopupWidget()->close();
            if (QWidget* bar = window->findChild<FindBarView*>()) { QTest::keyClick(bar, Qt::Key_Escape); }
            window->toggleSidebar();
            window->showPage(nullptr);
            window->showStatus(QStringLiteral("Round"), Tone::Info);
            static_cast<PageHost&>(*dock).render(dockApp.snapshot);
            dock->setActive(true);
            dock->collapse();
            dock->setActive(false);
            settle();
            QTest::qWait(700); // Everything that slides away has gone, and the page with its last picture.
            settle();
        };
        round();
        const qsizetype objects = window->findChildren<QObject*>().size();
        const qsizetype children = dock->findChildren<QObject*>().size();
        const qsizetype windows = QApplication::topLevelWidgets().size();
        const qsizetype widgets = QApplication::allWidgets().size();
        for (int index = 0; index < 8; ++index) { round(); }
        QCOMPARE(window->findChildren<QObject*>().size(), objects);
        QCOMPARE(dock->findChildren<QObject*>().size(), children);
        QCOMPARE(QApplication::topLevelWidgets().size(), windows);
        QCOMPARE(QApplication::allWidgets().size(), widgets);
    }

    void nothingTicksWhileIdle()
    {
        Shell shell;
        const auto running = [&]
        {
            QStringList names;
            for (const QTimer* timer : shell.window->findChildren<QTimer*>())
            {
                if (timer->isActive()) { names.append(QString::fromLatin1(timer->parent()->metaObject()->className())); }
            }
            for (const QAbstractAnimation* animation : shell.window->findChildren<QAbstractAnimation*>())
            {
                if (animation->state() != QAbstractAnimation::Stopped) { names.append(QStringLiteral("animation in ") + QString::fromLatin1(animation->parent()->metaObject()->className())); }
            }
            return names;
        };
        // An app that loads has a pulse, so this waits for the one in the sample to be done.
        QTRY_VERIFY(running().contains(QStringLiteral("hub::Beat")));
        shell.app.snapshot.services.last().state.status = ServiceStatus::Idle;
        shell.app.draw();
        QTRY_COMPARE_WITH_TIMEOUT(running(), QStringList(), 2000); // the placement delay after showing runs out
        // Hovered grounds warm up and cool down, and then rest.
        QAbstractButton* sleep = buttonNamed(shell.window.get(), QStringLiteral("Put Slack to sleep"));
        for (const bool over : { true, false })
        {
            sleep->setAttribute(Qt::WA_UnderMouse, over);
            QEvent event(over ? QEvent::Enter : QEvent::Leave);
            QApplication::sendEvent(sleep, &event);
            QCOMPARE(running().size(), 1);
            QTRY_COMPARE_WITH_TIMEOUT(running(), QStringList(), 1000);
        }
        shell.window->showStatus(QStringLiteral("Saved Gmail."), Tone::Info);
        QTRY_COMPARE_WITH_TIMEOUT(running(), QStringList { QStringLiteral("hub::Messages") }, 2000);
        shell.window->toggleSidebar();
        shell.window->toggleSidebar();
        QTRY_COMPARE_WITH_TIMEOUT(running(), QStringList(), 6000);
    }

    void clicksReachTheApplication()
    {
        Shell shell;
        QWidget* window = shell.window.get();
        const auto expect = [&](QWidget* target, const QString& call)
        {
            QVERIFY2(target, qPrintable(call));
            shell.app.calls.clear();
            click(target);
            QCOMPARE(shell.app.calls, QStringList { call });
        };
        expect(tile(window, QStringLiteral("discord")), QStringLiteral("select discord"));
        expect(tile(window, QStringLiteral("gmail")), QStringLiteral("select gmail"));
        auto* bar = window->findChild<TitleBarView*>();
        expect(buttonNamed(bar, QStringLiteral("Back")), QStringLiteral("back"));
        expect(buttonNamed(bar, QStringLiteral("Home")), QStringLiteral("home"));
        expect(buttonNamed(bar, QStringLiteral("Reload")), QStringLiteral("reload 0"));
        expect(buttonNamed(bar, QStringLiteral("Dock mode")), QStringLiteral("dock"));

        // One of every kind of row; what each action does is checked without widgets in tst_ui_model.
        auto* panel = window->findChild<PanelView*>();
        QVERIFY(panel);
        QVERIFY(!buttonNamed(panel, QStringLiteral("Reload"))); // It is in the bar above, and once is enough.
        expect(buttonNamed(panel, QStringLiteral("Open in browser")), QStringLiteral("browser gmail"));
        expect(buttonNamed(panel, QStringLiteral("Send test alert")), QStringLiteral("testAlert gmail"));
        expect(buttonNamed(panel, QStringLiteral("Zoom in")), QStringLiteral("zoom gmail 1.1"));
        expect(buttonNamed(panel, QStringLiteral("110%, Back to 100%")), QStringLiteral("zoom gmail 1"));
        expect(buttonNamed(panel, QStringLiteral("Move down")), QStringLiteral("reorder discord,gmail,messenger,slack,teams,app-1,app-2"));
        expect(buttonNamed(panel, QStringLiteral("Move up")), QStringLiteral("reorder gmail,discord,messenger,slack,teams,app-1,app-2"));
        QVERIFY(!buttonNamed(panel, QStringLiteral("Move up"))->isEnabled());
        expect(buttonNamed(panel, QStringLiteral("Pop-up alerts")), QStringLiteral("notifications gmail 0 1"));
        expect(buttonNamed(panel, QStringLiteral("Put Slack to sleep")), QStringLiteral("sleep slack"));
        QVERIFY(!buttonNamed(panel, QStringLiteral("Put Teams to sleep"))); // asleep already
        QVERIFY(!buttonNamed(panel, QStringLiteral("Put Gmail to sleep"))); // the open app
        QTest::qWait(600); // A row went away: a click that comes at once was meant for something else.
        expect(buttonNamed(panel, QStringLiteral("Show Messenger")), QStringLiteral("enable messenger 1"));
        settle();
        QTest::qWait(600);
        QVERIFY(!buttonNamed(panel, QStringLiteral("Show Messenger")));
        expect(buttonNamed(panel, QStringLiteral("Check now")), QStringLiteral("checkUpdates"));
        expect(buttonNamed(panel, QStringLiteral("Put idle apps to sleep")), QStringLiteral("settings"));
        QVERIFY(!shell.app.snapshot.settings.memorySaver);

        // The name in the list opens the app.
        PanelRow* slack = row(window, QStringLiteral("apps.slack"));
        QVERIFY(slack);
        auto* name = slack->findChild<QAbstractButton*>();
        QVERIFY(name);
        expect(name, QStringLiteral("select slack"));
    }

    /** Every button of the window gets what is clicked on it, in every state a row can have. */
    void nothingLiesOnAButton()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        shell.app.snapshot.update.latestVersion = QStringLiteral("10.20.30");
        shell.app.snapshot.update.isByItself = true;
        using Status = UpdateInfo::Status;
        for (const auto status : { Status::UpToDate, Status::Available, Status::Failed, Status::Fetching, Status::Ready, Status::Installing, Status::InstallFailed, Status::Altered })
        {
            shell.app.snapshot.update.status = status;
            shell.app.snapshot.update.canInstall = status == Status::Available;
            shell.app.draw();
            QVERIFY(atRest(window));
            int seen = 0;
            for (QAbstractButton* button : window->findChildren<QAbstractButton*>())
            {
                if (!button->isVisible() || !button->isEnabled()) { continue; }
                const QWidget* hit = hitAt(button);
                QVERIFY2(hit == button, qPrintable(QStringLiteral("%1 on %2").arg(QLatin1String(hit->metaObject()->className()), button->accessibleName() + button->text())));
                ++seen;
            }
            QVERIFY(seen > 40);
        }
    }

    /** While the program asks for a new version, the button that was pressed keeps the keyboard and does nothing more. */
    void aBusyCommandKeepsTheKeyboard()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* check = buttonNamed(window, QStringLiteral("Check now"));
        check->setFocus(Qt::TabFocusReason);
        shell.app.onCall = [&](const QString& call)
        {
            if (call != QLatin1String("checkUpdates")) { return; }
            shell.app.snapshot.update.status = UpdateInfo::Status::Checking;
            shell.app.draw();
        };
        QTest::keyClick(window->focusWidget(), Qt::Key_Space);
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("checkUpdates") });
        QCOMPARE(window->focusWidget(), check);
        QTest::keyClick(window->focusWidget(), Qt::Key_Space);
        QTest::keyClick(window->focusWidget(), Qt::Key_Return);
        QCOMPARE(shell.app.calls.size(), 1);
        QVERIFY(shell.app.snapshot.settings.notificationsEnabled);
        shell.app.snapshot.update.status = UpdateInfo::Status::UpToDate;
        shell.app.draw();
        QCOMPARE(window->focusWidget(), check);
        QTest::keyClick(window->focusWidget(), Qt::Key_Space);
        QCOMPARE(shell.app.calls.size(), 2);
    }

    /** A row that goes takes the focus along; it goes to a neighbour that does the same, and never to a switch. */
    void theFocusOfARowThatGoes()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        // The only app that can be put to sleep falls asleep.
        auto* sleep = buttonNamed(window, QStringLiteral("Put Slack to sleep"));
        const auto rest = [&](const char* id)
        {
            for (ServiceRow& entry : shell.app.snapshot.services)
            {
                if (entry.service.id != QLatin1String(id)) { continue; }
                entry.state = {};
                entry.state.status = ServiceStatus::Sleeping;
                entry.memoryBytes = -1;
            }
            shell.app.draw();
        };
        rest("app-1");
        rest("app-2");
        sleep->setFocus(Qt::TabFocusReason);
        rest("slack");
        QCOMPARE(window->findChild<PanelView*>()->focusedItem(), QStringLiteral("apps.slack"));
        // Removed, with the focus on it.
        shell.app.snapshot.services.removeIf([](const ServiceRow& entry) { return entry.service.id == QLatin1String("slack"); });
        shell.app.draw();
        QVERIFY(window->findChild<PanelView*>()->focusedItem().startsWith(QLatin1String("apps.")));
        QVERIFY(!qobject_cast<QCheckBox*>(window->focusWidget()));
    }

    /** Two columns of names in "Type": the second one doesn't move back when the longest name of the first one leaves. */
    void theSecondColumnStandsStill()
    {
        QFETCH_GLOBAL(QString, theme);
        if (theme != QLatin1String("type")) { QSKIP("One column only."); }
        HubSnapshot snapshot = preview::mockup();
        const auto app = [](HubSnapshot& of, const char* id) -> ServiceRow& { return *std::ranges::find(of.services, QString::fromLatin1(id), [](const ServiceRow& entry) { return entry.service.id; }); };
        for (const char* id : { "tasks", "messenger", "teams", "slack", "discord" })
        {
            app(snapshot, id).state = {};
            app(snapshot, id).state.status = ServiceStatus::Sleeping;
            app(snapshot, id).memoryBytes = -1;
        }
        app(snapshot, "tasks").service.name = QStringLiteral("A longer name than all");
        Shell shell(true, { 1280, 820 }, snapshot);
        QVERIFY(atRest(shell.window.get()));
        const auto columns = [&]
        {
            QList<int> places;
            for (const char* id : { "tasks", "messenger", "teams", "slack", "discord" })
            {
                const PanelRow* one = row(shell.window.get(), QStringLiteral("apps.") + QString::fromLatin1(id));
                if (one && one->item().kind == panel::Kind::RestingApp) { if (!places.contains(one->x())) { places.append(one->x()); } }
            }
            std::ranges::sort(places);
            return places;
        };
        const QList<int> before = columns();
        QCOMPARE(before.size(), 2);
        app(shell.app.snapshot, "tasks").state.status = ServiceStatus::Idle;
        app(shell.app.snapshot, "tasks").state.hasView = true;
        shell.app.draw();
        QVERIFY(atRest(shell.window.get()));
        QCOMPARE(columns(), before);
    }

    /** One picture of the application can take a list of values away and bring a row that was not there. */
    void aListClosesWhileRowsCome()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        PanelRow* after = row(window, QStringLiteral("settings.sleepAfter"));
        if (after->findChild<WordChoice*>()) { QSKIP("All values are in sight."); }
        for (const bool shown : { true, false })            // Hidden, nothing moves: the list is closed within the call.
        {
            shell.app.snapshot.settings.memorySaver = true;
            shell.app.draw();
            window->setVisible(shown);
            QTest::keyClick(after->findChild<QAbstractButton*>(), Qt::Key_Space);
            QVERIFY(atRest(window));
            shell.app.snapshot.settings.memorySaver = false;
            const QString id = shown ? QStringLiteral("x1") : QStringLiteral("x2");
            shell.app.snapshot.services.append(preview::row(id, QStringLiteral("New"), QStringLiteral("https://x.example/"), QStringLiteral("builtin:globe"), ServiceStatus::Sleeping));
            shell.app.draw();
            window->show();
            QVERIFY(atRest(window));
            PanelRow* made = row(window, QStringLiteral("apps.") + id);
            QVERIFY(made);
            QVERIFY(made->height() >= made->heightForWidth(made->width()));
        }
    }

    /** The second press of a double click on a theme's name comes down in a panel that was just made. */
    void aNewPanelRestsAtFirst()
    {
        QFETCH_GLOBAL(QString, theme);
        Shell shell;
        MainWindow* window = shell.window.get();
        QTest::qWait(300);
        wear(theme == QLatin1String("soft") ? QStringLiteral("type") : QStringLiteral("soft"));
        settle();
        shell.app.calls.clear();
        const auto turn = [&] { return row(window, QStringLiteral("settings.popups"))->findChild<QAbstractButton*>(); };
        click(turn());
        QVERIFY(shell.app.calls.isEmpty());
        turn()->setFocus(Qt::TabFocusReason);               // The keyboard means the row it is on.
        QTest::keyClick(turn(), Qt::Key_Space);
        QCOMPARE(shell.app.calls.size(), 1);
        turn()->clearFocus();
        QTest::qWait(600);
        click(turn());
        QCOMPARE(shell.app.calls.size(), 2);
    }

    /** What stands above the list has another height for another app, and an app that wakes goes to another group. */
    void anOpenedAppStaysUnderThePointer()
    {
        QFETCH_GLOBAL(QString, theme);
        if (theme != QLatin1String("type")) { QSKIP("There the list keeps its place."); }
        Shell shell(true, { 1280, 560 });
        MainWindow* window = shell.window.get();
        QTest::qWait(300);
        auto* area = window->findChild<PanelView*>()->findChild<QScrollArea*>();
        const auto top = [&](const QString& id) { return row(window, id)->mapTo(area->viewport(), QPoint()).y(); };
        area->verticalScrollBar()->setValue(area->widget()->mapFrom(area->viewport(), QPoint()).y() + top(QStringLiteral("apps.discord")) - 120);
        for (const char* id : { "app-2", "teams", "slack" })
        {
            const QString item = QStringLiteral("apps.") + QLatin1String(id);
            const int before = top(item);
            const int scrolled = area->verticalScrollBar()->value();
            QTest::mouseClick(row(window, item)->findChild<QAbstractButton*>(), Qt::LeftButton);
            QCOMPARE(shell.app.calls.takeLast(), QStringLiteral("select ") + QLatin1String(id));
            shell.app.snapshot.activeId = QString::fromLatin1(id);
            for (ServiceRow& entry : shell.app.snapshot.services)
            {
                if (entry.service.id != QLatin1String(id)) { continue; }
                entry.state.status = ServiceStatus::Active;
                entry.state.hasView = true;
                entry.memoryBytes = 90LL << 20;
            }
            shell.app.draw();
            QCOMPARE(top(item), before);                    // From the first moment
            QVERIFY(atRest(window));
            QCOMPARE(top(item), before);                    // to the last.
            if (QLatin1String(id) == QLatin1String("teams")) { QVERIFY(area->verticalScrollBar()->value() != scrolled); }
            // Whoever scrolls has let go of it.
            area->verticalScrollBar()->setValue(area->verticalScrollBar()->value() - 10);
            QCOMPARE(top(item), before + 10);
            shell.app.snapshot.services.first().service.name += u'x';
            shell.app.draw();
            QTest::qWait(600);
        }
    }

    void aChoiceOpensInPlace()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        PanelRow* colours = row(window, QStringLiteral("settings.colours"));
        QVERIFY(colours);
        if (colours->findChild<WordChoice*>()) { QSKIP("All values are in sight: aChoiceInWords()."); }
        const int folded = colours->height();
        QAbstractButton* head = colours->findChild<QAbstractButton*>();
        click(head);
        QTRY_VERIFY(colours->height() > folded + 60);
        QTest::qWait(300);
        shoot(window, QStringLiteral("choice"));
        const auto option = [&](const QString& name) -> QAbstractButton*
        {
            for (QAbstractButton* button : colours->findChildren<QAbstractButton*>())
            {
                if (button != head && button->isVisible() && button->text() == name) { return button; }
            }
            return nullptr;
        };
        QVERIFY(option(QStringLiteral("Light")));
        shell.app.calls.clear();
        click(option(QStringLiteral("Light")));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("settings") });
        QCOMPARE(shell.app.snapshot.settings.appearance, Appearance::Light);
        QTRY_COMPARE(colours->height(), folded);

        // Only one is open at a time, and Escape closes it without choosing.
        click(head);
        PanelRow* after = row(window, QStringLiteral("settings.sleepAfter"));
        click(after->findChild<QAbstractButton*>());
        QTRY_COMPARE(colours->height(), folded);
        QTRY_VERIFY(after->height() > folded + 60);
        shell.app.calls.clear();
        QTest::keyClick(after->findChild<QAbstractButton*>(), Qt::Key_Escape);
        QTRY_COMPARE(after->height(), folded);
        QCOMPARE(shell.app.calls, QStringList());
    }

    /** The other form of a choice: a radio group on one line. */
    void aChoiceInWords()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        PanelRow* colours = row(window, QStringLiteral("settings.colours"));
        auto* choice = colours->findChild<WordChoice*>();
        if (!choice) { QSKIP("The values open below the row: aChoiceOpensInPlace()."); }
        QCOMPARE(choice->accessibleName(), QStringLiteral("Light or dark"));
        const auto word = [&](PanelRow* which, const char* name) { return buttonNamed<QRadioButton>(which, QString::fromLatin1(name)); };
        const auto checked = [](PanelRow* which)
        {
            QStringList names;
            for (const QRadioButton* one : which->findChildren<QRadioButton*>()) { if (one->isChecked()) { names.append(one->accessibleName()); } }
            return names;
        };
        QCOMPARE(colours->findChildren<QRadioButton*>().size(), 3);
        QCOMPARE(checked(colours), QStringList { QStringLiteral("Dark") });
        // One stop for Tab, and no word moves when another becomes the strong one.
        QVERIFY(word(colours, "Dark")->focusPolicy() == Qt::TabFocus && word(colours, "Light")->focusPolicy() == Qt::NoFocus);
        const QRect before = word(colours, "System")->geometry();

        shell.app.calls.clear();
        QWidget* focus = window->focusWidget();
        click(word(colours, "Light"));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("settings") });
        QCOMPARE(shell.app.snapshot.settings.appearance, Appearance::Light);
        QCOMPARE(checked(colours), QStringList { QStringLiteral("Light") });
        QCOMPARE(window->focusWidget(), focus);             // Not by the mouse.
        QCOMPARE(word(colours, "System")->geometry(), before);
        click(word(colours, "Light"));                      // The same again: nothing.
        QCOMPARE(shell.app.calls.size(), 1);

        const auto press = [&](Qt::Key key) { QTest::keyClick(window->focusWidget(), key); return window->focusWidget()->accessibleName(); };
        word(colours, "Light")->setFocus(Qt::TabFocusReason);
        QCOMPARE(press(Qt::Key_Right), QStringLiteral("Dark"));
        QCOMPARE(press(Qt::Key_Right), QStringLiteral("Dark")); // The last one.
        QCOMPARE(shell.app.calls.size(), 2);
        QCOMPARE(press(Qt::Key_Home), QStringLiteral("System"));
        QCOMPARE(shell.app.snapshot.settings.appearance, Appearance::System);

        // Short on the screen, whole for a screen reader.
        PanelRow* after = row(window, QStringLiteral("settings.sleepAfter"));
        QCOMPARE(checked(after), QStringList { QStringLiteral("10 min") });
        QCOMPARE(word(after, "30 min")->text(), QStringLiteral("30"));
        shell.app.snapshot.settings.memorySaver = false;
        shell.app.draw();
        QVERIFY(!word(after, "30 min")->isEnabled());
        QCOMPARE(checked(after), QStringList { QStringLiteral("10 min") });
        QCOMPARE(after->height(), colours->height());       // One line each,
        after->resize(150, after->height());
        QVERIFY(after->heightForWidth(150) > colours->height()); // or more where they don't fit beside the text.
    }

    /** What an app does when nobody uses it, in either form of a choice, without the mouse. */
    void whenNotInUse()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        PanelRow* way = row(window, QStringLiteral("app.awake"));
        const QList<QRadioButton*> options = way->findChildren<QRadioButton*>();
        const auto chosen = [&]
        {
            QStringList names;
            for (const QRadioButton* one : options) { if (one->isChecked()) { names.append(one->accessibleName().isEmpty() ? one->text() : one->accessibleName()); } }
            return names.join(u'|');
        };
        const auto says = [&](const char* line)
        {
            const QList<Label*> labels = window->findChildren<Label*>();
            return std::ranges::any_of(labels, [&](const Label* one) { return one->isVisible() && one->text() == QLatin1String(line); });
        };
        // What the choice means stands below it. Who can't see that hears it where the keyboard is.
        const auto means = [&](const char* line)
        {
            QAbstractButton* const head = way->findChild<WordChoice*>() ? nullptr : way->findChild<QAbstractButton*>();
            const auto now = std::ranges::find_if(options, &QRadioButton::isChecked);
            const QString before = head ? chosen() : QStringLiteral("When not in use");
            return says(line) && (head ? head : *now)->accessibleDescription() == before + QStringLiteral(". ") + QLatin1String(line)
                && std::ranges::count_if(options, [&](const QRadioButton* one) { return one->accessibleDescription().contains(QLatin1String(line)); }) == (head ? 0 : 1);
        };
        QCOMPARE(options.size(), 3);
        QCOMPARE(chosen(), QStringLiteral("Sleep"));
        QVERIFY(means("No alerts until you open it."));

        shell.app.calls.clear();
        const auto press = [&](Qt::Key key) { QTest::keyClick(window->focusWidget(), key); };
        if (auto* words = way->findChild<WordChoice*>())
        {
            QCOMPARE(words->accessibleName(), QStringLiteral("When not in use"));
            options[0]->setFocus(Qt::TabFocusReason);
            press(Qt::Key_Right);
            QCOMPARE(window->focusWidget(), options[1]);
        }
        else
        {
            QAbstractButton* const head = way->findChild<QAbstractButton*>();
            QCOMPARE(head->accessibleName(), QStringLiteral("When not in use"));
            head->setFocus(Qt::TabFocusReason);
            press(Qt::Key_Space);
            press(Qt::Key_Down);
            QCOMPARE(window->focusWidget(), options[1]);
            press(Qt::Key_Return);
            QCOMPARE(window->focusWidget(), head);
        }
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("unused gmail check") });
        QCOMPARE(chosen(), QStringLiteral("Check every 5 min"));
        QVERIFY(means("On trial: alerts about 5 min late, little memory."));
        // The choice stays, and what it means does not.
        ServiceRow& gmail = *std::ranges::find(shell.app.snapshot.services, QStringLiteral("gmail"), [](const ServiceRow& one) { return one.service.id; });
        gmail.checkPause = LookPause::Metered;
        shell.app.draw();
        QVERIFY(means("Checks paused: metered network."));
        gmail.state.signedOut = true;
        shell.app.draw();
        QVERIFY(means("Signed out: no alerts until you sign in."));
        gmail.state.signedOut = false;
        gmail.checkPause = LookPause::None;
        shell.app.draw();
        QVERIFY(means("On trial: alerts about 5 min late, little memory."));

        // Whatever it says, no row is lower than its text, also where the words have little room.
        QVERIFY(atRest(window));
        const int height = way->height();
        shell.app.setWhenUnused(QStringLiteral("gmail"), WhenUnused::StayAwake);
        QVERIFY(atRest(window));
        QCOMPARE(way->height(), height);
        if (!way->findChild<WordChoice*>()) { return; }
        for (const int width : { way->width(), 230, 170 })
        {
            way->resize(width, way->heightForWidth(width));
            QRegion taken;
            for (const QRadioButton* one : options)
            {
                const QRect word = QRect(one->mapTo(way, QPoint()), one->size()).adjusted(7, 4, -7, -4); // Without what it reaches around the word.
                QVERIFY2(way->rect().contains(word), qPrintable(QString::number(width)));
                QVERIFY(!taken.intersects(word));
                taken += word;
            }
        }
    }

    void aRemarkHasALineOfItsOwn()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        for (const bool isStuck : { false, true })
        {
            for (ServiceRow& entry : shell.app.snapshot.services)
            {
                if (entry.service.id != QLatin1String("slack") && entry.service.id != QLatin1String("teams")) { continue; }
                entry.state.status = ServiceStatus::Sleeping;
                entry.isChecked = true;
                entry.cantBeChecked = isStuck && entry.service.id == QLatin1String("slack");
            }
            shell.app.draw();
            QVERIFY(atRest(window));
            const PanelRow* const slack = row(window, QStringLiteral("apps.slack"));
            const PanelRow* const teams = row(window, QStringLiteral("apps.teams"));
            QVERIFY(slack && teams);
            QCOMPARE(slack->item().detail, isStuck ? QStringLiteral("can't be checked right now") : QString());
            QCOMPARE(slack->y() == teams->y(), !isStuck);
        }
    }

    void aChoiceComesIntoSight()
    {
        Shell shell(true, { 1280, 560 });
        MainWindow* window = shell.window.get();
        QTest::qWait(300);
        auto* area = window->findChild<PanelView*>()->findChild<QScrollArea*>();
        PanelRow* after = row(window, QStringLiteral("settings.sleepAfter"));
        PanelRow* colours = row(window, QStringLiteral("settings.colours"));
        if (colours->findChild<WordChoice*>()) { QSKIP("All values are in sight: aChoiceInWords()."); }
        const auto top = [&](const PanelRow* which) { return which->mapTo(area->viewport(), QPoint()).y(); };
        const int folded = after->height();

        // The row stands at the lower edge: its values come into sight, all of them.
        const auto toTheEdge = [&] { area->verticalScrollBar()->setValue(area->verticalScrollBar()->value() + top(after) + folded + 8 - area->viewport()->height()); };
        toTheEdge();                                        // On the way the heading at the panel's foot goes, and the edge is lower.
        toTheEdge();
        QCOMPARE_GE(top(after), area->viewport()->height() - 2 * folded);
        QAbstractButton* head = after->findChild<QAbstractButton*>();
        QTest::mouseClick(head, Qt::LeftButton);
        QTRY_VERIFY(after->height() > folded + 60);
        QTest::qWait(300);
        QCOMPARE_LE(top(after) + after->height(), area->viewport()->height());

        // Another one opens below it. While the first closes above, the pressed row stays below the pointer.
        area->ensureWidgetVisible(colours, 0, 40);
        const int before = top(colours);
        QTest::mouseClick(colours->findChild<QAbstractButton*>(), Qt::LeftButton);
        for (int step = 0; step < 30 && after->height() > folded; ++step)
        {
            QTest::qWait(10);
            QVERIFY2(top(colours) <= before + 1, qPrintable(QString::number(top(colours) - before)));
            QCOMPARE_GE(top(colours) + colours->height(), std::min(before, area->viewport()->height() - colours->height()));
        }
        QTest::qWait(300);
        QCOMPARE(after->height(), folded);
        QCOMPARE_LE(top(colours) + colours->height(), area->viewport()->height());

        // The second click of a double click neither closes it again nor chooses what now lies below the pointer.
        shell.app.calls.clear();
        const int open = colours->height();
        for (QAbstractButton* button : colours->findChildren<QAbstractButton*>())
        {
            QMouseEvent second(QEvent::MouseButtonDblClick, QPointF(9, 9), button->mapToGlobal(QPointF(9, 9)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(button, &second);
            QTest::mouseRelease(button, Qt::LeftButton, Qt::NoModifier, QPoint(9, 9));
        }
        QTest::qWait(300);
        QCOMPARE(colours->height(), open);
        QCOMPARE(shell.app.calls, QStringList());

        // Without the saver there is nothing to choose, but the value can still be read.
        shell.app.snapshot.settings.memorySaver = false;
        shell.app.draw();
        QVERIFY(!head->isEnabled());
        QCOMPARE(head->accessibleDescription(), QStringLiteral("10 min"));
    }

    void anAppTravelsToItsNewPlace()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::qWait(300);
        const QPointer<PanelRow> slack = row(window, QStringLiteral("apps.slack"));
        const auto top = [](const PanelRow* which) { return which->pos().y(); };
        const int from = top(slack);
        const int heading = top(row(window, QStringLiteral("apps.teams")));
        QAbstractButton* sleep = buttonNamed(window, QStringLiteral("Put Slack to sleep"));
        sleep->setFocus(Qt::TabFocusReason);
        shell.app.snapshot.services[3].state.status = ServiceStatus::Sleeping;
        shell.app.snapshot.services[3].state.hasView = false;
        shell.app.snapshot.services[3].memoryBytes = -1;
        shell.app.draw();

        // The same row, on its way from where it was: nothing jumps.
        QCOMPARE(row(window, QStringLiteral("apps.slack")), slack.data());
        QCOMPARE(top(slack), from);
        QVERIFY(!sleep->isVisible());
        // The keyboard stays with the commands, at the next app that has one.
        QCOMPARE(window->focusWidget(), buttonNamed(window, QStringLiteral("Put Calendar to sleep")));
        QTRY_VERIFY(top(slack) > from + 10);
        QTest::qWait(300);
        QCOMPARE(top(slack), top(row(window, QStringLiteral("apps.teams"))));
        QCOMPARE_LT(top(slack), heading);                   // One row less stands above them.

        // And back again. A change on the way starts from where the row is.
        shell.app.snapshot.services[3].state.status = ServiceStatus::Loading;
        shell.app.snapshot.services[3].state.hasView = true;
        const int below = top(slack);
        shell.app.draw();
        QTRY_VERIFY(top(slack) < below - 10);
        const int middle = top(slack);
        shell.app.snapshot.services[3].state.status = ServiceStatus::Sleeping;
        shell.app.snapshot.services[3].state.hasView = false;
        shell.app.draw();
        QCOMPARE_LE(std::abs(top(slack) - middle), 1);
        QTest::qWait(300);
        QCOMPARE(top(slack), below);
        QVERIFY(slack && slack->isVisible());
    }

    void theOpenAppMayGo()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        QTest::qWait(300);
        shell.app.snapshot.activeId.clear();
        shell.app.draw();
        QVERIFY(!row(window, QStringLiteral("app.header")));
        shell.app.snapshot.activeId = QStringLiteral("slack");
        shell.app.draw();
        QVERIFY(row(window, QStringLiteral("app.header")));
        for (ServiceRow& each : shell.app.snapshot.services)
        {
            each.service.enabled = false;
            each.state.status = ServiceStatus::Disabled;
            each.state.hasView = false;
        }
        shell.app.snapshot.activeId.clear();
        shell.app.draw();
        QTest::qWait(300);
        QVERIFY(buttonNamed(window, QStringLiteral("Show Slack")));
        shell.app.snapshot.services.clear();
        shell.app.draw();
        QTest::qWait(300);
        QVERIFY(row(window, QStringLiteral("settings.sleep")));
    }

    void whatIsInSightStays()
    {
        // An app falls asleep by itself far above, while a setting is about to be pressed.
        Shell shell(true, { 1280, 620 });
        MainWindow* window = shell.window.get();
        QTest::qWait(300);
        auto* area = window->findChild<PanelView*>()->findChild<QScrollArea*>();
        PanelRow* saver = row(window, QStringLiteral("settings.sleep"));
        area->verticalScrollBar()->setValue(saver->y() - 200);
        const auto top = [&] { return saver->mapTo(area->viewport(), QPoint()).y(); };
        const int before = top();
        const int inside = saver->y();
        for (const int index : { 3, 5 })
        {
            shell.app.snapshot.services[index].state.status = ServiceStatus::Sleeping;
            shell.app.snapshot.services[index].state.hasView = false;
        }
        shell.app.draw();
        for (int step = 0; step < 15; ++step)
        {
            QCOMPARE(top(), before);
            QTest::qWait(20);
        }
        QVERIFY(saver->y() != inside);                      // It did have to make up for something.
    }

    /** Their heading is always in sight, and as long as they are not, a press on it goes there. */
    void theSettingsAreOnePressAway()
    {
        Shell shell(true, { 1280, 620 });
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::qWait(300);
        auto* panel = window->findChild<PanelView*>();
        const auto foot = [&] { return buttonNamed(panel, QStringLiteral("Go to the settings")); };
        const auto topOf = [&](const QWidget* widget) { return widget->mapTo(panel, QPoint()).y(); };
        const Label* heading = nullptr;
        for (const Label* one : panel->findChildren<Label*>()) { if (one->text() == QStringLiteral("Settings")) { heading = one; } }
        QVERIFY(heading);
        QVERIFY(foot());
        QVERIFY(topOf(heading) > panel->height());
        const int below = theme::current().panelRise();     // The panel's first rows lie so far down in it: below the title bar.
        const QWidget* gear = buttonNamed(window, QStringLiteral("Close the settings"));
        // Level with the gear, or a little higher where that is what its letters need. tst_ui_look measures them.
        const int higher = gear->mapTo(window, QPoint()).y() - foot()->mapTo(window, QPoint()).y();
        QVERIFY2(higher >= 0 && higher <= (theme::current().hasShelves() ? 4 : 0), qPrintable(QString::number(higher)));

        // A row that comes into sight for the keyboard does not stop below it.
        QAbstractButton* last = buttonNamed(panel, QStringLiteral("Show Messenger"));
        last->setFocus(Qt::TabFocusReason);
        QVERIFY(foot());
        QVERIFY(topOf(last) + last->height() <= topOf(foot()));
        panel->setScrollPosition(0);

        // On glass it is a button. That goes when the heading comes to its place, and nobody can press the rows below it.
        const bool isGlass = theme::current().hasShelves();
        // Else it is the heading, and that never jumps: it waits at the foot, then goes with the rows, and the button with it.
        const auto word = [&] { return foot() ? topOf(foot()) + (gear->height() - heading->height()) / 2 : topOf(heading); };
        const int middle = gear->mapTo(window, gear->rect().center()).y() - panel->mapTo(window, QPoint()).y();
        const int lowest = isGlass ? middle - heading->height() / 2 : word();
        const int change = topOf(heading) - lowest;
        const PanelRow* first = row(window, QStringLiteral("settings.popups"));
        for (int position = change - 70; isGlass && position < change + 20; ++position)
        {
            panel->setScrollPosition(position);
            QCOMPARE(panel->scrollPosition(), position);
            if (std::abs(position - change) > 1) { QCOMPARE(foot() != nullptr, position < change); }
            if (!foot()) { continue; }
            QCOMPARE(panel->childAt(panel->width() - 60, middle)->objectName(), QStringLiteral("rowsBelowFoot"));
        }
        int asButton = 0;
        for (int position = change - 3; !isGlass && topOf(first) + first->height() > panel->height() - 4; ++position)
        {
            panel->setScrollPosition(position);
            QCOMPARE(panel->scrollPosition(), position);
            QCOMPARE(word(), std::min(lowest, topOf(heading)));
            // A button as long as there is nothing below it.
            QCOMPARE(foot() != nullptr, topOf(first) + first->height() > panel->height());
            if (foot() && position > change) { ++asButton; }
        }
        QVERIFY(isGlass || asButton > 20);
        QVERIFY(!foot());
        panel->setScrollPosition(change + (isGlass ? -10 : 10));
        click(foot());
        QTRY_COMPARE(topOf(heading), below + 6);

        // The wheel turns the panel there as well.
        panel->setScrollPosition(0);
        const QPoint over = foot()->rect().center();
        QWheelEvent wheel(over, foot()->mapToGlobal(over), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(foot(), &wheel);
        QVERIFY(panel->scrollPosition() > 0);

        panel->setScrollPosition(0);
        click(foot());
        QTRY_COMPARE(topOf(heading), below + 6);
        QTRY_VERIFY(!foot());
        QVERIFY(!panel->isAncestorOf(window->focusWidget()) || window->focusWidget() == last); // A click takes no keyboard.

        // With the keyboard it is the panel's first stop, before all the rows above them, and then one is at the first of them.
        panel->setScrollPosition(0);
        tile(window, QStringLiteral("gmail"))->setFocus(Qt::TabFocusReason);
        for (int stop = 0; stop < 5 && !panel->isAncestorOf(window->focusWidget()); ++stop) { QTest::keyClick(window->focusWidget(), Qt::Key_Tab); }
        QCOMPARE(window->focusWidget(), foot());
        QTest::keyClick(foot(), Qt::Key_Tab);
        QCOMPARE(panel->focusedItem(), QStringLiteral("app.edit"));
        QCOMPARE(panel->scrollPosition(), 0);
        QTest::keyClick(window->focusWidget(), Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(window->focusWidget(), foot());
        QTest::keyClick(foot(), Qt::Key_Return);
        QTRY_COMPARE(window->focusWidget(), buttonNamed(panel, QStringLiteral("Pop-up alerts, all apps")));
        QTRY_COMPARE(topOf(heading), below + 6);
    }

    /** The button at the foot hands the keyboard on when it goes. That moves nothing, and a key does nothing to a row out of sight. */
    void theFootHandsTheKeyboardOnWithoutAJump()
    {
        Shell shell(true, { 1280, 620 });
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::qWait(300);
        auto* panel = window->findChild<PanelView*>();
        auto* bar = panel->findChild<QScrollArea*>()->verticalScrollBar();
        QWidget* const foot = buttonNamed(panel, QStringLiteral("Go to the settings"));
        foot->setFocus(Qt::TabFocusReason);
        const Settings before = shell.app.snapshot.settings;
        int position = 0;
        for (; window->focusWidget() == foot && position < bar->maximum(); position += 6)
        {
            bar->setValue(position);
            QCOMPARE(bar->value(), position);
        }
        QCOMPARE(panel->focusedItem(), QStringLiteral("settings.popups"));
        QCOMPARE(bar->value(), position - 6);
        const auto isInSight = [&] { return !row(window, QStringLiteral("settings.popups"))->visibleRegion().isEmpty(); };
        QCOMPARE(isInSight(), !theme::current().hasShelves()); // On glass the button goes earlier than where the heading is one.
        QTest::qWait(550);                                  // By now a key counts.
        if (!isInSight()) { QTest::keyClick(window->focusWidget(), Qt::Key_Space); }
        QVERIFY(isInSight());
        QCOMPARE(shell.app.snapshot.settings, before);
        QTest::keyClick(window->focusWidget(), Qt::Key_Space);
        QVERIFY(shell.app.snapshot.settings != before);
    }

    void closingThePanelMayBeTakenBack()
    {
        Shell shell(true, { 1280, 620 });
        MainWindow* window = shell.window.get();
        QTest::qWait(300);
        const QPointer<PanelView> panel = window->findChild<PanelView*>();
        panel->setScrollPosition(300);
        const QPoint inside = panel->mapTo(window, QPoint(120, 200));
        QVERIFY(panel->isAncestorOf(window->childAt(inside)));

        window->toggleSidebar();
        QVERIFY(panel);
        QVERIFY(!panel->isAncestorOf(window->childAt(inside))); // A click there means the page, which is about to cover it.
        QTest::qWait(20);
        window->toggleSidebar();                            // The same one turns round.
        QTest::qWait(350);
        settle();
        QCOMPARE(window->findChildren<PanelView*>().size(), 1);
        QCOMPARE(window->findChild<PanelView*>(), panel.data());
        QVERIFY(panel->isAncestorOf(window->childAt(inside)));
        QCOMPARE(panel->scrollPosition(), 300);

        // Closed it is gone, and the next one begins where it was left.
        window->toggleSidebar();
        QTest::qWait(350);
        settle();
        QVERIFY(!panel);
        window->toggleSidebar();
        QTest::qWait(300);
        QCOMPARE(window->findChild<PanelView*>()->scrollPosition(), 300);
    }

    void aHeldStepRepeats()
    {
        Shell shell;
        auto* more = buttonNamed(shell.window.get(), QStringLiteral("Zoom in"));
        shell.app.calls.clear();
        QTest::mousePress(more, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(shell.app.snapshot.services[0].service.zoom > 1.25, 3000);
        QTest::mouseRelease(more, Qt::LeftButton);
        const qsizetype calls = shell.app.calls.size();
        QTest::qWait(250);
        QCOMPARE(shell.app.calls.size(), calls);
    }

    /** Whoever goes on pressing at the end of the range must not be led back. */
    void aStepAtTheEndKeepsTheKeyboard()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::qWait(600);
        const auto zoom = [&] { return shell.app.snapshot.services[0].service.zoom; };
        for (const auto& [name, other, end] : { std::tuple(QStringLiteral("Zoom out"), QStringLiteral("Zoom in"), format::ZoomMinimum), std::tuple(QStringLiteral("Zoom in"), QStringLiteral("Zoom out"), format::ZoomMaximum) })
        {
            auto* step = buttonNamed<ShellButton>(window, name);
            step->setFocus(Qt::TabFocusReason);
            for (int i = 0; i < 60; ++i) { QTest::keyClick(window->focusWidget(), i % 2 == 0 ? Qt::Key_Return : Qt::Key_Space); }
            QCOMPARE(zoom(), end);
            QCOMPARE(window->focusWidget(), step);
            QVERIFY(!step->isUseful());
            QTest::mouseClick(step, Qt::LeftButton);
            QCOMPARE(zoom(), end);
            QVERIFY(!step->isDown());

            // Without the keyboard it is a disabled button like any other, and useful again as soon as there is a way back.
            auto* back = buttonNamed<ShellButton>(window, other);
            back->setFocus(Qt::TabFocusReason);
            QVERIFY(!step->isEnabled());
            QTest::keyClick(back, Qt::Key_Return);
            QVERIFY(step->isEnabled() && step->isUseful());
            QVERIFY(zoom() != end);
        }
        // "Back" ends as well, at the first page. Its neighbour would go forward again.
        ServiceState& state = shell.app.snapshot.services[0].state;
        state.canGoBack = true;
        shell.app.draw();
        shell.app.onCall = [&](const QString& call)
        {
            if (call != QStringLiteral("back")) { return; }
            state.canGoBack = false;
            state.canGoForward = true;
            shell.app.draw();
        };
        buttonNamed(window, QStringLiteral("Back"))->setFocus(Qt::TabFocusReason);
        shell.app.calls.clear();
        for (int i = 0; i < 3; ++i) { QTest::keyClick(window->focusWidget(), Qt::Key_Return); }
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("back") });
        shell.app.onCall = {};

        // Held with the mouse it repeats itself up to the end and stays there.
        QTest::mousePress(buttonNamed(window, QStringLiteral("Zoom out")), Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(zoom(), format::ZoomMinimum, 9000);
        QTest::qWait(300);
        QCOMPARE(zoom(), format::ZoomMinimum);
    }

    void lateClicksHitNothing()
    {
        // "Sleep" takes a row away and another one moves under the pointer: a second click must not put that to sleep too.
        Shell shell;
        MainWindow* window = shell.window.get();
        QAbstractButton* sleep = buttonNamed(window, QStringLiteral("Put Slack to sleep"));
        const QPoint where = sleep->mapTo(window, sleep->rect().center());
        Q_UNUSED(where);
        click(sleep);
        shell.app.snapshot.services[3].state.status = ServiceStatus::Sleeping;
        shell.app.snapshot.services[3].state.hasView = false;
        shell.app.draw();
        settle();
        shell.app.calls.clear();
        QAbstractButton* other = buttonNamed(window, QStringLiteral("Put Team wiki to sleep"));
        QVERIFY(other);
        QTest::mouseClick(other, Qt::LeftButton);
        QCOMPARE(shell.app.calls, QStringList());
        QTest::qWait(550);
        QTest::mouseClick(other, Qt::LeftButton);
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("sleep app-1") });
    }

    /** Light or dark makes the whole panel anew. What lies where it lay before is pressed as before; what does not takes nothing at first. */
    void aNewPanelTakesPressesWhereNothingMoved()
    {
        QFETCH_GLOBAL(const QString, theme);
        Shell shell;
        MainWindow* window = shell.window.get();
        const auto press = [&]
        {
            shell.app.calls.clear();
            click(row(window, QStringLiteral("app.popups"))->findChild<QCheckBox*>());
            return shell.app.calls.size();
        };
        QTest::qWait(600);
        const QPointer<PanelView> before = window->findChild<PanelView*>();
        wear(theme, Appearance::Light);
        QVERIFY(!before);
        QCOMPARE(press(), 1);

        wear(theme == QLatin1String("soft") ? QStringLiteral("type") : QStringLiteral("soft"), Appearance::Light);
        QCOMPARE(press(), 0);
        QTest::qWait(600);
        QCOMPARE(press(), 1);
    }

    /** After a press something else may be where the hand still is, or where the keyboard goes. */
    void aSecondPressHitsNothing()
    {
        HubSnapshot snapshot = preview::mockup();
        snapshot.services[0].hasRememberedPermissions = true;
        Shell shell(true, { 1280, 900 }, snapshot);
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::qWait(600);
        auto* panel = window->findChild<PanelView*>();
        const auto foot = [&] { return buttonNamed(panel, QStringLiteral("Go to the settings")); };
        const auto space = [&] { QTest::keyClick(window->focusWidget(), Qt::Key_Space); };

        // "Reset site permissions" takes its own row away. The keyboard stays beside it, and the panel where it is.
        shell.app.onCall = [&](const QString& call)
        {
            if (!call.startsWith(QStringLiteral("resetPermissions"))) { return; }
            shell.app.snapshot.services[0].hasRememberedPermissions = false;
            shell.app.draw();
        };
        shell.app.calls.clear();
        row(window, QStringLiteral("app.permissions"))->findChild<QAbstractButton*>()->setFocus(Qt::TabFocusReason);
        space();
        settle();
        QVERIFY(!row(window, QStringLiteral("app.permissions")));
        QCOMPARE(panel->focusedItem(), QStringLiteral("app.place"));
        QCOMPARE(panel->scrollPosition(), 0);
        space();
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("resetPermissions gmail") });
        QTest::qWait(550);
        space();                                            // From then on it counts.
        QCOMPARE(shell.app.calls.size(), 2);

        // "Hide" is there for the next app as well.
        shell.app.onCall = [&](const QString& call)
        {
            if (call != QStringLiteral("enable gmail 0")) { return; }
            shell.app.snapshot.activeId = QStringLiteral("calendar");
            shell.app.draw();
        };
        shell.app.calls.clear();
        row(window, QStringLiteral("app.away"))->findChild<QAbstractButton*>()->setFocus(Qt::TabFocusReason);
        space();
        settle();
        QCOMPARE(panel->focusedItem(), QStringLiteral("app.away"));
        space();
        QVERIFY2(shell.app.calls.filter(QStringLiteral("calendar")).isEmpty(), qPrintable(shell.app.calls.join(u' ')));
        shell.app.onCall = {};
        QTest::qWait(550);

        // Another program's button goes with its row, and the keyboard is led to an app. It must not open that.
        shell.app.addProgram(QStringLiteral("program:wechat"));
        shell.app.draw();
        settle();
        QTest::qWait(550);
        shell.app.calls.clear();
        row(window, QStringLiteral("apps.program:wechat"))->command()->setFocus(Qt::TabFocusReason);
        space();
        settle();
        QVERIFY(!row(window, QStringLiteral("apps.program:wechat")));
        space();
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("drop program:wechat") });
        QTest::qWait(550);
        panel->setScrollPosition(0);

        // The way to the settings, with the keyboard and with the mouse: at each of these heights a switch arrives below the pointer.
        const Settings before = shell.app.snapshot.settings;
        foot()->setFocus(Qt::TabFocusReason);
        space();
        QTRY_COMPARE(panel->focusedItem(), QStringLiteral("settings.popups"));
        space();
        QCOMPARE(shell.app.snapshot.settings, before);
        QVERIFY(atRest(panel));
        for (const int height : { 600, 640, 672, 752 })
        {
            window->resize(1280, height);
            panel->setScrollPosition(0);
            QTest::qWait(550);
            const QPoint there = foot()->mapTo(window, QPoint(60, foot()->height() / 2));
            QTest::mouseClick(window->windowHandle(), Qt::LeftButton, {}, there);
            QVERIFY(atRest(panel));
            QTest::mouseClick(window->windowHandle(), Qt::LeftButton, {}, there);
            QCOMPARE(shell.app.snapshot.settings, before);
        }
    }

    /** A row of clicks belongs to the button on which it began, whatever comes to its place meanwhile. */
    void aDoubleClickMeansOneButton()
    {
        QWidget window;
        window.resize(300, 200);
        QStringList pressed;
        const auto button = [&](const QString& name)
        {
            auto* made = new QPushButton(name, &window);
            made->setGeometry(100, 50, 100, 60);
            connect(made, &QPushButton::clicked, &window, [&pressed, name] { pressed.append(name); });
            return made;
        };
        const auto take = [&] { return std::exchange(pressed, {}).join(u' '); };
        QPushButton* below = button(QStringLiteral("below"));
        QPushButton* above = button(QStringLiteral("above"));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        Hand hand(above);
        for (int i = 0; i < 4; ++i) { hand.click(); }       // One that stays gets all of them.
        QCOMPARE(take(), QStringLiteral("above above above above"));

        connect(above, &QPushButton::clicked, above, &QWidget::hide);
        hand.click(1000);
        for (int i = 0; i < 3; ++i) { hand.click(); }       // Also the third and the fourth.
        QCOMPARE(take(), QStringLiteral("above"));
        QVERIFY(!below->isDown());
        hand.click(1000);
        QCOMPARE(take(), QStringLiteral("below"));
        above->show();
        hand.click(1000);
        hand.click(0);                                      // Within one step of the clock.
        hand.click(0);
        QCOMPARE(take(), QStringLiteral("above"));

        above->show();
        hand.click(1000);
        Hand(QPoint(window.mapToGlobal(QPoint(110, 60)))).click(); // Somewhere else on it a press is a new one, however fast.
        QCOMPARE(take(), QStringLiteral("above below"));

        // Made anew, as with another look, it is still the same button.
        connect(below, &QPushButton::clicked, &window, [&] { below->deleteLater(); below = button(QStringLiteral("below")); below->show(); }, Qt::SingleShotConnection);
        hand.click(1000);
        settle();
        hand.click();
        QCOMPARE(take(), QStringLiteral("below below"));

        // A menu closes, and what is behind it is not meant.
        QMenu menu;
        menu.addAction(QStringLiteral("One"), &window, [&] { pressed.append(QStringLiteral("One")); });
        menu.popup(below->mapToGlobal(QPoint(60, 30)));     // Not where the pointer is: there a menu takes no release.
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        Hand onMenu(menu.mapToGlobal(menu.actionGeometry(menu.actions().constFirst()).topLeft() + QPoint(8, 8)));
        onMenu.click(1000);
        QVERIFY(!menu.isVisible());
        onMenu.click();
        QCOMPARE(take(), QStringLiteral("One"));
        onMenu.click(1000);
        QCOMPARE(take(), QStringLiteral("below"));
    }

    /** The window is made anew between two clicks, and by then the tile of the app says something else about it. */
    void anAppIsTheSameWhateverItsTileSays()
    {
        Shell shell;
        const QString id = QStringLiteral("slack");
        const QString select = QStringLiteral("select slack");
        const QPoint place = shell.window->pos();
        const QString said = tile(shell.window.get(), id)->accessibleName();
        Hand hand(tile(shell.window.get(), id));
        hand.click(1000);
        QCOMPARE(shell.app.calls.count(select), 1);

        shell.app.hosts.clear();
        shell.window.reset(MainWindow::create(shell.app));
        shell.window->resize(1280, 820);
        shell.window->move(place);
        shell.app.hosts = { shell.window.get() };
        shell.app.snapshot.services[3].badge = 7;
        shell.app.draw();
        shell.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(shell.window.get()));
        QVERIFY(tile(shell.window.get(), id)->accessibleName() != said);
        for (int i = 0; i < 3; ++i) { hand.click(); }
        QCOMPARE(shell.app.calls.count(select), 4);
    }

    /** The window goes away or a question comes while a button is held: the release never arrives. */
    void aPressEndsWithItsWindow()
    {
        QWidget window;
        window.resize(300, 200);
        QPushButton button(QStringLiteral("Button"), &window);
        button.setGeometry(100, 50, 100, 60);
        QSignalSpy clicks(&button, &QPushButton::clicked);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::mousePress(&button, Qt::LeftButton);
        QVERIFY(button.isDown());
        window.hide();
        QVERIFY(!button.isDown());
        QTest::mouseRelease(&button, Qt::LeftButton);
        button.setDown(true);                               // As by a second press that was already on its way.
        window.show();
        QVERIFY(!button.isDown());

        QTest::mousePress(&button, Qt::LeftButton);
        QDialog question(&window);
        question.setModal(true);
        question.show();
        QVERIFY(!button.isDown());
        question.close();
        QTest::mouseRelease(&button, Qt::LeftButton);
        QCOMPARE(clicks.size(), 0);
        QTest::mouseClick(&button, Qt::LeftButton);
        QCOMPARE(clicks.size(), 1);
    }

    /** The rows of the panel move under a pointer that rests. */
    void whatMovesKnowsWhereThePointerIs()
    {
        QWidget window;
        window.resize(300, 300);
        QPushButton one(QStringLiteral("One"), &window);
        QPushButton two(QStringLiteral("Two"), &window);
        one.setGeometry(100, 50, 100, 60);
        two.setGeometry(100, 150, 100, 60);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QPoint place = one.mapTo(&window, one.rect().center());
        QCursor::setPos(window.mapToGlobal(place));
        QTest::mouseMove(window.windowHandle(), place);
        QTRY_VERIFY(one.underMouse());
        QVERIFY(!two.underMouse());

        one.move(100, 200);
        two.move(100, 50);
        QTRY_VERIFY(two.underMouse());
        QVERIFY(!one.underMouse());
        two.move(100, 120);
        QTRY_VERIFY(!two.underMouse());
        QVERIFY(!one.underMouse() && window.underMouse());

        // A window that has gone has no pointer on it, and does not come back with it.
        two.move(100, 50);
        QTRY_VERIFY(two.underMouse());
        window.hide();
        QCursor::setPos(window.mapToGlobal(QPoint(400, 400)));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::qWait(100);
        QVERIFY(!one.underMouse() && !two.underMouse() && !window.underMouse());
        QCursor::setPos(window.mapToGlobal(place));
        QTest::mouseMove(window.windowHandle(), place);
        QTRY_VERIFY(two.underMouse());
        two.move(100, 120);
        QTRY_VERIFY(!two.underMouse());

        // Pressed as soon as it has come. Qt tells what was pressed that the pointer has gone, and not what had been there before.
        two.move(100, 50);
        QTRY_VERIFY(two.underMouse());
        one.move(100, 50);
        two.move(100, 150);
        Hand(window.mapToGlobal(place)).click(1000);
        QTRY_VERIFY(one.underMouse());
        QVERIFY(!two.underMouse());
        one.move(100, 200);
        QTRY_VERIFY(!one.underMouse());

        // It goes to a window that lies over this one, and what it was on goes away because of that. What is behind has never had it.
        two.move(100, 50);
        QTRY_VERIFY(two.underMouse());
        struct Arrow : QPushButton
        {
            using QPushButton::QPushButton;
            void leaveEvent(QEvent*) override { hide(); }
        } arrow(&window);
        arrow.setGeometry(100, 50, 100, 60);
        arrow.show();
        QTRY_VERIFY(arrow.underMouse());
        QEvent gone(QEvent::Leave);
        QCoreApplication::sendEvent(window.windowHandle(), &gone);
        QVERIFY(arrow.isHidden());
        QTRY_VERIFY(!two.underMouse() && !window.underMouse());
        QTest::mouseMove(window.windowHandle(), place + QPoint(1, 0));
        two.move(100, 150);

        // Where the pointer is not in the window, nothing is told anything.
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(window.windowHandle(), &leave);
        QTRY_VERIFY(!window.underMouse());
        one.move(100, 50);
        settle();
        QVERIFY(!one.underMouse());
    }

    /** The thin bar of a list is there while the pointer is in the list. It goes to a menu that has just opened. */
    void whatIsLeftForAMenuIsPaintedAnew()
    {
        QWidget window;
        window.resize(300, 300);
        auto* content = new QWidget;
        content->setMinimumHeight(900);
        QuietScroll list(content, true, &window);
        list.setGeometry(0, 0, 200, 300);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCursor::setPos(window.mapToGlobal(QPoint(100, 100)));
        QTest::mouseMove(window.windowHandle(), QPoint(100, 100));
        QTRY_VERIFY(list.underMouse());
        settle();

        struct Painted : QObject
        {
            int times = 0;
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() == QEvent::Paint) { ++times; }
                return false;
            }
        } bar;
        list.verticalScrollBar()->installEventFilter(&bar);
        QMenu menu;
        menu.addAction(QStringLiteral("One"));
        menu.popup(window.mapToGlobal(QPoint(220, 100)));
        QTRY_VERIFY(!list.underMouse());
        QTRY_VERIFY(bar.times > 0);
        QVERIFY(menu.isVisible());
    }

    /** The next message comes to the place of the one that was answered, on the same button. */
    void aDoubleClickAnswersOneMessage()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        auto* messages = window->findChild<Messages*>();
        int opened = 0;
        for (const QString& name : { QStringLiteral("One"), QStringLiteral("Two"), QStringLiteral("Six") })
        {
            window->showStatus(name, Tone::Error, { QStringLiteral("Open"), [&] { ++opened; } });
        }
        settle();
        Hand opens(buttonNamed(window, QStringLiteral("Open")));
        for (int i = 0; i < 3; ++i) { opens.click(); }
        QCOMPARE(opened, 1);
        QCOMPARE(messages->text(), QStringLiteral("Two"));
        Hand dismisses(buttonNamed(window, QStringLiteral("Dismiss message")));
        dismisses.click();
        dismisses.click();
        QCOMPARE(messages->text(), QStringLiteral("One"));
        dismisses.click(1000);
        QCOMPARE(messages->text(), QString());
        QCOMPARE(opened, 1);
    }

    void aSwitchShowsWhatIsAndNotWhatWasClicked()
    {
        Shell shell;
        shell.app.hosts.clear(); // The application ignores the change...
        auto* toggle = buttonNamed(shell.window.get(), QStringLiteral("Pop-up alerts"));
        shell.app.calls.clear();
        click(toggle);
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("notifications gmail 0 1") });
        QVERIFY(toggle->isChecked());
        static_cast<PageHost&>(*shell.window).render(shell.app.snapshot); // ...or takes it.
        QVERIFY(!toggle->isChecked());
    }

    void saysWhereThePageIs()
    {
        Shell shell;
        settle();
        const auto address = [&] { return row(shell.window.get(), QStringLiteral("app.header"))->item().detail; };
        const auto banner = [&]() -> Label*
        {
            for (Label* label : shell.window->findChildren<Label*>(QStringLiteral("elsewhere"))) { if (label->isVisible()) { return label; } }
            return nullptr;
        };
        ServiceRow& gmail = shell.app.snapshot.services[0];
        QCOMPARE(address(), QStringLiteral("mail.google.com"));
        QVERIFY(!banner());

        // A look-alike: in Punycode, with the end of a long name, in the panel and over the page.
        gmail.pageOrigin = QUrl(QStringLiteral("https://g\u043Eogle.com/signin"));
        gmail.pageIsForeign = true;
        shell.app.draw();
        settle();
        const QString host = gmail.pageOrigin.host(QUrl::FullyEncoded);
        QVERIFY(host.startsWith(QStringLiteral("xn--")));
        QCOMPARE(address(), QStringLiteral("now on ") + host);
        QVERIFY(banner() && banner()->text().contains(host));
        shoot(shell.window.get(), QStringLiteral("elsewhere"));
        // The end of a long name decides whose site it is, so the front goes.
        gmail.pageOrigin = QUrl(QStringLiteral("https://") + QStringLiteral("accounts.google.com.").repeated(4) + QStringLiteral("sign-in.evil.example/"));
        shell.app.draw();
        QVERIFY(address().startsWith(QStringLiteral("now on …")) && address().endsWith(QStringLiteral("sign-in.evil.example")));
        shell.window->resize(shell.window->minimumSize());
        settle();
        shoot(shell.window.get(), QStringLiteral("elsewhere-narrow"));
        QVERIFY(banner());
        QCOMPARE_GE(banner()->height(), banner()->heightForWidth(banner()->width())); // Nothing of it is cut off.
        QCOMPARE(shell.window->size(), shell.window->minimumSize());
        shell.app.snapshot.settings.sidebarCollapsed = true;
        shell.app.draw();
        settle();
        QVERIFY(banner());
    }

    void panelFollowsPreferenceAndWidth()
    {
        Shell shell(true);
        MainWindow* window = shell.window.get();
        const auto panel = [&] { QTest::qWait(300); settle(); return window->findChild<PanelView*>(); }; // It slides away first.
        QVERIFY(panel());
        window->toggleSidebar();
        QVERIFY(shell.app.snapshot.settings.sidebarCollapsed);
        QVERIFY(!panel()); // freed, not only hidden
        click(buttonNamed(window, QStringLiteral("Settings")));
        QVERIFY(panel());

        window->resize(900, 700);
        QVERIFY(!panel());
        QVERIFY(!shell.app.snapshot.settings.sidebarCollapsed); // the preference itself is untouched
        shell.app.calls.clear();
        window->toggleSidebar();
        QVERIFY(panel());
        QCOMPARE(shell.app.calls, QStringList()); // for this session only
        shell.app.snapshot.settings.sidebarCollapsed = true; // changed elsewhere: counts as a toggle
        shell.app.draw();
        QVERIFY(!panel());
        shell.app.snapshot.settings.sidebarCollapsed = false;
        shell.app.draw();
        QVERIFY(panel());
        window->resize(1200, 700);
        QVERIFY(panel());
        window->resize(900, 700);
        QVERIFY(!panel());
    }

    void keyboardReachesEverything()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        for (const QAbstractButton* button : window->findChildren<QAbstractButton*>())
        {
            if (!button->isVisibleTo(window)) { continue; }
            QVERIFY2(!button->accessibleName().isEmpty() || !button->text().isEmpty(), button->metaObject()->className());
        }

        QStringList stops;
        QWidget* first = nullptr;
        for (int step = 0; step < 120; ++step)
        {
            QTest::keyClick(window->focusWidget() ? window->focusWidget() : window, Qt::Key_Tab);
            QWidget* focus = window->focusWidget();
            QVERIFY(focus);
            if (focus == first) { break; }
            if (!first) { first = focus; }
            stops.append(focus->accessibleName().isEmpty() && qobject_cast<QAbstractButton*>(focus)
                             ? qobject_cast<QAbstractButton*>(focus)->text() : focus->accessibleName());
        }
        for (const char* name : { "Back", "Zoom in", "Dock mode", "Add an app", "Close the settings", "Edit", "Send test alert", "Hide", "Go to the settings", "Put idle apps to sleep", "Pop-up alerts, all apps",
                                  "Higher", "Check now", "Show Messenger", "Put Slack to sleep" })
        {
            QVERIFY2(stops.contains(QString::fromLatin1(name)), name);
        }
        // The rail is one stop, at the selected app.
        QCOMPARE(stops.filter(QStringLiteral("Gmail: 7 unread")).size(), 1);
        QCOMPARE(stops.filter(QStringLiteral("Discord: 99+")).size(), 0);

        AppTile* gmail = tile(window, QStringLiteral("gmail"));
        gmail->setFocus(Qt::TabFocusReason);
        QTest::keyClick(gmail, Qt::Key_Down);
        QCOMPARE(window->focusWidget(), tile(window, QStringLiteral("discord")));
        QTest::keyClick(window->focusWidget(), Qt::Key_End);
        QCOMPARE(window->focusWidget(), tile(window, QStringLiteral("app-2")));
        QTest::keyClick(window->focusWidget(), Qt::Key_Home);
        QTest::keyClick(window->focusWidget(), Qt::Key_Down);
        shell.app.calls.clear();
        QTest::keyClick(window->focusWidget(), Qt::Key_Return);
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("select discord") });

        // Alt+Down moves the app, and the focus goes along.
        shell.app.calls.clear();
        QTest::keyClick(window->focusWidget(), Qt::Key_Down, Qt::AltModifier);
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("reorder gmail,slack,messenger,discord,teams,app-1,app-2") });
        QCOMPARE(railOrder(window).at(2), QStringLiteral("discord"));
        QCOMPARE(window->focusWidget(), tile(window, QStringLiteral("discord")));
        // Switches work with the space bar.
        auto* saver = buttonNamed(window, QStringLiteral("Put idle apps to sleep"));
        saver->setFocus(Qt::TabFocusReason);
        QTest::keyClick(saver, Qt::Key_Space);
        QVERIFY(!shell.app.snapshot.settings.memorySaver);
    }

    /** Title bar, rail, panel, page, from the left to the right, whatever has been made anew since the window was. */
    void tabFollowsTheEye()
    {
        QFETCH_GLOBAL(QString, theme);
        Shell shell;
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        FakePage page;
        page.setAccessibleName(QStringLiteral("page"));
        window->showPage(&page);
        const auto walk = [&](bool back)
        {
            page.setFocus();
            QStringList names;
            for (int step = 0; step < 120; ++step)
            {
                QTest::keyClick(window->focusWidget(), Qt::Key_Tab, back ? Qt::ShiftModifier : Qt::NoModifier);
                const auto* button = qobject_cast<QAbstractButton*>(window->focusWidget());
                names.append(window->focusWidget()->accessibleName().isEmpty() && button ? button->text() : window->focusWidget()->accessibleName());
                if (window->focusWidget() == &page) { break; }
            }
            if (back) { std::reverse(names.begin(), names.end() - 1); }
            return names;
        };
        const auto check = [&](const QStringList& names, const QStringList& wanted)
        {
            qsizetype last = -1;
            for (const QString& name : wanted)
            {
                const qsizetype at = names.indexOf(name, last + 1);
                QVERIFY2(at > last, qPrintable(name + QStringLiteral(" in ") + names.join(QStringLiteral(" | "))));
                last = at;
            }
        };
        const QStringList bar { QStringLiteral("Back"), QStringLiteral("Home"), QStringLiteral("Dock mode"), QStringLiteral("Gmail: 7 unread"), QStringLiteral("Add an app") };
        const QStringList panel { QStringLiteral("Close the settings"), QStringLiteral("Edit"), QStringLiteral("Zoom in"), QStringLiteral("Put Slack to sleep"),
                                  QStringLiteral("Pop-up alerts, all apps"), QStringLiteral("Check now") };
        const QStringList end { QStringLiteral("page") };
        check(walk(false), bar + panel + end);
        check(walk(true), bar + panel + end);
        // Closed and opened again, with an app that came and one that moved in between.
        window->toggleSidebar();
        QVERIFY(atRest(window));
        settle();
        check(walk(false), bar + QStringList { QStringLiteral("Settings") } + end);
        window->toggleSidebar();
        shell.app.snapshot.services.prepend(preview::row(QStringLiteral("new"), QStringLiteral("Newcomer"), QStringLiteral("https://x.example/"), QStringLiteral("builtin:globe"), ServiceStatus::Idle));
        shell.app.draw();
        QVERIFY(atRest(window));
        check(walk(false), bar + panel + end);
        shell.app.snapshot.activeId = QStringLiteral("new");
        shell.app.draw();
        window->openFind();
        QVERIFY(atRest(window));
        const QStringList names = walk(false);
        check(names, { QStringLiteral("Home"), QStringLiteral("Newcomer"), QStringLiteral("Add an app"), QStringLiteral("Edit"), QStringLiteral("Check now"),
                       QStringLiteral("Find in Newcomer"), QStringLiteral("Close find bar"), QStringLiteral("page") });
        // Another look makes all of it anew but the page.
        wear(theme == QLatin1String("soft") ? QStringLiteral("type") : QStringLiteral("soft"));
        settle();
        QCOMPARE(walk(false).size(), names.size());
        check(walk(false), { QStringLiteral("Home"), QStringLiteral("Newcomer"), QStringLiteral("Edit"), QStringLiteral("Check now"), QStringLiteral("Find in Newcomer"), QStringLiteral("page") });
        window->showPage(nullptr);
    }

    /** Ctrl+, is the way of the keyboard out of a page: into the panel, and back when that is closed. The gear is the mouse's. */
    void aKeyOpensThePanelForTheKeyboard()
    {
        for (const int width : { 1280, 900 })
        {
            Shell shell(false, { width, 700 });
            MainWindow* window = shell.window.get();
            window->activateWindow();
            QVERIFY(QTest::qWaitForWindowActive(window));
            FakePage page;
            window->showPage(&page);
            QCOMPARE(window->focusWidget(), &page);
            window->toggleSidebar();                        // What the key does.
            QCOMPARE(window->findChild<PanelView*>()->focusedItem(), QStringLiteral("app.edit"));
            window->toggleSidebar();
            QCOMPARE(window->focusWidget(), &page);
            QVERIFY(atRest(window));
            settle();
            // Where the panel was scrolled to it still is, with the focus in what is in sight there.
            window->toggleSidebar();
            QVERIFY(atRest(window));
            page.setFocus();
            window->findChild<PanelView*>()->setScrollPosition(400);
            window->toggleSidebar();
            QVERIFY(atRest(window));
            settle();
            window->toggleSidebar();
            QVERIFY(atRest(window));
            QCOMPARE(window->findChild<PanelView*>()->scrollPosition(), 400);
            QVERIFY(!window->focusWidget()->visibleRegion().isEmpty());
            QVERIFY(window->findChild<PanelView*>()->isAncestorOf(window->focusWidget()));
            window->toggleSidebar();
            QVERIFY(atRest(window));
            settle();
            click(buttonNamed(window, QStringLiteral("Settings")));
            QVERIFY(window->isSidebarOpen());
            QCOMPARE(window->focusWidget(), &page);
            window->showPage(nullptr);
        }
    }

    void screenReadersSeeRolesAndNames()
    {
        Shell shell;
        const auto roleOf = [](QWidget* widget)
        {
            const QAccessibleInterface* face = QAccessible::queryAccessibleInterface(widget);
            return face ? face->role() : QAccessible::NoRole;
        };
        QCOMPARE(roleOf(tile(shell.window.get(), QStringLiteral("teams"))), QAccessible::Button);
        QCOMPARE(roleOf(buttonNamed(shell.window.get(), QStringLiteral("Reload"))), QAccessible::Button);
        QCOMPARE(roleOf(buttonNamed(shell.window.get(), QStringLiteral("Put idle apps to sleep"))), QAccessible::CheckBox);

        // A row says all it shows, also why an app cannot be put to sleep. Its command has a name of its own.
        const auto spoken = [&](const char* id) { return row(shell.window.get(), QString::fromLatin1(id))->findChild<QAbstractButton*>()->accessibleName(); };
        QCOMPARE(spoken("apps.discord"), QStringLiteral("Discord, 99+ unread, in a call or sharing, 341 MB"));
        QVERIFY(!buttonNamed(shell.window.get(), QStringLiteral("Put Discord to sleep")));
        QVERIFY(buttonNamed(shell.window.get(), QStringLiteral("Put Slack to sleep")));
    }

    /** By touch or by mouse they ask what lies at a point. The panel goes on below the title bar and below its own foot. */
    void screenReadersFindWhatLiesOnTop()
    {
        Shell shell(true, { 1280, 620 });
        MainWindow* window = shell.window.get();
        auto* panel = window->findChild<PanelView*>();
        panel->setScrollPosition(40);
        QTest::qWait(400);
        const auto at = [&](QPoint point) -> QObject*
        {
            const QAccessibleInterface* face = QAccessible::queryAccessibleInterface(window);
            while (const QAccessibleInterface* child = face->childAt(point.x(), point.y())) { face = child; }
            return face->object();
        };
        QList<QAbstractButton*> all = window->findChild<TitleBarView*>()->findChildren<QAbstractButton*>();
        QAbstractButton* const foot = buttonNamed(window, QStringLiteral("Go to the settings"));
        QVERIFY(foot);
        all.append(foot);
        int seen = 0;
        for (QAbstractButton* one : std::as_const(all))
        {
            if (!one->isVisible() || one->width() == 0) { continue; }
            ++seen;
            const QObject* found = at(one->mapToGlobal(one->rect().center()));
            QVERIFY2(found == one, qPrintable(one->accessibleName() + QStringLiteral(": ") + QString::fromLatin1(found->metaObject()->className())));
        }
        QVERIFY(seen > 5);
        // In a row of the panel its command lies on what fills the row, and a switch is found wherever it can be pressed.
        QStringList names;
        for (int position = 0; position <= panel->findChild<QScrollArea*>()->verticalScrollBar()->maximum(); position += 100)
        {
            panel->setScrollPosition(position);
            for (const QAbstractButton* one : panel->findChildren<QAbstractButton*>())
            {
                for (const QPoint point : { one->rect().center(), QPoint(one->width() / 4, one->height() / 2) })
                {
                    if (!one->isVisible() || window->childAt(one->mapTo(window, point)) != one) { continue; }
                    const QObject* found = at(one->mapToGlobal(point));
                    const QString name = one->accessibleName().isEmpty() ? one->text() : one->accessibleName();
                    QVERIFY2(found == one, qPrintable(name + QStringLiteral(": ") + QString::fromLatin1(found->metaObject()->className())));
                    names.append(name);
                }
            }
        }
        QVERIFY(names.contains(QStringLiteral("Put Slack to sleep")) && names.contains(QStringLiteral("Sign out of Gmail and clear its data")));
        QVERIFY(names.contains(QStringLiteral("Pop-up alerts, all apps")));
        // They go through the window from part to part as well, and each knows where it is.
        for (const QAccessibleInterface* face = QAccessible::queryAccessibleInterface(foot); face->object() != window; face = face->parent())
        {
            QVERIFY(face->parent());
            const int index = face->parent()->indexOfChild(face);
            QVERIFY2(index >= 0, face->object()->metaObject()->className());
            QCOMPARE(face->parent()->child(index)->object(), face->object());
        }
    }

    void draggingReorders()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        const auto drag = [&](const QString& id, const QPoint& by)
        {
            AppTile* button = tile(window, id);
            const QPoint start = button->rect().center();
            QTest::mousePress(button, Qt::LeftButton, {}, start);
            QTest::mouseMove(button, start + by / 2);
            QTest::mouseMove(button, start + by);
            QTest::mouseRelease(button, Qt::LeftButton, {}, start + by);
        };
        shell.app.calls.clear();
        drag(QStringLiteral("gmail"), QPoint(0, 120)); // past the middle of the second neighbour
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("reorder discord,slack,messenger,gmail,teams,app-1,app-2") });
        QCOMPARE(railOrder(window).join(u','), QStringLiteral("discord,slack,gmail,teams,app-1,app-2"));

        shell.app.calls.clear();
        drag(QStringLiteral("teams"), QPoint(300, -110)); // let go beside the rail
        drag(QStringLiteral("teams"), QPoint(0, 20));     // let go on its own place
        QCOMPARE(shell.app.calls, QStringList());         // neither a move nor a click

        // A question comes meanwhile, and the release goes nowhere. The next move is without a button.
        AppTile* gmail = tile(window, QStringLiteral("gmail"));
        QTest::mousePress(gmail, Qt::LeftButton, {}, QPoint(28, 28));
        QTest::mouseMove(gmail, QPoint(28, 100));
        QTest::mouseMove(gmail, QPoint(28, 150));
        {
            QDialog question(window);
            question.setModal(true);
            question.show();
            settle();
        }
        QTest::mouseRelease(gmail, Qt::LeftButton, {}, QPoint(28, 150));
        QCOMPARE(shell.app.calls, QStringList());

        // The app being dragged disappears under the mouse.
        AppTile* teams = tile(window, QStringLiteral("teams"));
        QTest::mousePress(teams, Qt::LeftButton, {}, QPoint(28, 28));
        QTest::mouseMove(teams, QPoint(28, 100));
        QTest::mouseMove(teams, QPoint(28, 120));
        shell.app.snapshot.services.removeIf([](const ServiceRow& row) { return row.service.id == QLatin1String("teams"); });
        shell.app.draw();
        settle();
        QVERIFY(!tile(window, QStringLiteral("teams")));
        QTest::mouseRelease(window, Qt::LeftButton);
        QCOMPARE(shell.app.calls, QStringList());
    }

    /** Dropped on an app or a folder after a rest, an app gets into one. Passed over, or dropped between two, it does what it always did. */
    void draggingMakesAFolder()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        const auto order = [&] { return railOrder(window).join(u','); };
        const auto folders = [&]
        {
            QStringList all;
            for (const Folder& folder : std::as_const(shell.app.snapshot.folders)) { all.append(folder.apps.join(u',')); }
            return all.join(u'|');
        };
        // `to`: where on the other tile, in parts of its height.
        const auto drag = [&](const QString& id, const QString& other, double to, bool rests)
        {
            QVERIFY(atRest(window));
            AppTile* const button = tile(window, id);
            AppTile* const target = tile(window, other);
            QVERIFY2(button && target, qPrintable(id + u' ' + other));
            const QPoint place = target->mapTo(window, QPoint(28, int(target->height() * to)));
            QTest::mousePress(button, Qt::LeftButton, {}, button->rect().center());
            QTest::mouseMove(button, button->mapFrom(window, place + QPoint(0, 8)));
            QTest::mouseMove(button, button->mapFrom(window, place));
            if (rests) { QTest::qWait(ServiceList::RestMs + 100); }
            shoot(window, QStringLiteral("folder-drag"));
            QTest::mouseRelease(button, Qt::LeftButton, {}, button->mapFrom(window, place));
        };
        const QString gmail = QStringLiteral("gmail"), discord = QStringLiteral("discord"), slack = QStringLiteral("slack"), teams = QStringLiteral("teams");
        const QString folder = QStringLiteral("folder:1");
        shell.app.calls.clear();

        drag(teams, slack, .4, false);                      // No rest: in the upper half it comes before that one.
        QCOMPARE(order(), QStringLiteral("gmail,discord,teams,slack,app-1,app-2"));
        QCOMPARE(folders(), QString());
        drag(slack, teams, .95, true);                      // Rested, but between the two.
        drag(teams, slack, 1.1, true);
        QCOMPARE(order(), QStringLiteral("gmail,discord,slack,teams,app-1,app-2"));
        QCOMPARE(folders(), QString());

        drag(teams, discord, .5, true);
        QCOMPARE(order(), QStringLiteral("gmail,folder:1,slack,app-1,app-2"));
        QCOMPARE(folders(), QStringLiteral("discord,teams"));
        AppTile* const head = tile(window, folder);
        QCOMPARE(head->accessibleName(), QStringLiteral("Discord, Teams, folder, closed, 2 apps, 99+ unread"));
        drag(slack, folder, .5, true);
        QCOMPARE(folders(), QStringLiteral("discord,teams,slack"));
        QCOMPARE(head->tile().unread, 131);
        QVERIFY(!head->tile().open && !head->tile().resting && !head->tile().trouble);

        // A click opens it, and the second one of a double click does not close it again.
        Hand hand(head);
        hand.click(1000);
        QCOMPARE(window->childAt(head->mapTo(window, head->rect().center())), head); // Its apps come out from under it.
        QCOMPARE(order(), QStringLiteral("gmail,folder:1,discord,teams,slack,app-1,app-2"));
        hand.click();
        QCOMPARE(order(), QStringLiteral("gmail,folder:1,discord,teams,slack,app-1,app-2"));
        QCOMPARE(head->accessibleName(), QStringLiteral("Discord, Teams, Slack, folder, open, 3 apps"));
        QCOMPARE(head->tile().unread, 0);                   // Its apps say it.
        shoot(window, QStringLiteral("folder-open"));

        drag(slack, teams, .1, true);                       // In the folder.
        QCOMPARE(folders(), QStringLiteral("discord,slack,teams"));
        drag(gmail, slack, .1, true);                       // Into it, at that place.
        QCOMPARE(folders(), QStringLiteral("discord,gmail,slack,teams"));
        drag(gmail, QStringLiteral("app-1"), .1, true);     // Out of it. Only the half of the tile tells that from its last place.
        QCOMPARE(folders(), QStringLiteral("discord,slack,teams"));
        QCOMPARE(order(), QStringLiteral("folder:1,discord,slack,teams,gmail,app-1,app-2"));
        drag(gmail, teams, .9, true);
        QCOMPARE(folders(), QStringLiteral("discord,slack,teams,gmail"));
        drag(folder, QStringLiteral("app-1"), .9, true);    // All of it, by its own tile.
        QCOMPARE(order(), QStringLiteral("app-1,folder:1,discord,slack,teams,gmail,app-2"));
        drag(folder, QStringLiteral("app-2"), .5, true);    // No folder gets into another, nor does it make one.
        drag(QStringLiteral("app-1"), folder, .1, true);    // Before it.
        QCOMPARE(folders(), QStringLiteral("discord,slack,teams,gmail"));

        // Closed, it stands for the open app. With a key as well, and the keyboard goes along.
        head->setFocus(Qt::TabFocusReason);
        tile(window, gmail)->setFocus(Qt::TabFocusReason);
        shell.app.setFolders({ { folder, QStringLiteral("Work"), false, shell.app.snapshot.folders.value(0).apps } }, {});
        QVERIFY(head->tile().open && window->focusWidget() == head);
        QCOMPARE(head->toolTip(), QStringLiteral("Work"));
        QTest::keyClick(head, Qt::Key_Return);
        QVERIFY(tile(window, gmail));
        QTest::keyClick(head, Qt::Key_Space);
        QVERIFY(!tile(window, gmail));

        // One app alone is no folder.
        shell.app.setFolders({ { folder, {}, true, { slack, teams } } }, {});
        drag(teams, QStringLiteral("app-1"), .1, false);
        QCOMPARE(folders(), QString());
        shell.app.setFolders({ { folder, {}, true, { slack, gmail, QStringLiteral("app-2") } } }, {});
        QCOMPARE(order(), QStringLiteral("teams,app-1,discord,folder:1,slack,gmail,app-2"));
        drag(QStringLiteral("app-2"), QStringLiteral("app-2"), 1.3, false); // Out at the end of the list, where nothing follows.
        QCOMPARE(folders(), QStringLiteral("slack,gmail"));
        QCOMPARE(order(), QStringLiteral("teams,app-1,discord,folder:1,slack,gmail,app-2"));
    }

    /** Between the apps, with the same hand. But it is never the open one, and it asks for nothing but its program. */
    void aProgramInTheRail()
    {
        Shell shell(true);
        shell.app.snapshot.programs = { { QStringLiteral("wechat"), 1 } };
        shell.app.draw();
        settle();
        MainWindow* window = shell.window.get();
        const QString id = QStringLiteral("program:wechat");
        QCOMPARE(railOrder(window).join(u','), QStringLiteral("gmail,program:wechat,discord,slack,teams,app-1,app-2"));
        AppTile* wechat = tile(window, id);
        QCOMPARE(wechat->accessibleName(), QStringLiteral("WeChat: opens its own window"));
        shoot(window, QStringLiteral("program"));

        shell.app.calls.clear();
        QTest::mouseClick(wechat, Qt::LeftButton);
        wechat->setFocus();
        QTest::keyClick(wechat, Qt::Key_Return);
        QCOMPARE(shell.app.calls, QStringList({ QStringLiteral("open program:wechat"), QStringLiteral("open program:wechat") }));
        QCOMPARE(shell.app.snapshot.activeId, QStringLiteral("gmail"));

        shell.app.calls.clear();
        QTest::keyClick(wechat, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(railOrder(window).first(3).join(u','), QStringLiteral("program:wechat,gmail,discord"));
        QTest::keyClick(wechat, Qt::Key_Down, Qt::AltModifier);
        QTest::keyClick(wechat, Qt::Key_Down, Qt::AltModifier);
        settle();
        QCOMPARE(railOrder(window).first(3).join(u','), QStringLiteral("gmail,discord,program:wechat"));
        QCOMPARE(shell.app.calls.size(), 3);
        QCOMPARE(shell.app.snapshot.programs, (QList<ProgramEntry> { { QStringLiteral("wechat"), 2 } }));

        // From the panel: its row opens it, and its command takes it away.
        PanelRow* entry = row(window, QStringLiteral("apps.program:wechat"));
        QVERIFY(entry && entry->command());
        shell.app.calls.clear();
        QTRY_VERIFY((click(entry->findChild<QAbstractButton*>()), !shell.app.calls.isEmpty())); // Rows that have just come wait a moment.
        QCOMPARE(shell.app.calls.first(), QStringLiteral("open program:wechat"));
        click(entry->command());
        QCOMPARE(shell.app.calls.last(), QStringLiteral("drop program:wechat"));
        settle();
        QVERIFY(!tile(window, id));
        QCOMPARE(railOrder(window).size(), 6);
    }

    void railMenu()
    {
        Shell shell;
        shell.app.snapshot.services[5].hasRememberedPermissions = true;
        shell.app.draw();
        MainWindow* window = shell.window.get();
        const auto open = [&](const char* id)
        {
            AppTile* button = tile(window, QString::fromLatin1(id));
            QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(20, 20), button->mapToGlobal(QPoint(20, 20)));
            QApplication::sendEvent(button, &event);
            return qobject_cast<QMenu*>(QApplication::activePopupWidget());
        };
        const auto labels = [](const QMenu* menu)
        {
            QStringList result;
            for (const QAction* action : menu->actions()) { if (!action->isSeparator()) { result.append(action->text()); } }
            return result.join(u'|');
        };
        const auto item = [](const QMenu* menu, const QString& label)
        {
            for (QAction* action : menu->actions()) { if (action->text() == label) { return action; } }
            return static_cast<QAction*>(nullptr);
        };

        QMenu* menu = open("gmail");
        QVERIFY(menu);
        QCOMPARE(labels(menu), QStringLiteral("Reload|Sleep|Check every 5 min|Stay awake for alerts|Pop-up alerts|Edit…|Open in browser|Put into a folder|Hide"));
        QVERIFY(item(menu, QStringLiteral("Reload"))->isEnabled());
        QVERIFY(!item(menu, QStringLiteral("Sleep"))->isEnabled()); // the selected app never sleeps
        QVERIFY(item(menu, QStringLiteral("Pop-up alerts"))->isChecked());
        shoot(menu, QStringLiteral("menu"));
        menu->close();
        settle();
        QVERIFY(window->findChildren<QMenu*>().isEmpty()); // freed when closed

        menu = open("slack");
        shell.app.calls.clear();
        item(menu, QStringLiteral("Sleep"))->trigger();
        item(menu, QStringLiteral("Stay awake for alerts"))->trigger();
        item(menu, QStringLiteral("Pop-up alerts"))->trigger();
        item(menu, QStringLiteral("Open in browser"))->trigger();
        QCOMPARE(shell.app.calls.join(u'|'), QStringLiteral("sleep slack|unused slack awake|notifications slack 0 1|browser slack"));
        menu->close();

        menu = open("slack");
        shell.app.calls.clear();
        item(menu, QStringLiteral("Hide"))->trigger(); // One step: the application may ask first.
        QCOMPARE(shell.app.calls.join(u'|'), QStringLiteral("enable slack 0"));
        menu->close();

        menu = open("app-1");
        QCOMPARE(labels(menu), QStringLiteral("Reload|Sleep|Stay awake for alerts|Pop-up alerts|Edit…|Open in browser|Reset site permissions|Put into a folder|Remove…"));
        QVERIFY(item(menu, QStringLiteral("Sleep"))->isEnabled()); // its page failed, but still holds memory
        // The menu beside it makes a folder, and that one has a menu of its own.
        shell.app.calls.clear();
        item(item(menu, QStringLiteral("Put into a folder"))->menu(), QStringLiteral("Teams"))->trigger();
        QCOMPARE(shell.app.calls, QStringList(QStringLiteral("folders +(teams,app-1)")));
        menu->close();
        settle();
        menu = open("folder:1");
        QCOMPARE(labels(menu), QStringLiteral("Rename…|Dissolve folder"));
        item(menu, QStringLiteral("Rename…"))->trigger();
        auto* const box = window->findChild<TextBox*>();
        QVERIFY(box);
        box->findChild<QLineEdit*>()->setText(QStringLiteral("Work"));
        box->buttons().last()->click();
        QCOMPARE(shell.app.calls.last(), QStringLiteral("folders +Work(teams,app-1)"));
        item(menu, QStringLiteral("Dissolve folder"))->trigger();
        QCOMPARE(shell.app.calls.last(), QStringLiteral("folders "));
        QVERIFY(tile(window, QStringLiteral("teams")) && tile(window, QStringLiteral("app-1")));
        menu->close();
        settle();

        // The window goes while its menu is open.
        QPointer<QMenu> orphan = open("discord");
        QVERIFY(orphan);
        shell.app.hosts.clear();
        shell.window.reset();
        QVERIFY(!orphan);
    }

    void pageIsBorrowed()
    {
        auto page = std::make_unique<FakePage>();
        QPointer<QWidget> guard = page.get();
        Shell shell;
        shell.window->showPage(page.get());
        QVERIFY(page->isVisible());
        QCOMPARE(page->size(), page->parentWidget()->size());
        shell.window->resize(1100, 700);
        settle();
        QCOMPARE(page->size(), page->parentWidget()->size());

        shell.window->showPlaceholder({ .title = QStringLiteral("Gmail didn't load"), .offer = PagePlaceholder::Offer::Retry, .error = QStringLiteral("<b>net::ERR</b>") });
        QVERIFY(!page->isVisible());
        shell.app.calls.clear();
        click(buttonNamed(shell.window.get(), QStringLiteral("Try again now")));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("reload 0") });
        shoot(shell.window.get(), QStringLiteral("placeholder"));
        shell.window->showPage(page.get());
        QVERIFY(page->isVisible());
        settle();
        QVERIFY(!buttonNamed(shell.window.get(), QStringLiteral("Try again now")));

        shell.window->showPage(nullptr);
        QVERIFY(guard);
        QVERIFY(!page->isVisible());
        QVERIFY(page->parentWidget());                      // The engine gets rid of its last picture first.
        QVERIFY(!page->parentWidget()->isVisible());        // By this isInFront() knows that no box of it may open here now.
        QTRY_VERIFY_WITH_TIMEOUT(!page->parentWidget(), 1500);
        shell.window->showPlaceholder({ .title = QStringLiteral("Loading") }, page.get());
        QVERIFY(!page->isVisible() && page->parentWidget()->isVisible()); // Behind words, but it is the open app.
        shell.window->showPage(nullptr);

        // The host dies with the page still in it, and with another that has just left.
        FakePage other;
        shell.window->showPage(&other);
        shell.window->showPage(page.get());
        shell.app.hosts.clear();
        shell.window.reset();
        QVERIFY(guard);
        QVERIFY(!page->parentWidget() && !other.parentWidget());

        // Another window has taken the page: the first host must leave it there.
        Application app;
        std::unique_ptr<MainWindow> first(MainWindow::create(app));
        std::unique_ptr<MainWindow> second(MainWindow::create(app));
        first->showPage(page.get());
        second->showPage(page.get());
        first->showPage(nullptr);
        QCOMPARE(page->window(), second.get());
        first.reset();
        QCOMPARE(page->window(), second.get());

        // On its way out it can come back, or go to another window at once, and stays there.
        first.reset(MainWindow::create(app));
        first->show();
        second->show();
        first->showPage(&other);
        for (int i = 0; i < 3; ++i)
        {
            second->showPage(nullptr);
            second->showPage(page.get());
        }
        second->showPage(nullptr);
        first->showPage(page.get());
        second->showPage(&other);
        QTest::qWait(1000);
        QCOMPARE(page->window(), first.get());
        QCOMPARE(other.window(), second.get());
        QVERIFY(page->isVisibleTo(first.get()) && other.isVisibleTo(second.get()));
        second->showPage(page.get());
        QVERIFY(other.isHidden());

        // The page dies first, as after a crash.
        page.reset();
        settle();
        static_cast<PageHost&>(*second).render(app.snapshot);
        second.reset();
    }

    void focusStaysWithThePage()
    {
        Shell shell(false);
        MainWindow* window = shell.window.get();
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(!qobject_cast<QAbstractButton*>(window->focusWidget())); // no button starts out focused
        FakePage page;
        window->showPage(&page);
        QCOMPARE(window->focusWidget(), &page);
        click(tile(window, QStringLiteral("slack"))); // the mouse never takes the keyboard away from the page
        QCOMPARE(window->focusWidget(), &page);
        window->showPlaceholder({ .title = QStringLiteral("Opening Slack"), .busy = true });
        QVERIFY(!qobject_cast<QAbstractButton*>(window->focusWidget()));
        window->showPage(&page);
        QCOMPARE(window->focusWidget(), &page);
        window->openFind();
        QTest::keyClick(window->focusWidget(), Qt::Key_Escape);
        settle();
        QCOMPARE(window->focusWidget(), &page);

        AppTile* gmail = tile(window, QStringLiteral("gmail"));
        gmail->setFocus(Qt::TabFocusReason);
        window->showPlaceholder({ .title = QStringLiteral("Opening Slack"), .busy = true });
        window->showPage(&page);
        QCOMPARE(window->focusWidget(), gmail); // nor does a page take it from someone using the rail
        window->showPage(nullptr);
    }

    void nothingIsCutOff()
    {
        Shell shell;
        const QScrollArea* scroll = shell.window->findChild<PanelView*>()->findChild<QScrollArea*>();
        QVERIFY2(scroll->widget()->width() <= scroll->viewport()->width(),
                 qPrintable(QStringLiteral("%1 > %2").arg(scroll->widget()->width()).arg(scroll->viewport()->width())));
        for (const auto* button : shell.window->findChildren<QPushButton*>())
        {
            if (button->isVisible()) { QVERIFY2(button->width() >= button->minimumSizeHint().width(), qPrintable(button->accessibleName() + button->text())); }
        }
        for (const PanelRow* one : shell.window->findChildren<PanelRow*>())
        {
            QVERIFY2(!one->isVisible() || one->height() >= one->heightForWidth(one->width()), qPrintable(one->item().id));
        }
    }

    void railShowsThatThereIsMore()
    {
        Shell shell(false);
        settle();
        const auto centre = [&]
        {
            const AppTile* button = tile(shell.window.get(), QStringLiteral("gmail"));
            return button->mapTo(shell.window.get(), button->rect().center()).x();
        };
        const auto arrow = [&](const char* name) -> QWidget*
        {
            for (QWidget* widget : shell.window->findChildren<QWidget*>())
            {
                if (widget->isVisible() && widget->accessibleName().startsWith(QLatin1String(name))) { return widget; }
            }
            return nullptr;
        };
        const int before = centre();
        QVERIFY(!arrow("More apps"));
        shell.app.snapshot.services[6].badge = 5; // The last one.
        for (int index = 0; index < 8; ++index)
        {
            shell.app.snapshot.services.append(preview::row(QStringLiteral("x%1").arg(index), QStringLiteral("Extra"), QStringLiteral("https://x.example/"),
                                                            QStringLiteral("builtin:globe"), ServiceStatus::Idle));
        }
        shell.app.draw();
        shell.window->resize(800, 560);
        settle();
        QVERIFY(arrow("More apps: 5 unread") || arrow("More apps"));
        shoot(shell.window.get(), QStringLiteral("rail-more"));
        QCOMPARE(centre(), before);
        // Keyboard users see where they are.
        tile(shell.window.get(), QStringLiteral("gmail"))->setFocus(Qt::TabFocusReason);
        QTest::keyClick(shell.window->focusWidget(), Qt::Key_End);
        const AppTile* last = tile(shell.window.get(), QStringLiteral("x7"));
        QTRY_COMPARE(last->visibleRegion().boundingRect().size(), last->size());
    }

    /** An arrow of the rail goes on by what was in sight, and no app is left half behind it. */
    void anArrowTurnsToWholeRows()
    {
        Shell shell(false, { 1000, 560 });
        MainWindow* window = shell.window.get();
        shell.app.snapshot.services[0].badge = 7;           // The first one, soon out of sight.
        for (int index = 0; index < 14; ++index)
        {
            shell.app.snapshot.services.append(preview::row(QStringLiteral("x%1").arg(index), QStringLiteral("Extra"), QStringLiteral("https://x.example/"),
                                                            QStringLiteral("builtin:globe"), ServiceStatus::Idle));
        }
        shell.app.draw();
        settle();
        const auto arrows = [&]
        {
            QList<QAbstractButton*> found;
            for (QAbstractButton* button : window->findChildren<QAbstractButton*>()) { if (button->isVisible() && button->accessibleName().startsWith(QStringLiteral("More apps"))) { found.append(button); } }
            std::ranges::sort(found, {}, [&](const QAbstractButton* button) { return button->mapTo(window, QPoint()).y(); });
            return found;
        };
        auto* rail = window->findChild<RailView*>();
        QCOMPARE(arrows().size(), 1);                       // There is nothing above.
        int before = rail->scrollPosition();
        for (int turns = 0; turns < 10 && arrows().size() + (turns == 0) == 2; ++turns)
        {
            click(arrows().constLast());
            QVERIFY(rail->scrollPosition() < before + ServiceList::pitch()); // On its way, not there at once.
            QVERIFY(atRest(window));
            QVERIFY(rail->scrollPosition() > before);
            before = rail->scrollPosition();
            if (arrows().size() == 2) { QCOMPARE(before % ServiceList::pitch(), 0); }
        }
        QCOMPARE(arrows().size(), 1);                       // The end: nothing below.
        QCOMPARE(arrows().constFirst()->accessibleName().contains(QStringLiteral("unread")), true); // Of the apps above.
        click(arrows().constFirst());
        QVERIFY(atRest(window));
        QVERIFY(rail->scrollPosition() < before);
    }

    /** Whoever clicks an arrow once too often does not open the app that lies below it. */
    void anArrowWaitsForThePointer()
    {
        Shell shell(false, { 1000, 560 });
        MainWindow* window = shell.window.get();
        for (int index = 0; index < 6; ++index)
        {
            shell.app.snapshot.services.append(preview::row(QStringLiteral("x%1").arg(index), QStringLiteral("Extra"), QStringLiteral("https://x.example/"),
                                                            QStringLiteral("builtin:globe"), ServiceStatus::Idle));
        }
        shell.app.draw();
        settle();
        auto* rail = window->findChild<RailView*>();
        const auto bar = [&] { return rail->findChild<QScrollArea*>()->verticalScrollBar(); };
        const QPoint at(rail->width() / 2, rail->findChild<QScrollArea*>()->mapTo(rail, QPoint(0, rail->findChild<QScrollArea*>()->height() - 10)).y());
        const auto press = [&]
        {
            QWidget* hit = rail->childAt(at);
            QVERIFY(hit);
            QTest::mouseMove(window->windowHandle(), rail->mapTo(window, at));
            QTest::mouseClick(window->windowHandle(), Qt::LeftButton, {}, rail->mapTo(window, at));
        };
        QTest::mouseMove(window->windowHandle(), rail->mapTo(window, at) + QPoint(300, 0));
        for (int turns = 0; turns < 5; ++turns)
        {
            press();
            QVERIFY(atRest(window));
        }
        QCOMPARE(bar()->value(), bar()->maximum());
        QCOMPARE(shell.app.calls, QStringList());
        // The pointer has gone away and come back: now it means the app.
        QTest::mouseMove(window->windowHandle(), rail->mapTo(window, at) + QPoint(300, 0));
        settle();
        press();
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("select x5") });
    }

    /** Opened with a key, from the panel or by being added: the rail shows which app is open. */
    void theRailShowsTheOpenApp()
    {
        HubSnapshot many = preview::sample();
        for (int index = 0; index < 14; ++index)
        {
            many.services.append(preview::row(QStringLiteral("x%1").arg(index), QStringLiteral("Extra"), QStringLiteral("https://x.example/"), QStringLiteral("builtin:globe"), ServiceStatus::Idle));
        }
        many.activeId = QStringLiteral("x9");
        Shell shell(false, { 1000, 560 }, many);
        MainWindow* window = shell.window.get();
        auto* rail = window->findChild<RailView*>();
        const auto inSight = [&](const char* id)
        {
            const AppTile* one = tile(window, QString::fromLatin1(id));
            return one->visibleRegion().boundingRect().size() == one->size();
        };
        const auto open = [&](const char* id)
        {
            shell.app.snapshot.activeId = QString::fromLatin1(id);
            shell.app.draw();
        };
        settle();
        QTRY_VERIFY(inSight("x9"));                         // From the start.
        open("gmail");
        QTRY_VERIFY(inSight("gmail"));
        open("x13");
        QTRY_VERIFY(inSight("x13"));
        // What the user has scrolled to stays, however often something else changes.
        rail->setScrollPosition(0);
        shell.app.snapshot.services[2].badge = 9;
        shell.app.draw();
        settle();
        QCOMPARE(rail->scrollPosition(), 0);
        // A new app is added and opened at once.
        shell.app.snapshot.services.append(preview::row(QStringLiteral("last"), QStringLiteral("Last"), QStringLiteral("https://x.example/"), QStringLiteral("builtin:globe"), ServiceStatus::Loading));
        open("last");
        QTRY_VERIFY(inSight("last"));
        // The button of another program never belongs to the open app. It comes at the end as well, and is shown once.
        rail->setScrollPosition(0);
        shell.app.addProgram(QStringLiteral("program:wechat"));
        shell.app.draw();
        QTRY_VERIFY(inSight("program:wechat"));
        rail->setScrollPosition(0);
        shell.app.snapshot.services[2].badge = 10;
        shell.app.draw();
        settle();
        QCOMPARE(rail->scrollPosition(), 0);
    }

    /** The mark of an app that loads moves for somebody who can see it. */
    void nothingMovesInAMinimisedWindow()
    {
        Shell shell(false);
        MainWindow* window = shell.window.get();
        QTRY_COMPARE(signsUnderWay(*window), 1);            // The calendar in the sample is loading.
        window->showMinimized();
        QTRY_VERIFY(window->isMinimized());
        QTRY_COMPARE(signsUnderWay(*window), 0);
        window->showNormal();
        window->activateWindow();
        QTRY_COMPARE(signsUnderWay(*window), 1);
    }

    /** Nor while another program is in use, nor for ever. */
    void signsOfLoadingRest()
    {
        const auto restore = qScopeGuard([before = Beat::longestMs] { Beat::longestMs = before; });
        Shell shell(false);
        MainWindow* window = shell.window.get();
        window->showPlaceholder({ .title = QStringLiteral("Opening Gmail"), .busy = true });
        QTRY_COMPARE(signsUnderWay(*window), 2);
        const auto goElsewhere = []
        {
            {
                QWindow stranger;
                stranger.show();
                stranger.requestActivate();
                QTRY_COMPARE(QGuiApplication::focusWindow(), &stranger);
            }
            QTRY_VERIFY(!QGuiApplication::focusWindow());
            emit qGuiApp->focusWindowChanged(nullptr);
        };
        goElsewhere();
        QCOMPARE(signsUnderWay(*window), 0);
        QVERIFY(atRest(window));
        const QImage still = window->grab().toImage();
        QTest::qWait(250);
        QCOMPARE(window->grab().toImage(), still);

        Beat::longestMs = 400;
        window->activateWindow();
        QTRY_COMPARE(signsUnderWay(*window), 2);
        QTRY_COMPARE_WITH_TIMEOUT(signsUnderWay(*window), 0, 2000);
        shell.app.draw();                                   // Whatever else changes, they rest,
        QCOMPARE(signsUnderWay(*window), 0);
        shell.app.snapshot.services.first().state.status = ServiceStatus::Loading;
        shell.app.draw();                                   // until one more app loads.
        QCOMPARE(signsUnderWay(*window), 1);
        QTRY_COMPARE_WITH_TIMEOUT(signsUnderWay(*window), 0, 2000);
        goElsewhere();
        window->activateWindow();                           // Somebody else may be looking now.
        QTRY_COMPARE(signsUnderWay(*window), 2);
    }

    /** Apps that change places and the plate of the open one travel, and then stand on whole rows. */
    void theRailMoves()
    {
        Shell shell(false);
        MainWindow* window = shell.window.get();
        QVERIFY(atRest(window));
        AppTile* gmail = tile(window, QStringLiteral("gmail"));
        QCOMPARE(gmail->y(), 0);
        // Beside the icon, where there is nothing but the plate.
        const QPoint first = gmail->mapTo(window, QPoint(9, gmail->height() / 2));
        const auto plateAt = [&](int row) { return window->grab().toImage().pixelColor(first + QPoint(0, row * ServiceList::pitch())) != theme::colours().frame; };
        QVERIFY(plateAt(0) && !plateAt(1));
        shell.app.snapshot.services.move(0, 3);            // One of them is hidden: two places in the rail.
        shell.app.draw();
        QVERIFY(gmail->y() < ServiceList::pitch());
        QVERIFY(atRest(window));
        QCOMPARE(gmail->y(), 2 * ServiceList::pitch());
        QVERIFY(plateAt(2) && !plateAt(0));
        shell.app.snapshot.activeId.clear();                // No app is open: no plate.
        shell.app.draw();
        QVERIFY(atRest(window));
        QVERIFY(!plateAt(2));
        shell.app.snapshot.activeId = QStringLiteral("gmail");
        shell.app.draw();
        QVERIFY(atRest(window));
        QVERIFY(plateAt(2));
    }

    /** "Opening Gmail" fades over the page that has come, takes no click from it, and is gone. */
    void wordsGoOverThePage()
    {
        Shell shell(false);
        MainWindow* window = shell.window.get();
        FakePage page;
        window->showPlaceholder({ .title = QStringLiteral("Opening Gmail"), .busy = true }, &page);
        QVERIFY(page.isHidden());
        QVERIFY(page.parentWidget() && page.size() == page.parentWidget()->size()); // Laid out once, before it is seen.
        const auto covers = [&]
        {
            int count = 0;
            for (const QWidget* widget : page.parentWidget()->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) { count += widget != &page && widget->isVisible(); }
            return count;
        };
        window->showPage(&page);
        settle();
        QVERIFY(page.isVisible());
        QCOMPARE(covers(), 1);
        QCOMPARE(window->childAt(page.mapTo(window, page.rect().center())), &page);
        QTRY_COMPARE_WITH_TIMEOUT(covers(), 0, 1000);

        // A page with a native window can't be covered, and with reduced motion nothing fades.
        window->showPlaceholder({ .title = QStringLiteral("Waking Gmail"), .busy = true }, &page);
        page.setAttribute(Qt::WA_NativeWindow);
        window->showPage(&page);
        settle();
        QCOMPARE(covers(), 0);
        window->showPage(nullptr);
        QVERIFY(page.isHidden() && !page.parentWidget());
    }

    void emptyStatesInvite()
    {
        Shell shell(false);
        shell.app.snapshot.services.clear();
        shell.app.snapshot.activeId.clear();
        shell.app.draw();
        QAbstractButton* add = buttonNamed(shell.window.get(), QStringLiteral("Add an app"));
        QVERIFY(add);
        shoot(shell.window.get(), QStringLiteral("welcome"));
        click(add);
        QVERIFY(shell.window->findChild<ServiceDialog*>());
        QVERIFY(!buttonNamed(shell.window.get(), QStringLiteral("Back"))); // nothing to navigate
    }

    void busyMarkStopsWithThePlaceholder()
    {
        Shell shell(false);
        shell.window->showPlaceholder({ .title = QStringLiteral("Opening Gmail"), .busy = true });
        QVERIFY(shell.window->findChild<PageStateView*>());
        FakePage page;
        shell.window->showPage(&page);
        settle();
        QVERIFY(!shell.window->findChild<PageStateView*>());
        shell.window->showPage(nullptr);
    }

    void untrustedTextStaysText()
    {
        Shell shell;
        const QString hostile = QStringLiteral("<a href='file:///etc'>x</a>&\nline");
        shell.app.snapshot.services[0].service.name = hostile;
        shell.app.snapshot.update.message = hostile;
        shell.app.snapshot.dockSupported = false;
        shell.app.snapshot.dockUnavailableReason = hostile;
        shell.app.draw();
        shell.window->showPlaceholder({ .title = hostile, .body = hostile, .offer = PagePlaceholder::Offer::Retry, .error = hostile, .address = hostile,
                                         .service = shell.app.snapshot.services[0].service });
        shell.window->showStatus(hostile, Tone::Error);
        shell.window->editService(QStringLiteral("gmail"));
        settle();
        // Our own labels paint plain text and know nothing else. A QLabel that is left would have to say so.
        for (const QLabel* label : shell.window->findChildren<QLabel*>()) { QCOMPARE(label->textFormat(), Qt::PlainText); }
        QVERIFY(shell.window->findChildren<Label*>().size() > 10);
        for (const QWidget* widget : shell.window->findChildren<QWidget*>())
        {
            QVERIFY2(!widget->toolTip().contains(QStringLiteral("<a")), qPrintable(widget->toolTip()));
            QVERIFY2(!widget->accessibleName().contains(u'\n'), qPrintable(widget->accessibleName()));
        }
        QCOMPARE(row(shell.window.get(), QStringLiteral("app.header"))->item().text, QStringLiteral("<a href='file:///etc'>x</a>& line"));
        shell.window->findChild<ServiceDialog*>()->close();
    }

    void statusMessages()
    {
        Shell shell(false);
        auto* messages = shell.window->findChild<Messages*>();
        shell.window->showStatus(QStringLiteral("Saved Gmail."), Tone::Info);
        QCOMPARE(messages->text(), QStringLiteral("Saved Gmail."));
        shell.window->showStatus(QStringLiteral("Couldn't reload"), Tone::Error);
        shell.window->showStatus(QStringLiteral("Restored Teams."), Tone::Info);
        QCOMPARE(messages->text(), QStringLiteral("Couldn't reload")); // errors win
        shoot(shell.window.get(), QStringLiteral("status-error"));
        click(buttonNamed(shell.window.get(), QStringLiteral("Dismiss message")));
        QCOMPARE(messages->text(), QStringLiteral("Restored Teams."));
        for (int index = 0; index < 50; ++index) { shell.window->showStatus(QString::number(index), Tone::Error); }
        for (int index = 0; index < 4; ++index) { click(buttonNamed(shell.window.get(), QStringLiteral("Dismiss message"))); }
        QCOMPARE(messages->text(), QString()); // only the last four were kept
        shell.window->showStatus(QStringLiteral("Bye"), Tone::Info);
        QTRY_VERIFY_WITH_TIMEOUT(messages->text().isEmpty(), 6000);
        QVERIFY(atRest(shell.window.get()));                // It has faded out.
        QVERIFY(!buttonNamed(shell.window.get(), QStringLiteral("Dismiss message")));

        // What was said about something is over once there is something newer to say about it, an error too. Others stay.
        shell.window->showStatus(QStringLiteral("Couldn't reload"), Tone::Error);
        shell.window->showStatus(QStringLiteral("WeChat could not be started."), Tone::Error, {}, QStringLiteral("wechat"));
        QCOMPARE(messages->text(), QStringLiteral("WeChat could not be started."));
        shell.window->showStatus(QStringLiteral("Opening WeChat"), Tone::Info, {}, QStringLiteral("wechat"));
        QCOMPARE(messages->text(), QStringLiteral("Couldn't reload"));
        messages->dismiss();
        QCOMPARE(messages->text(), QStringLiteral("Opening WeChat"));
        messages->dismiss();
        QCOMPARE(messages->text(), QString());

        // One that offers something: the button acts once, and the message goes with it.
        int opened = 0;
        const QString offer = QStringLiteral("Gmail tried to open a-rather-long-name-of-a-site.example.org without a click.");
        shell.window->showStatus(offer, Tone::Info, { QStringLiteral("Open"), [&]() { ++opened; shell.window->showStatus(QStringLiteral("Next"), Tone::Info); } });
        settle();
        shoot(shell.window.get(), QStringLiteral("status-offer"));
        auto* open = buttonNamed(shell.window.get(), QStringLiteral("Open"));
        QVERIFY(open && open->isVisible());
        QVERIFY(shell.window->rect().contains(QRect(open->mapTo(shell.window.get(), QPoint()), open->size())));
        QVERIFY(!open->geometry().intersects(buttonNamed(shell.window.get(), QStringLiteral("Dismiss message"))->geometry()));
        click(open);
        QCOMPARE(opened, 1);
        QCOMPARE(messages->text(), QStringLiteral("Next"));
        QVERIFY(!open->isVisible());
    }

    void findInPage()
    {
        Shell shell(false);
        FakePage page;
        shell.window->showPage(&page);
        shell.app.calls.clear();
        click(buttonNamed(shell.window.get(), QStringLiteral("Find in page")));
        QPointer<FindBarView> bar = shell.window->findChild<FindBarView*>();
        QVERIFY(bar);
        auto* input = bar->findChild<QLineEdit*>();
        QTest::keyClicks(input, QStringLiteral("abc"));
        QCOMPARE(shell.app.calls, QStringList()); // waits for a pause in typing
        QTRY_COMPARE(shell.app.calls, QStringList { QStringLiteral("find 'abc' 1") });
        shell.window->setFindResult(2, 9);
        const auto shows = [&](const QString& text)
        {
            return std::ranges::any_of(bar->findChildren<Label*>(), [&](const Label* label) { return label->text() == text; });
        };
        QVERIFY(shows(QStringLiteral("2 of 9")));
        shoot(shell.window.get(), QStringLiteral("find"));
        QTest::keyClick(input, Qt::Key_Return);
        QTest::keyClick(input, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(shell.app.calls.join(u'|'), QStringLiteral("find 'abc' 1|find 'abc' 1|find 'abc' 0"));
        const auto steps = [&] { return buttonNamed(bar, QStringLiteral("Next match"))->isEnabled() && buttonNamed(bar, QStringLiteral("Previous match"))->isEnabled(); };
        QVERIFY(steps());
        shell.window->setFindResult(0, 4);                  // The engine stands at none of them.
        QVERIFY(shows(QStringLiteral("4 matches")) && steps());
        shell.window->setFindResult(0, 0);
        QVERIFY(shows(QStringLiteral("No matches")));
        QVERIFY(!steps());                                  // Nowhere to go.
        QTest::keyClick(input, Qt::Key_Backspace);
        QVERIFY(steps());                                   // Another word: it may be there.

        shell.app.calls.clear();
        QTest::keyClick(input, Qt::Key_Escape);
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("find '' 1") }); // clears the highlight
        QTRY_VERIFY((settle(), !bar));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("find '' 1") }); // Nor does the word typed last come after it.

        // Another app: the bar closes without searching in the new page.
        shell.window->openFind();
        bar = shell.window->findChild<FindBarView*>();
        QTest::keyClicks(bar->findChild<QLineEdit*>(), QStringLiteral("x"));
        shell.app.snapshot.activeId = QStringLiteral("slack");
        shell.app.calls.clear();
        shell.app.draw();
        QTest::qWait(250);
        QVERIFY(!bar);
        QCOMPARE(shell.app.calls, QStringList());
        shell.window->showPage(nullptr);
    }

    void closingIsAQuestion()
    {
        Shell shell(false);
        QSignalSpy closes(shell.window.get(), &MainWindow::closeRequested);
        QVERIFY(!shell.window->close());
        QCOMPARE(closes.size(), 1);
        QVERIFY(shell.window->isVisible());
    }

    void aButtonMayDestroyItsWindow()
    {
        Shell shell;
        shell.app.onCall = [&](const QString& call)
        {
            if (call != QLatin1String("dock")) { return; }
            shell.app.hosts.clear();
            shell.window.release()->deleteLater();
        };
        click(buttonNamed(shell.window.get(), QStringLiteral("Dock mode")));
        settle();
        QVERIFY(!shell.window);
    }

    static bool systemHasRoomForItsBar([[maybe_unused]] const QWidget* window)
    {
#ifdef Q_OS_WIN
        // Qt's own idea of the frame does not tell: Windows asks the window how much of it is the program's.
        const HWND handle = reinterpret_cast<HWND>(window->winId());
        RECT outer;
        RECT inner;
        return !GetWindowRect(handle, &outer) || !GetClientRect(handle, &inner) || inner.bottom < outer.bottom - outer.top - 10;
#else
        return true;
#endif
    }

    /** What must not change with the title bar: the page's place on Linux, where the frame lies around it, and the whole window on Windows. */
    static QSize lastingSize(const QWidget* window)
    {
#ifdef Q_OS_WIN
        RECT outer;
        if (GetWindowRect(reinterpret_cast<HWND>(window->winId()), &outer)) { return { int(outer.right - outer.left), int(outer.bottom - outer.top) }; }
#endif
        return window->size();
    }

    void theWindowDrawsItsOwnTitleBar()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        auto* bar = window->findChild<TitleBarView*>();
        QVERIFY(window->windowFlags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(MainWindow::drawsOwnTitleBar(shell.app.snapshot.settings));
        QVERIFY(!bar->maximizeButton().isEmpty());
        QVERIFY(bar->rect().contains(bar->maximizeButton()));
        QVERIFY(!bar->isHandle(bar->maximizeButton().center()));
        QVERIFY(bar->isHandle(QPoint(bar->width() / 2, bar->height() / 2)));

        QTest::mouseDClick(window->windowHandle(), Qt::LeftButton, {}, QPoint(bar->width() / 2, 10));
        QTRY_VERIFY(window->isMaximized());
        settle();
        QVERIFY(buttonNamed(bar, QStringLiteral("Restore")));
        QTRY_COMPARE(window->geometry(), window->screen()->availableGeometry()); // Beside a taskbar, not over it, and all of it ours.
        click(buttonNamed(bar, QStringLiteral("Restore")));
        QTRY_VERIFY(!window->isMaximized());
        click(buttonNamed(bar, QStringLiteral("Maximise")));
        QTRY_VERIFY(window->isMaximized());
        window->showNormal();
        QTRY_COMPARE(window->size(), QSize(1280, 820));

        // Twice on "Dismiss": the button is gone after the first click, and the second is not one on the title bar.
        window->showStatus(QStringLiteral("Something went wrong."), Tone::Error);
        QVERIFY(atRest(window));
        auto* dismiss = buttonNamed(bar, QStringLiteral("Dismiss message"));
        QVERIFY(dismiss);
        const QPoint there = dismiss->mapTo(window, dismiss->rect().center());
        const auto send = [&](QEvent::Type type, Qt::MouseButtons held, quint64 when)
        {
            QWidget* hit = window->childAt(there);
            QMouseEvent event(type, hit->mapFrom(window, there), there, window->mapToGlobal(there), Qt::LeftButton, held, {});
            event.setTimestamp(when);
            QApplication::sendEvent(hit, &event);
        };
        constexpr quint64 Later = 1'000'000'000;
        send(QEvent::MouseButtonPress, Qt::LeftButton, Later);
        send(QEvent::MouseButtonRelease, {}, Later + 60);
        send(QEvent::MouseButtonDblClick, Qt::LeftButton, Later + 160);
        send(QEvent::MouseButtonRelease, {}, Later + 220);
        settle();
        QVERIFY(!dismiss->isVisible());
        QVERIFY(!window->isMaximized());

        QSignalSpy closes(window, &MainWindow::closeRequested);
        click(buttonNamed(bar, QStringLiteral("Close")));
        QCOMPARE(closes.size(), 1);

        // The way back, while the window is open: same window, same page, no buttons of ours.
        FakePage page;
        window->showPage(&page);
        const QSize size = lastingSize(window);
        shell.app.snapshot.settings.systemTitleBar = true;
        shell.app.draw();
        settle();
        QVERIFY(!window->windowFlags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(systemHasRoomForItsBar(window));
        QVERIFY(window->isVisible() && page.isVisible());
        QTRY_COMPARE(lastingSize(window), size);
        QVERIFY(bar->maximizeButton().isEmpty());
        QVERIFY(!buttonNamed(bar, QStringLiteral("Close")));
        QVERIFY(buttonNamed(bar, QStringLiteral("Dock mode")));
        shoot(window, QStringLiteral("system-title-bar"));
        shell.app.snapshot.settings.systemTitleBar = false;
        shell.app.draw();
        settle();
        QVERIFY(window->windowFlags().testFlag(Qt::FramelessWindowHint));
        QTRY_COMPARE(lastingSize(window), size);
        QVERIFY(!systemHasRoomForItsBar(window) || QGuiApplication::platformName() != QLatin1String("windows"));
        QVERIFY(buttonNamed(bar, QStringLiteral("Close")));
        window->showPage(nullptr);
    }

    /** The edges of a window that draws its own frame pull it larger, wherever they are now and whatever was made since. */
    void theEdgesStayWithTheWindow()
    {
#ifdef Q_OS_WIN
        QSKIP("Windows asks for the edges itself.");
#endif
        Shell shell;
        MainWindow* window = shell.window.get();
        QVERIFY(window->windowFlags().testFlag(Qt::FramelessWindowHint));
        const auto edges = [window]
        {
            const int right = window->width() - 1;
            const int bottom = window->height() - 1;
            const int across = window->width() / 2;
            const int down = window->height() / 2;
            const std::pair<QPoint, Qt::CursorShape> places[] = {
                { { 0, down }, Qt::SizeHorCursor }, { { right, down }, Qt::SizeHorCursor }, { { across, 0 }, Qt::SizeVerCursor }, { { across, bottom }, Qt::SizeVerCursor },
                { { 0, 0 }, Qt::SizeFDiagCursor }, { { right, bottom }, Qt::SizeFDiagCursor }, { { right, 0 }, Qt::SizeBDiagCursor }, { { 0, bottom }, Qt::SizeBDiagCursor } };
            for (const auto& [place, shape] : places)
            {
                const QWidget* there = window->childAt(place);
                if (!there || there->cursor().shape() != shape) { return false; }
            }
            // And nothing is left behind inside.
            for (int x = 8; x < right - 8; x += 3) { if (const QWidget* there = window->childAt(x, down); there && there->cursor().shape() == Qt::SizeHorCursor) { return false; } }
            return true;
        };
        QVERIFY(edges());
        window->resize(1100, 700);
        QVERIFY(edges());
        window->resize(1400, 900);
        QVERIFY(edges());
        Settings settings = shell.app.snapshot.settings;
        settings.appearance = settings.appearance == Appearance::Dark ? Appearance::Light : Appearance::Dark;
        ThemeHost::instance().apply(settings);
        QVERIFY(edges());
        window->showMaximized();
        QTRY_VERIFY(window->isMaximized());
        QTRY_VERIFY(!window->childAt(0, window->height() / 2) || window->childAt(0, window->height() / 2)->cursor().shape() == Qt::ArrowCursor);
    }

    void thePageLiesOnWholePixels()
    {
        const screens::Screen before { QGuiApplication::primaryScreen()->name(), QGuiApplication::primaryScreen()->geometry() };
        FakePage page;
        Shell shell(true, { 1101, 743 });
        MainWindow* const window = shell.window.get();
        window->showPage(&page);
        QVERIFY(atRest(window));
        const auto rest = [&] { return QRect(QPoint(0, 0), window->size()).marginsRemoved(window->contentsMargins()).bottomRight() - page.mapTo(window, page.rect().bottomRight()); };
        const int inset = theme::measures().inset;
        for (const int dpi : { 120, 144, 168, 192, 96 })
        {
            // The window keeps its size, so nothing else tells its parts about the new scale.
            if (!screens::set({ { before.name, { 0, 0, 3840, 2400 }, dpi } })) { QSKIP("This Qt cannot change a screen."); }
            settle();
            QCOMPARE(window->devicePixelRatioF(), dpi / 96.0);
            QCOMPARE(window->size(), QSize(1101, 743));
            QVERIFY(isOnWholePixels(&page));
            const auto everySize = [&]
            {
                for (int more = 0; more < 4; ++more)
                {
                    window->resize(1101 + more, 743 + more);
                    if (!isOnWholePixels(&page) || rest().x() < inset || rest().x() > inset + 3 || rest().y() < inset || rest().y() > inset + 3) { return false; }
                }
                window->resize(1101, 743);
                return true;
            };
            QVERIFY(everySize());
#ifndef Q_OS_WIN // There it says so itself, and takes this back.
            // As WindowFrame says it of a maximised window.
            window->setContentsMargins(7, 6, 7, 5);
            QVERIFY(everySize());
            const QWidget* const title = window->findChild<TitleBarView*>();
            QCOMPARE(title->geometry(), QRect(7, 6, 1101 - 14, title->height()));
            QCOMPARE(window->findChild<RailView*>()->geometry().bottomLeft(), QPoint(7, 743 - 5 - 1));
            window->setContentsMargins({});
#endif
            // With one line above the page, and with two.
            window->openFind();
            QVERIFY(atRest(window));
            QVERIFY(everySize());
            shell.app.snapshot.services[0].pageOrigin = QUrl(QStringLiteral("https://sign-in.example/"));
            shell.app.snapshot.services[0].pageIsForeign = true;
            shell.app.draw();
            QVERIFY(everySize());
            shell.app.snapshot.services[0].pageIsForeign = false;
            shell.app.draw();
            window->findChild<PageFrame*>()->closeFind();
            QVERIFY(atRest(window));
        }
        window->showPage(nullptr);
        screens::set({ before });
    }

    void thePageMovesOncePerPanel()
    {
        class CountingPage : public FakePage
        {
        public:
            int resizes = 0;
        protected:
            void resizeEvent(QResizeEvent*) override { ++resizes; }
        } page;
        Shell shell;
        shell.window->showPage(&page);
        QTest::qWait(300);
        page.resizes = 0;
        shell.window->toggleSidebar();
        QTest::qWait(350);
        QCOMPARE(page.resizes, 1); // A page lays itself out again each time: 20 times in a slide would be a slide show.
        shell.window->toggleSidebar();
        QTest::qWait(350);
        QCOMPARE(page.resizes, 2);
        shell.window->openFind();
        QTest::qWait(350);
        QCOMPARE(page.resizes, 3);
        shell.window->showPage(nullptr);
    }
};

QTEST_MAIN(TestUiShell)
#include "tst_ui_shell.moc"
