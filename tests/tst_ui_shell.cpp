/**
 * @file tst_ui_shell.cpp
 * @brief The windows, driven with the mouse and the keyboard against a fake application.
 *
 * Set COMMSHUB_SHOTS to a folder to also save pictures of every window there.
 */
#include "engine/WebView.h"
#include "ui/Controls.h"
#include "ui/Format.h"
#include "ui/PageFrame.h"
#include "ui/Rail.h"
#include "ui/ServiceDialog.h"
#include "ui/ServiceList.h"
#include "ui/Sidebar.h"
#include "ui/Windows.h"
#include "ui_preview.h"

#include <QAccessible>
#include <QAccessibleWidget>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmapCache>
#include <QRadioButton>
#include <QScreen>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWindow>

#include <algorithm>

using namespace hub;
using preview::Application;

namespace
{

/** A page widget that is easy to recognise in a picture. */
class FakePage : public QWidget
{
public:
    FakePage() { setFocusPolicy(Qt::StrongFocus); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(0xf4, 0xf6, 0xfa));
        painter.setPen(QColor(0x64, 0x74, 0x8b));
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("(web page)"));
    }
};

class FakeView : public WebView
{
public:
    explicit FakeView(bool* destroyed) : m_destroyed(destroyed), m_widget(std::make_unique<FakePage>()) {}
    ~FakeView() override
    {
        // The real engines tear their widget down here; it must still exist and must not have been deleted by a parent.
        QVERIFY(m_widgetGuard);
        QVERIFY(!m_widget->parentWidget());
        *m_destroyed = true;
    }
    QWidget* widget() override { return m_widget.get(); }
    void load(const QUrl& url) override { m_url = url; emit urlChanged(url); }
    void reload(bool) override {}
    void back() override {}
    void forward() override {}
    bool canGoBack() const override { return false; }
    bool canGoForward() const override { return false; }
    QUrl url() const override { return m_url; }
    QString title() const override { return m_title; }
    bool isAudible() const override { return false; }
    void setZoom(double) override {}
    void find(const QString&, bool) override {}
    void openDevTools() override {}
    void focusPage() override {}
    void setBackground(bool) override {}
    void queryGuestState(bool, int, std::function<void(GuestState)>) override {}
    QList<qint64> processIds() const override { return {}; }
    void setTitle(const QString& title) { m_title = title; emit titleChanged(title); }

private:
    bool* m_destroyed;
    QUrl m_url;
    QString m_title;
    std::unique_ptr<FakePage> m_widget;
    QPointer<QWidget> m_widgetGuard = m_widget.get();
};

RailButton* railButton(QWidget* window, const QString& id)
{
    for (RailButton* button : window->findChildren<RailButton*>())
    {
        if (button->id() == id && !button->isHidden()) { return button; }
    }
    return nullptr;
}

QStringList railOrder(QWidget* window)
{
    QList<RailButton*> buttons = window->findChildren<RailButton*>();
    buttons.removeIf([](RailButton* button) { return button->isHidden(); });
    std::sort(buttons.begin(), buttons.end(), [](RailButton* a, RailButton* b) { return a->y() < b->y(); });
    QStringList ids;
    for (RailButton* button : buttons) { ids.append(button->id()); }
    return ids;
}

/** A visible button by accessible name or, without one, by its text. */
template <typename Button = QAbstractButton> Button* buttonNamed(QWidget* root, const QString& name)
{
    for (Button* button : root->findChildren<Button*>())
    {
        const QString label = button->accessibleName().isEmpty() ? button->text() : button->accessibleName();
        if (label == name && button->isVisible()) { return button; }
    }
    return nullptr;
}

QWidget* topLevel(const QString& title)
{
    for (QWidget* widget : QApplication::topLevelWidgets())
    {
        if (widget->isWindow() && widget->windowTitle() == title && widget->windowType() == Qt::Tool) { return widget; }
    }
    return nullptr;
}

/** Runs the event loop once and carries out every pending deleteLater(). */
void settle()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

void click(QWidget* widget)
{
    QTest::mouseClick(widget, Qt::LeftButton);
}

const QString Handle = QStringLiteral("Comms Hub Dock Trigger");
const QString Strip = QStringLiteral("Comms Hub Dock");
const QString Bubble = QStringLiteral("Comms Hub");

} // namespace

class TestUiShell : public QObject
{
    Q_OBJECT

private:
    struct Shell
    {
        Application app;
        std::unique_ptr<MainWindow> window;

        explicit Shell(bool sidebar = true, QSize size = { 1280, 820 })
        {
            app.snapshot.settings.sidebarCollapsed = !sidebar;
            window.reset(MainWindow::create(app));
            window->resize(size);
            app.hosts = { window.get() };
            app.draw();
            window->show();
            QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        }
        ~Shell() { app.hosts.clear(); }
    };

    struct Dock
    {
        Application app;
        std::unique_ptr<DockUi> dock;

        Dock()
        {
            dock.reset(DockUi::create(app, nullptr));
            app.hosts = { dock.get() };
            app.draw();
        }
        ~Dock() { app.hosts.clear(); }
    };

    void shoot(QWidget* widget, const QString& name)
    {
        const QString folder = qEnvironmentVariable("COMMSHUB_SHOTS");
        if (folder.isEmpty()) { return; }
        QTest::qWait(30);
        QVERIFY(widget->grab().save(QDir(folder).filePath(name + QStringLiteral(".png"))));
    }

private slots:
    void initTestCase()
    {
        applyTheme();
    }

    void cleanup()
    {
        settle();
        // Whatever a test opened must be gone: a window that outlives its owner is a leak.
        for (const QWidget* widget : QApplication::topLevelWidgets())
        {
            QVERIFY2(!widget->isVisible(), qPrintable(widget->windowTitle() + QLatin1String(widget->metaObject()->className())));
        }
    }

    void formatsNumbersAndNames()
    {
        constexpr qint64 mega = 1024 * 1024;
        QCOMPARE(format::memory(-1), QStringLiteral("—"));
        QCOMPARE(format::memory(0), QStringLiteral("0 MB"));
        QCOMPARE(format::memory(210 * mega), QStringLiteral("210 MB"));
        QCOMPARE(format::memory(1434 * mega), QStringLiteral("1.4 GB"));
        QCOMPARE(format::memory(20480 * mega), QStringLiteral("20 GB"));
        QCOMPARE(format::stepZoom(1.0, 1), 1.1);
        QCOMPARE(format::stepZoom(2.0, 1), 2.0);
        QCOMPARE(format::stepZoom(0.5, -1), 0.5);

        // Text from a page: no line breaks, no direction tricks, no mnemonics, no markup.
        QCOMPARE(format::singleLine(QStringLiteral("  a\r\n\tb\u202Ec\u2066 ")), QStringLiteral("a bc"));
        QCOMPARE(format::singleLine(QString(1000, u'x'), 10).size(), 10);
        QCOMPARE(format::menuText(QStringLiteral("R&D")), QStringLiteral("R&&D"));
        QCOMPARE(format::toolTip(QStringLiteral("A & B")), QStringLiteral("A & B"));
        const QString hostile = format::toolTip(QStringLiteral("<img src=x>&"));
        QVERIFY(Qt::mightBeRichText(hostile));
        QVERIFY(hostile.contains(QStringLiteral("&lt;img src=x&gt;&amp;")));
        QVERIFY(!hostile.contains(QStringLiteral("<img")));
    }

    void describesEveryState()
    {
        const HubSnapshot snapshot = preview::sample();
        const auto describe = [&](const char* id) { return format::describe(*snapshot.find(QString::fromLatin1(id)), false); };
        QCOMPARE(describe("discord"), QStringLiteral("Discord — 99+ unread"));
        QCOMPARE(describe("slack"), QStringLiteral("Slack — 3 new alerts"));
        QCOMPARE(describe("teams"), QStringLiteral("Teams — sleeping (alerts paused). Click to wake."));
        QCOMPARE(describe("app-1"), QStringLiteral("Team wiki — failed to load. Click to open and retry."));
        QCOMPARE(describe("app-2"), QStringLiteral("Calendar — loading…"));
        ServiceRow row = *snapshot.find(QStringLiteral("teams"));
        QCOMPARE(format::describe(row, true), QStringLiteral("Teams — sleeping (alerts paused)"));
        row.state.manuallySlept = true;
        QCOMPARE(format::stateLabel(row, snapshot.settings), QStringLiteral("Asleep (put to sleep)"));
        row.service.name = QStringLiteral("100%1");
        QVERIFY(format::describe(row, true).startsWith(QStringLiteral("100%1 — ")));

        Settings settings;
        const auto label = [&](const char* id) { return format::stateLabel(*snapshot.find(QString::fromLatin1(id)), settings); };
        QCOMPARE(label("gmail"), QStringLiteral("Open now"));
        QCOMPARE(label("discord"), QStringLiteral("Kept awake: in a call or sharing"));
        QCOMPARE(label("slack"), QStringLiteral("Sleeps after 10 min"));
        settings.memorySaver = false;
        QCOMPARE(label("slack"), QStringLiteral("Kept loaded"));
    }

    void offlineAndSignedOutHaveTheirOwnWords()
    {
        const HubSnapshot snapshot = preview::sample();
        ServiceRow wiki = *snapshot.find(QStringLiteral("app-1"));
        QCOMPARE(format::stateLabel(wiki, snapshot.settings), QStringLiteral("Load failed"));
        wiki.state.offline = true;
        QCOMPARE(format::stateLabel(wiki, snapshot.settings), QStringLiteral("Offline — retrying"));
        QCOMPARE(format::describe(wiki, false), QStringLiteral("Team wiki — offline, retrying. Click to open and retry."));
        QCOMPARE(format::tone(format::condition(wiki)), format::ChipTone::Warn); // It heals by itself.

        // Nobody may believe that alerts arrive when none can.
        ServiceRow slack = *snapshot.find(QStringLiteral("slack"));
        slack.service.keepAlive = true;
        QCOMPARE(format::stateLabel(slack, snapshot.settings), QStringLiteral("Kept alive"));
        slack.state.signedOut = true;
        slack.badge = 0;
        QCOMPARE(format::stateLabel(slack, snapshot.settings), QStringLiteral("Signed out"));
        QCOMPARE(format::describe(slack, false), QStringLiteral("Slack — signed out (no alerts). Click to sign in."));
        QCOMPARE(format::describe(slack, true), QStringLiteral("Slack — signed out (no alerts)"));
        QCOMPARE(format::tone(format::condition(slack)), format::ChipTone::Warn);
        slack.state.status = ServiceStatus::Sleeping;
        QCOMPARE(format::stateLabel(slack, snapshot.settings), QStringLiteral("Signed out"));
        QCOMPARE(format::describe(slack, false), QStringLiteral("Slack — signed out (no alerts). Click to sign in."));

        Shell shell;
        shell.app.snapshot.services[0].state.signedOut = true;
        shell.app.draw();
        const auto shows = [&](const QString& text)
        {
            return std::ranges::any_of(shell.window->findChildren<QLabel*>(), [&](const QLabel* label) { return label->isVisible() && label->text().contains(text); });
        };
        QVERIFY(shows(QStringLiteral("no alerts until you sign in")));
    }

    void aCalendarSaysThatItsRemindersWait()
    {
        ServiceRow row = preview::row(QStringLiteral("calendar"), QStringLiteral("Calendar"), QStringLiteral("https://calendar.google.com/"),
                                      QStringLiteral("builtin:calendar"), ServiceStatus::Sleeping);
        QCOMPARE(format::describe(row, false), QStringLiteral("Calendar — sleeping (alerts and reminders paused). Click to wake."));
        row.service.id = QStringLiteral("app-7"); // The calendar of a second account.
        QCOMPARE(format::describe(row, false), QStringLiteral("Calendar — sleeping (alerts and reminders paused). Click to wake."));

        Shell shell;
        const auto hint = [&](const QString& text)
        {
            return std::ranges::any_of(shell.window->findChildren<QLabel*>(), [&](const QLabel* label) { return label->text().contains(text); });
        };
        QVERIFY(!hint(QStringLiteral("reminders")));
        row.state.status = ServiceStatus::Active;
        shell.app.snapshot.services.append(row);
        shell.app.snapshot.activeId = row.service.id;
        shell.app.draw();
        QVERIFY(hint(QStringLiteral("reminders")));
    }

    void aFailedPageCanStillBePutToSleep()
    {
        Shell shell;
        ServiceRow& wiki = shell.app.snapshot.services[5];
        QCOMPARE(wiki.service.id, QStringLiteral("app-1"));
        wiki.memoryBytes = 17 * 1024 * 1024;
        shell.app.draw();
        // Not the selected app: the moon beside it works.
        QPushButton* moon = buttonNamed<QPushButton>(shell.window.get(), QStringLiteral("Put Team wiki to sleep"));
        QVERIFY(moon);
        click(moon);
        QCOMPARE(shell.app.calls.last(), QStringLiteral("sleep app-1"));

        // Selected: the card shows the memory it holds.
        shell.app.snapshot.activeId = QStringLiteral("app-1");
        shell.app.draw();
        const auto shows = [&](const QString& text)
        {
            return std::ranges::any_of(shell.window->findChildren<QLabel*>(), [&](const QLabel* label) { return label->isVisible() && label->text() == text; });
        };
        QVERIFY(shows(QStringLiteral("17 MB")));
        shell.app.snapshot.services[5].state.hasView = false; // For example after a crash.
        shell.app.draw();
        QVERIFY(shows(QStringLiteral("Not loaded")));
    }

    void reorderingKeepsHiddenAppsInTheirSlots()
    {
        const HubSnapshot snapshot = preview::sample(); // messenger, third, is hidden
        QCOMPARE(format::moveAmongVisible(snapshot.services, QStringLiteral("discord"), 1).value().join(u','),
                 QStringLiteral("gmail,slack,messenger,discord,teams,app-1,app-2"));
        QVERIFY(!format::moveAmongVisible(snapshot.services, QStringLiteral("gmail"), -1));
        QVERIFY(!format::moveAmongVisible(snapshot.services, QStringLiteral("app-2"), 1));
        QVERIFY(!format::moveAmongVisible(snapshot.services, QStringLiteral("messenger"), 1));
        QCOMPARE(format::dropAmongVisible(snapshot.services, QStringLiteral("app-2"), 0).value().join(u','),
                 QStringLiteral("app-2,gmail,messenger,discord,slack,teams,app-1"));
        QVERIFY(!format::dropAmongVisible(snapshot.services, QStringLiteral("gmail"), 0));
    }

    void showsTheSnapshot()
    {
        Shell shell;
        QCOMPARE(railOrder(shell.window.get()), QStringList({ QStringLiteral("gmail"), QStringLiteral("discord"), QStringLiteral("slack"),
                                                              QStringLiteral("teams"), QStringLiteral("app-1"), QStringLiteral("app-2") }));
        QCOMPARE(railButton(shell.window.get(), QStringLiteral("discord"))->accessibleName(), QStringLiteral("Discord — 99+ unread"));
        QVERIFY(buttonNamed(shell.window.get(), QStringLiteral("Back"))->isEnabled());
        QVERIFY(!buttonNamed(shell.window.get(), QStringLiteral("Forward"))->isEnabled());

        // A new badge must reach the screen, an unchanged snapshot must not cost a repaint.
        RailButton* slack = railButton(shell.window.get(), QStringLiteral("slack"));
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
        QCOMPARE(shell.window->findChildren<RailButton*>().size(), 6);
    }

    void renderCreatesNothingWhenNothingIsNew()
    {
        Shell shell;
        FakePage page;
        shell.window->showPage(&page);
        settle();
        const qsizetype objects = shell.window->findChildren<QObject*>().size();

        struct PaintCounter : QObject
        {
            int paints = 0;
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() == QEvent::Paint) { ++paints; }
                return false;
            }
        } counter;
        qApp->installEventFilter(&counter);
        for (int round = 0; round < 200; ++round) { shell.app.draw(); }
        settle();
        QCOMPARE(counter.paints, 0);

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
        QCOMPARE(shell.window->findChildren<QObject*>().size(), objects);
        // Changed parts are repainted together, not once per call.
        QVERIFY2(counter.paints < 60, qPrintable(QString::number(counter.paints)));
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
        std::unique_ptr<DockUi> dock(DockUi::create(dockApp, nullptr));
        const auto round = [&]
        {
            window->toggleSidebar();
            window->editService(QStringLiteral("app-1"));
            window->findChild<ServiceDialog*>()->reject();
            window->openFind();
            window->showPage(&page);
            window->showPlaceholder({ QStringLiteral("Opening"), QString(), QStringLiteral("Reload now"), true });
            RailButton* button = railButton(window, QStringLiteral("discord"));
            QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(9, 9), button->mapToGlobal(QPoint(9, 9)));
            QApplication::sendEvent(button, &event);
            QApplication::activePopupWidget()->close();
            QTest::keyClick(window->findChild<FindBar*>(), Qt::Key_Escape);
            window->toggleSidebar();
            window->showPage(nullptr);
            window->showStatus(QStringLiteral("Round"), Tone::Info);
            static_cast<PageHost&>(*dock).render(dockApp.snapshot);
            dock->setActive(true);
            dock->collapse();
            dock->setActive(false);
            settle();
        };
        round();
        const qsizetype objects = window->findChildren<QObject*>().size();
        const qsizetype children = dock->findChildren<QObject*>().size();
        const qsizetype windows = QApplication::topLevelWidgets().size();
        const qsizetype widgets = QApplication::allWidgets().size();
        for (int index = 0; index < 15; ++index) { round(); }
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
            return names;
        };
        QTRY_COMPARE_WITH_TIMEOUT(running(), QStringList(), 2000); // the placement delay after showing runs out
        shell.window->showStatus(QStringLiteral("Saved Gmail."), Tone::Info);
        QCOMPARE(running(), QStringList { QStringLiteral("hub::StatusPill") });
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
        expect(railButton(window, QStringLiteral("discord")), QStringLiteral("select discord"));
        expect(railButton(window, QStringLiteral("gmail")), QStringLiteral("select gmail"));
        expect(buttonNamed(window, QStringLiteral("Back")), QStringLiteral("back"));
        expect(buttonNamed(window, QStringLiteral("Home")), QStringLiteral("home"));
        expect(buttonNamed(window, QStringLiteral("Reload")), QStringLiteral("reload 0"));
        expect(buttonNamed(window, QStringLiteral("Zoom in")), QStringLiteral("zoom gmail 1.1"));
        QVERIFY(buttonNamed(window, QStringLiteral("Zoom 110%. Reset to 100%")));
        expect(buttonNamed(window, QStringLiteral("Zoom 110%. Reset to 100%")), QStringLiteral("zoom gmail 1"));
        expect(buttonNamed(window, QStringLiteral("Dock mode")), QStringLiteral("dock"));

        auto* sidebar = window->findChild<Sidebar*>();
        QVERIFY(sidebar);
        const auto reveal = [&](QWidget* target) { if (target) { sidebar->ensureWidgetVisible(target); } return target; };
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Open in browser"))), QStringLiteral("browser gmail"));
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Send test alert"))), QStringLiteral("testAlert gmail"));
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Move down"))), QStringLiteral("reorder discord,gmail,messenger,slack,teams,app-1,app-2"));
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Move up"))), QStringLiteral("reorder gmail,discord,messenger,slack,teams,app-1,app-2"));
        QVERIFY(!buttonNamed(sidebar, QStringLiteral("Move up"))->isEnabled());
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Keep alive in background"))), QStringLiteral("keepAlive gmail 1"));
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Desktop alerts"))), QStringLiteral("notifications gmail 0 1"));
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Unread badge"))), QStringLiteral("notifications gmail 0 0"));
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Put Slack to sleep"))), QStringLiteral("sleep slack"));
        QVERIFY(!buttonNamed(sidebar, QStringLiteral("Put Teams to sleep"))); // asleep already
        QVERIFY(!buttonNamed(sidebar, QStringLiteral("Put Gmail to sleep"))); // the selected app
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Restore Messenger"))), QStringLiteral("enable messenger 1"));
        settle();
        QVERIFY(!buttonNamed(sidebar, QStringLiteral("Restore Messenger")));
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Check for updates"))), QStringLiteral("checkUpdates"));

        expect(reveal(buttonNamed(sidebar, QStringLiteral("Memory saver"))), QStringLiteral("settings"));
        QVERIFY(!shell.app.snapshot.settings.memorySaver);
        QVERIFY(!sidebar->findChild<QComboBox*>()->isEnabled());
        expect(reveal(buttonNamed(sidebar, QStringLiteral("Keep running in tray when closed"))), QStringLiteral("settings"));
        QVERIFY(shell.app.snapshot.settings.closeToTray);
        QVERIFY(!shell.app.snapshot.settings.memorySaver); // one switch never undoes another

        auto* height = sidebar->findChild<QSpinBox*>();
        reveal(height);
        height->setFocus();
        height->selectAll();
        shell.app.calls.clear();
        QTest::keyClicks(height, QStringLiteral("900"));
        QCOMPARE(shell.app.calls, QStringList()); // nothing per digit
        QTest::keyClick(height, Qt::Key_Return);
        QCOMPARE(shell.app.snapshot.settings.dockHeight, 720);
    }

    void aRejectedSwitchFlipsBack()
    {
        Shell shell;
        shell.app.hosts.clear(); // The application ignores the change...
        auto* toggle = buttonNamed<Switch>(shell.window.get(), QStringLiteral("Keep alive in background"));
        const HubSnapshot unchanged = shell.app.snapshot;
        click(toggle);
        QVERIFY(toggle->isChecked());
        static_cast<PageHost&>(*shell.window).render(unchanged); // ...and says so with the next, unchanged snapshot.
        QVERIFY(!toggle->isChecked());
    }

    void saysWhereThePageIs()
    {
        Shell shell;
        settle();
        const auto shows = [&](const QString& text)
        {
            settle();
            for (const ElidedLabel* label : shell.window->findChildren<ElidedLabel*>()) { if (label->text() == text) { return true; } }
            return false;
        };
        ServiceRow& gmail = shell.app.snapshot.services[0];
        QVERIFY(shows(gmail.service.url.toDisplayString()));
        gmail.pageOrigin = QUrl(QStringLiteral("https://accounts.google.com/signin"));
        shell.app.draw();
        QVERIFY(shows(QStringLiteral("accounts.google.com")));

        // A look-alike: in Punycode, with the end of a long name, in the sidebar and over the page.
        gmail.pageOrigin = QUrl(QStringLiteral("https://g\u043Eogle.com/signin"));
        gmail.pageIsForeign = true;
        shell.app.draw();
        const QString host = gmail.pageOrigin.host(QUrl::FullyEncoded);
        QVERIFY(host.startsWith(QStringLiteral("xn--")));
        QVERIFY(shows(QStringLiteral("Now on ") + host));
        const auto banner = [&]()
        {
            for (const QLabel* label : shell.window->findChildren<QLabel*>())
            {
                if (label->isVisible() && label->text().startsWith(QStringLiteral("This page is on ") + host)) { return true; }
            }
            return false;
        };
        QVERIFY(banner());
        shoot(shell.window.get(), QStringLiteral("elsewhere"));
        // The end of a long name decides whose site it is, so the front goes.
        gmail.pageOrigin = QUrl(QStringLiteral("https://accounts.google.com.sign-in.evil.example/"));
        shell.app.draw();
        QVERIFY(shows(QStringLiteral("Now on ….sign-in.evil.example")));
        shell.window->resize(shell.window->minimumSize());
        settle();
        shoot(shell.window.get(), QStringLiteral("elsewhere-narrow"));
        for (const QLabel* label : shell.window->findChildren<QLabel*>())
        {
            if (!label->isVisible() || !label->text().startsWith(QStringLiteral("This page is on"))) { continue; }
            QCOMPARE_GE(label->height(), label->heightForWidth(label->width())); // Nothing of it is cut off.
        }
        QVERIFY(shell.window->size() == shell.window->minimumSize());
        gmail.pageOrigin = QUrl(QStringLiteral("https://g\u043Eogle.com/signin"));
        shell.app.snapshot.settings.sidebarCollapsed = true;
        shell.app.draw();
        settle();
        QVERIFY(banner());
    }

    void sidebarFollowsPreferenceAndWidth()
    {
        Shell shell(true);
        MainWindow* window = shell.window.get();
        const auto sidebar = [&] { settle(); return window->findChild<Sidebar*>(); };
        QVERIFY(sidebar());
        window->toggleSidebar();
        QVERIFY(shell.app.snapshot.settings.sidebarCollapsed);
        QVERIFY(!sidebar()); // freed, not only hidden
        click(buttonNamed(window, QStringLiteral("Show settings")));
        QVERIFY(sidebar());

        window->resize(900, 700);
        QVERIFY(!sidebar());
        QVERIFY(!shell.app.snapshot.settings.sidebarCollapsed); // the preference itself is untouched
        shell.app.calls.clear();
        window->toggleSidebar();
        QVERIFY(sidebar());
        QCOMPARE(shell.app.calls, QStringList()); // for this session only
        shell.app.snapshot.settings.sidebarCollapsed = true; // changed elsewhere: counts as a toggle
        shell.app.draw();
        QVERIFY(!sidebar());
        shell.app.snapshot.settings.sidebarCollapsed = false;
        shell.app.draw();
        QVERIFY(sidebar());
        window->resize(1200, 700);
        QVERIFY(sidebar());
        window->resize(900, 700);
        QVERIFY(!sidebar());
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
        for (int step = 0; step < 80; ++step)
        {
            QTest::keyClick(window->focusWidget() ? window->focusWidget() : window, Qt::Key_Tab);
            QWidget* focus = window->focusWidget();
            QVERIFY(focus);
            if (focus == first) { break; }
            if (!first) { first = focus; }
            stops.append(focus->accessibleName().isEmpty() && qobject_cast<QAbstractButton*>(focus)
                             ? qobject_cast<QAbstractButton*>(focus)->text() : focus->accessibleName());
        }
        for (const char* name : { "Back", "Zoom in", "Dock mode", "Add app", "Hide settings", "Refresh", "Memory saver", "Sleep after",
                                  "Dock height", "Check for updates", "Restore Messenger", "Put Slack to sleep" })
        {
            QVERIFY2(stops.contains(QString::fromLatin1(name)), name);
        }
        // The rail is one stop, at the selected app.
        QCOMPARE(stops.filter(QStringLiteral("Gmail — 7 unread")).size(), 1);
        QCOMPARE(stops.filter(QStringLiteral("Discord — ")).size(), 0);

        RailButton* gmail = railButton(window, QStringLiteral("gmail"));
        gmail->setFocus(Qt::TabFocusReason);
        QTest::keyClick(gmail, Qt::Key_Down);
        QCOMPARE(window->focusWidget(), railButton(window, QStringLiteral("discord")));
        QTest::keyClick(window->focusWidget(), Qt::Key_End);
        QCOMPARE(window->focusWidget(), railButton(window, QStringLiteral("app-2")));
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
        QCOMPARE(window->focusWidget(), railButton(window, QStringLiteral("discord")));
        // Switches work with the space bar.
        auto* saver = buttonNamed<Switch>(window, QStringLiteral("Memory saver"));
        saver->setFocus(Qt::TabFocusReason);
        QTest::keyClick(saver, Qt::Key_Space);
        QVERIFY(!shell.app.snapshot.settings.memorySaver);
    }

    void screenReadersSeeRolesAndNames()
    {
        Shell shell;
        const auto roleOf = [](QWidget* widget)
        {
            const QAccessibleInterface* face = QAccessible::queryAccessibleInterface(widget);
            return face ? face->role() : QAccessible::NoRole;
        };
        QCOMPARE(roleOf(railButton(shell.window.get(), QStringLiteral("teams"))), QAccessible::Button);
        QCOMPARE(roleOf(buttonNamed(shell.window.get(), QStringLiteral("Reload"))), QAccessible::Button);
        QCOMPARE(roleOf(buttonNamed(shell.window.get(), QStringLiteral("Memory saver"))), QAccessible::CheckBox);
    }

    void draggingReorders()
    {
        Shell shell;
        MainWindow* window = shell.window.get();
        const auto drag = [&](const QString& id, const QPoint& by)
        {
            RailButton* button = railButton(window, id);
            const QPoint start = button->rect().center();
            QTest::mousePress(button, Qt::LeftButton, {}, start);
            QTest::mouseMove(button, start + by / 2);
            QTest::mouseMove(button, start + by);
            QTest::mouseRelease(button, Qt::LeftButton, {}, start + by);
        };
        shell.app.calls.clear();
        drag(QStringLiteral("gmail"), QPoint(0, 140)); // past the middle of the second neighbour
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("reorder discord,slack,messenger,gmail,teams,app-1,app-2") });
        QCOMPARE(railOrder(window).join(u','), QStringLiteral("discord,slack,gmail,teams,app-1,app-2"));

        shell.app.calls.clear();
        drag(QStringLiteral("teams"), QPoint(300, -128)); // let go beside the rail
        drag(QStringLiteral("teams"), QPoint(0, 20));     // let go on its own place
        QCOMPARE(shell.app.calls, QStringList());         // neither a move nor a click

        // The app being dragged disappears under the mouse.
        RailButton* teams = railButton(window, QStringLiteral("teams"));
        QTest::mousePress(teams, Qt::LeftButton, {}, QPoint(28, 28));
        QTest::mouseMove(teams, QPoint(28, 100));
        QTest::mouseMove(teams, QPoint(28, 120));
        shell.app.snapshot.services.removeIf([](const ServiceRow& row) { return row.service.id == QLatin1String("teams"); });
        shell.app.draw();
        settle();
        QVERIFY(!railButton(window, QStringLiteral("teams")));
        QTest::mouseRelease(window, Qt::LeftButton);
        QCOMPARE(shell.app.calls, QStringList());
    }

    void railMenu()
    {
        Shell shell;
        shell.app.snapshot.services[5].hasRememberedPermissions = true;
        shell.app.draw();
        MainWindow* window = shell.window.get();
        const auto open = [&](const char* id)
        {
            RailButton* button = railButton(window, QString::fromLatin1(id));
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
        QCOMPARE(labels(menu), QStringLiteral("Reload|Sleep now|Keep alive|Desktop alerts|Edit…|Open in browser|Hide on this device"));
        QVERIFY(item(menu, QStringLiteral("Reload"))->isEnabled());
        QVERIFY(!item(menu, QStringLiteral("Sleep now"))->isEnabled()); // the selected app never sleeps
        QVERIFY(item(menu, QStringLiteral("Desktop alerts"))->isChecked());
        shoot(menu, QStringLiteral("menu"));
        menu->close();
        settle();
        QVERIFY(window->findChildren<QMenu*>().isEmpty()); // freed when closed

        menu = open("slack");
        shell.app.calls.clear();
        item(menu, QStringLiteral("Sleep now"))->trigger();
        item(menu, QStringLiteral("Keep alive"))->trigger();
        item(menu, QStringLiteral("Desktop alerts"))->trigger();
        item(menu, QStringLiteral("Open in browser"))->trigger();
        QCOMPARE(shell.app.calls.join(u'|'), QStringLiteral("sleep slack|keepAlive slack 1|notifications slack 0 1|browser slack"));
        menu->close();

        menu = open("slack");
        shell.app.calls.clear();
        item(menu, QStringLiteral("Hide on this device"))->trigger(); // hidden apps are not kept alive
        QCOMPARE(shell.app.calls.join(u'|'), QStringLiteral("keepAlive slack 0|enable slack 0"));
        menu->close();

        menu = open("app-1");
        QCOMPARE(labels(menu), QStringLiteral("Reload|Sleep now|Keep alive|Desktop alerts|Edit…|Open in browser|Reset site permissions|Remove…"));
        QVERIFY(item(menu, QStringLiteral("Sleep now"))->isEnabled()); // its page failed, but still holds memory
        menu->close();
        settle();

        // The window goes while its menu is open.
        QPointer<QMenu> orphan = open("discord");
        QVERIFY(orphan);
        shell.app.hosts.clear();
        shell.window.reset();
        QVERIFY(!orphan);
    }

    void removalAsksFirst()
    {
        Shell shell;
        shell.app.snapshot.services[5].service.name = QStringLiteral("<b>Bank</b>");
        shell.app.snapshot.activeId = QStringLiteral("app-1");
        shell.app.draw();
        const auto ask = [&]
        {
            click(buttonNamed(shell.window.get(), QStringLiteral("Remove app")));
            return shell.window->findChild<QMessageBox*>();
        };
        shell.app.calls.clear();
        QMessageBox* box = ask();
        QVERIFY(box);
        QCOMPARE(box->textFormat(), Qt::PlainText);
        QCOMPARE(box->text(), QStringLiteral("Remove <b>Bank</b>?"));
        QVERIFY(!box->informativeText().contains(QStringLiteral("Bank"))); // that label cannot be made plain
        QVERIFY(!box->checkBox()->isChecked());
        shoot(box, QStringLiteral("remove"));
        QTest::keyClick(box, Qt::Key_Return); // the default answer is the harmless one
        settle();
        QCOMPARE(shell.app.calls, QStringList());
        QVERIFY(!shell.window->findChild<QMessageBox*>());

        box = ask();
        box->checkBox()->setChecked(true);
        click(buttonNamed(box, QStringLiteral("Remove")));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("remove app-1 wipe") });
        settle();

        // The window goes while the question is open.
        shell.app.snapshot.activeId = QStringLiteral("app-2");
        shell.app.draw();
        QPointer<QMessageBox> orphan = ask();
        QVERIFY(orphan);
        shell.app.hosts.clear();
        shell.window.reset();
        QVERIFY(!orphan);
    }

    void addDialog()
    {
        Shell shell;
        click(buttonNamed(shell.window.get(), QStringLiteral("Add app")));
        auto* dialog = shell.window->findChild<ServiceDialog*>();
        QVERIFY(dialog);
        QVERIFY(QTest::qWaitForWindowExposed(dialog));
        const QList<QLineEdit*> fields = dialog->findChildren<QLineEdit*>();
        QCOMPARE(fields.size(), 2);
        QLineEdit* name = fields.at(0);
        QLineEdit* address = fields.at(1);
        auto* save = buttonNamed<QPushButton>(dialog, QStringLiteral("Add app"));
        const auto says = [&](const QString& text)
        {
            for (const QLabel* label : dialog->findChildren<QLabel*>())
            {
                if (label->isVisible() && label->text().contains(text)) { return true; }
            }
            return false;
        };
        QVERIFY(!save->isEnabled());
        QVERIFY(!says(QStringLiteral("Give the app a name."))); // no complaints before the user did anything
        QTest::keyClick(name, Qt::Key_Return);
        QVERIFY(says(QStringLiteral("Give the app a name.")));
        QTest::keyClicks(name, QStringLiteral("Wiki"));
        QVERIFY(!says(QStringLiteral("Give the app a name.")));

        QTest::keyClicks(address, QStringLiteral("http://wiki.example.com"));
        QVERIFY(says(QStringLiteral("isn't encrypted (http://)")));
        QVERIFY(save->isEnabled()); // a warning, not an error
        shoot(dialog, QStringLiteral("dialog-warning"));
        address->clear();
        QTest::keyClicks(address, QStringLiteral("nas"));
        QVERIFY(says(QStringLiteral("local network name")));
        address->clear();
        QTest::keyClicks(address, QStringLiteral("javascript:alert(1)"));
        QVERIFY(!save->isEnabled());
        address->clear();
        QTest::keyClicks(address, QStringLiteral("wiki.example.com"));

        for (QRadioButton* icon : dialog->findChildren<QRadioButton*>())
        {
            if (icon->accessibleName() == QLatin1String("Slack")) { icon->click(); }
        }
        shell.app.saveError = QStringLiteral("There is no room for <b>another</b> app.");
        click(save);
        QCOMPARE(shell.app.lastDraft.name, QStringLiteral("Wiki"));
        QCOMPARE(shell.app.lastDraft.address, QStringLiteral("wiki.example.com"));
        QCOMPARE(shell.app.lastDraft.icon, QStringLiteral("builtin:slack"));
        QVERIFY(shell.app.lastDraft.id.isEmpty());
        QVERIFY(dialog->isVisible());
        QVERIFY(says(shell.app.saveError));
        shoot(dialog, QStringLiteral("dialog-error"));

        QPointer<ServiceDialog> guard(dialog);
        shell.app.saveError.clear();
        click(save);
        settle();
        QVERIFY(!guard); // closed and freed
    }

    void editDialog()
    {
        Shell shell;
        shell.window->editService(QStringLiteral("nobody"));
        QVERIFY(!shell.window->findChild<ServiceDialog*>());
        shell.app.snapshot.services[5].service.keepAlive = true;
        shell.app.draw();
        shell.window->editService(QStringLiteral("app-1"));
        QPointer<ServiceDialog> dialog = shell.window->findChild<ServiceDialog*>();
        QVERIFY(dialog);
        QVERIFY(QTest::qWaitForWindowExposed(dialog));
        shoot(dialog, QStringLiteral("dialog-edit"));
        shell.window->editService(QString()); // must not replace what the user is typing
        settle();
        QCOMPARE(shell.window->findChildren<ServiceDialog*>().size(), 1);

        // An icon that cannot be shown any more is kept, not silently replaced.
        click(buttonNamed(dialog, QStringLiteral("Save app")));
        QCOMPARE(shell.app.lastDraft.id, QStringLiteral("app-1"));
        QCOMPARE(shell.app.lastDraft.icon, QStringLiteral("missing.png"));
        QVERIFY(shell.app.lastDraft.keepAlive);
        settle();
        QVERIFY(!dialog);

        // Hiding an app also stops keeping it alive.
        shell.window->editService(QStringLiteral("app-1"));
        dialog = shell.window->findChild<ServiceDialog*>();
        dialog->findChild<QCheckBox*>()->setChecked(false);
        click(buttonNamed(dialog, QStringLiteral("Save app")));
        QVERIFY(!shell.app.lastDraft.enabled);
        QVERIFY(!shell.app.lastDraft.keepAlive);
        settle();

        // The app disappears while its dialog is open.
        shell.window->editService(QStringLiteral("app-1"));
        dialog = shell.window->findChild<ServiceDialog*>();
        shell.app.snapshot.services.removeAt(5);
        shell.app.draw();
        settle();
        QVERIFY(!dialog);

        // The window goes while its dialog is open, and while Save is running.
        shell.window->editService(QStringLiteral("app-2"));
        dialog = shell.window->findChild<ServiceDialog*>();
        shell.app.onCall = [&](const QString&)
        {
            shell.app.hosts.clear();
            shell.window.reset();
        };
        QAbstractButton* save = buttonNamed(dialog, QStringLiteral("Save app"));
        save->click();
        QVERIFY(!dialog);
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

        shell.window->showPlaceholder({ QStringLiteral("Unable to load Gmail"), QStringLiteral("<b>net::ERR</b>"), QStringLiteral("Reload now"), false });
        QVERIFY(!page->isVisible());
        shell.app.calls.clear();
        click(buttonNamed(shell.window.get(), QStringLiteral("Reload now")));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("reload 0") });
        shoot(shell.window.get(), QStringLiteral("placeholder"));
        shell.window->showPage(page.get());
        QVERIFY(page->isVisible());
        settle();
        QVERIFY(!buttonNamed(shell.window.get(), QStringLiteral("Reload now")));

        shell.window->showPage(nullptr);
        QVERIFY(guard);
        QVERIFY(!page->parentWidget());
        QVERIFY(!page->isVisible());

        // The host dies with the page still in it.
        shell.window->showPage(page.get());
        shell.app.hosts.clear();
        shell.window.reset();
        QVERIFY(guard);
        QVERIFY(!page->parentWidget());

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
        click(railButton(window, QStringLiteral("slack"))); // the mouse never takes the keyboard away from the page
        QCOMPARE(window->focusWidget(), &page);
        window->showPlaceholder({ QStringLiteral("Opening Slack"), QString(), QString(), true });
        QVERIFY(!qobject_cast<QAbstractButton*>(window->focusWidget()));
        window->showPage(&page);
        QCOMPARE(window->focusWidget(), &page);
        window->openFind();
        QTest::keyClick(window->focusWidget(), Qt::Key_Escape);
        settle();
        QCOMPARE(window->focusWidget(), &page);

        RailButton* gmail = railButton(window, QStringLiteral("gmail"));
        gmail->setFocus(Qt::TabFocusReason);
        window->showPlaceholder({ QStringLiteral("Opening Slack"), QString(), QString(), true });
        window->showPage(&page);
        QCOMPARE(window->focusWidget(), gmail); // nor does a page take it from someone using the rail
        window->showPage(nullptr);
    }

    void nothingIsCutOff()
    {
        Shell shell;
        const auto* sidebar = shell.window->findChild<Sidebar*>();
        QVERIFY2(sidebar->widget()->width() <= sidebar->viewport()->width(),
                 qPrintable(QStringLiteral("%1 > %2").arg(sidebar->widget()->width()).arg(sidebar->viewport()->width())));
        for (const auto* button : shell.window->findChildren<QPushButton*>())
        {
            if (button->isVisible()) { QVERIFY2(button->width() >= button->minimumSizeHint().width(), qPrintable(button->text())); }
        }
    }

    void railStaysCentredWhileItScrolls()
    {
        Shell shell(false);
        const auto centre = [&]
        {
            const RailButton* button = railButton(shell.window.get(), QStringLiteral("gmail"));
            return button->mapTo(shell.window.get(), button->rect().center()).x();
        };
        settle();
        const int before = centre();
        shell.window->resize(800, 560);
        settle();
        QVERIFY(railButton(shell.window.get(), QStringLiteral("app-2"))->visibleRegion().boundingRect().height() < 56); // it does scroll
        QCOMPARE(centre(), before);
        // Keyboard users see where they are.
        railButton(shell.window.get(), QStringLiteral("gmail"))->setFocus(Qt::TabFocusReason);
        QTest::keyClick(shell.window->focusWidget(), Qt::Key_End);
        QCOMPARE(railButton(shell.window.get(), QStringLiteral("app-2"))->visibleRegion().boundingRect().size(), QSize(56, 56));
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
        shell.window->showPlaceholder({ QStringLiteral("Opening Gmail"), QString(), QString(), true });
        QVERIFY(shell.window->findChild<BusyMark*>());
        FakePage page;
        shell.window->showPage(&page);
        settle();
        QVERIFY(!shell.window->findChild<BusyMark*>());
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
        shell.window->showPlaceholder({ hostile, hostile, hostile, false });
        shell.window->showStatus(hostile, Tone::Error);
        shell.window->editService(QStringLiteral("gmail"));
        settle();
        int labels = 0;
        for (const QLabel* label : shell.window->findChildren<QLabel*>())
        {
            QCOMPARE(label->textFormat(), Qt::PlainText);
            ++labels;
        }
        QVERIFY(labels > 20);
        for (const QWidget* widget : shell.window->findChildren<QWidget*>())
        {
            QVERIFY2(!widget->toolTip().contains(QStringLiteral("<a")), qPrintable(widget->toolTip()));
        }
        QVERIFY(buttonNamed(shell.window.get(), QStringLiteral("<a href='file:///etc'>x</a>&& line")));
        shell.window->findChild<ServiceDialog*>()->close();
    }

    void statusMessages()
    {
        Shell shell(false);
        auto* pill = shell.window->findChild<StatusPill*>();
        shell.window->showStatus(QStringLiteral("Saved Gmail."), Tone::Info);
        QCOMPARE(pill->text(), QStringLiteral("Saved Gmail."));
        shell.window->showStatus(QStringLiteral("Couldn't reload"), Tone::Error);
        shell.window->showStatus(QStringLiteral("Restored Teams."), Tone::Info);
        QCOMPARE(pill->text(), QStringLiteral("Couldn't reload")); // errors win
        shoot(shell.window.get(), QStringLiteral("status-error"));
        click(buttonNamed(shell.window.get(), QStringLiteral("Dismiss message")));
        QCOMPARE(pill->text(), QStringLiteral("Restored Teams."));
        for (int index = 0; index < 50; ++index) { shell.window->showStatus(QString::number(index), Tone::Error); }
        for (int index = 0; index < 4; ++index) { click(buttonNamed(shell.window.get(), QStringLiteral("Dismiss message"))); }
        QCOMPARE(pill->text(), QString()); // only the last four were kept
        shell.window->showStatus(QStringLiteral("Bye"), Tone::Info);
        QTRY_VERIFY_WITH_TIMEOUT(pill->text().isEmpty(), 6000);

        // One that offers something: the button acts once, and the message goes with it.
        int opened = 0;
        const QString offer = QStringLiteral("Gmail tried to open a-rather-long-name-of-a-site.example.org without a click.");
        shell.window->showStatus(offer, Tone::Info, { QStringLiteral("Open"), [&]() { ++opened; shell.window->showStatus(QStringLiteral("Next"), Tone::Info); } });
        settle();
        shoot(shell.window.get(), QStringLiteral("status-offer"));
        auto* open = buttonNamed(shell.window.get(), QStringLiteral("Open"));
        QVERIFY(open && open->isVisible());
        QVERIFY(pill->rect().contains(open->geometry()));
        QVERIFY(!open->geometry().intersects(buttonNamed(shell.window.get(), QStringLiteral("Dismiss message"))->geometry()));
        click(open);
        QCOMPARE(opened, 1);
        QCOMPARE(pill->text(), QStringLiteral("Next"));
        QVERIFY(!open->isVisible());
    }

    void findInPage()
    {
        Shell shell(false);
        FakePage page;
        shell.window->showPage(&page);
        shell.app.calls.clear();
        click(buttonNamed(shell.window.get(), QStringLiteral("Find in page")));
        QPointer<FindBar> bar = shell.window->findChild<FindBar*>();
        QVERIFY(bar);
        auto* input = bar->findChild<QLineEdit*>();
        QTest::keyClicks(input, QStringLiteral("abc"));
        QCOMPARE(shell.app.calls, QStringList()); // waits for a pause in typing
        QTRY_COMPARE(shell.app.calls, QStringList { QStringLiteral("find 'abc' 1") });
        shell.window->setFindResult(2, 9);
        const auto shows = [&](const QString& text)
        {
            const QList<QLabel*> labels = bar->findChildren<QLabel*>();
            return std::any_of(labels.begin(), labels.end(), [&](const QLabel* label) { return label->text() == text; });
        };
        QVERIFY(shows(QStringLiteral("2/9")));
        shoot(shell.window.get(), QStringLiteral("find"));
        QTest::keyClick(input, Qt::Key_Return);
        QTest::keyClick(input, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(shell.app.calls.join(u'|'), QStringLiteral("find 'abc' 1|find 'abc' 1|find 'abc' 0"));
        shell.window->setFindResult(0, 0);
        QVERIFY(shows(QStringLiteral("No results")));

        shell.app.calls.clear();
        QTest::keyClick(input, Qt::Key_Escape);
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("find '' 1") }); // clears the highlight
        settle();
        QVERIFY(!bar);

        // Another app: the bar closes without searching in the new page.
        shell.window->openFind();
        bar = shell.window->findChild<FindBar*>();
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

        QSignalSpy places(shell.window.get(), &MainWindow::placementChanged);
        for (int step = 0; step < 20; ++step) { shell.window->resize(1000 + step, 700); }
        QTRY_COMPARE(places.size(), 1); // once, after the last change
        QCOMPARE(places.first().at(0).toRect().size(), QSize(1019, 700));
        QCOMPARE(places.first().at(1).toBool(), false);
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

    void dockShowsCollapsesAndFrees()
    {
        const auto tools = []
        {
            qsizetype count = 0;
            for (const QWidget* widget : QApplication::topLevelWidgets()) { count += widget->windowType() == Qt::Tool; }
            return count;
        };
        const qsizetype before = tools();
        Dock shell;
        DockUi* dock = shell.dock.get();
        QSignalSpy expanded(dock, &DockUi::expandedChanged);
        QCOMPARE(tools(), before); // nothing exists while the dock is off
        QVERIFY(!dock->window());
        FakePage page;
        dock->showPage(&page);
        dock->expand();
        QCOMPARE(tools(), before);

        dock->setActive(true);
        QVERIFY(dock->isExpanded());
        QCOMPARE(expanded.takeFirst().at(0).toBool(), true);
        QWidget* strip = topLevel(Strip);
        QWidget* bubble = topLevel(Bubble);
        QVERIFY(strip && bubble);
        QCOMPARE(dock->window(), bubble);
        QCOMPARE(page.window(), bubble);
        QVERIFY(page.isVisible());
        QVERIFY(strip->windowFlags().testFlags(Qt::WindowStaysOnTopHint | Qt::FramelessWindowHint));
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        QVERIFY(area.contains(strip->geometry()));
        QVERIFY(area.contains(bubble->geometry()));
        QVERIFY(!strip->geometry().intersects(bubble->geometry()));
        settle();
        for (const RailButton* button : strip->findChildren<RailButton*>()) // centred, and clear of the scroll bar
        {
            QCOMPARE(button->mapTo(strip, button->rect().center()).x(), strip->rect().center().x());
        }
        shoot(strip, QStringLiteral("dock-strip"));
        shoot(bubble, QStringLiteral("bubble"));

        shell.app.calls.clear();
        click(railButton(strip, QStringLiteral("slack")));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("select slack") });
        QVERIFY(dock->isExpanded());
        shell.app.calls.clear();
        click(railButton(strip, QStringLiteral("slack"))); // the open app again: put it away
        QVERIFY(!dock->isExpanded());
        QVERIFY(!strip->isVisible() && !bubble->isVisible());
        QCOMPARE(expanded.takeFirst().at(0).toBool(), false);
        QWidget* handle = topLevel(Handle);
        QVERIFY(handle && handle->isVisible());
        QCOMPARE(handle->size(), QSize(18, 112));
        shoot(handle, QStringLiteral("dock-handle"));
        click(handle);
        QVERIFY(dock->isExpanded());
        QVERIFY(!handle->isVisible());

        // Alt+F4 on any of them does nothing.
        QVERIFY(!strip->close());
        QVERIFY(!bubble->close());
        QTest::keyClick(bubble, Qt::Key_Escape);
        QVERIFY(!dock->isExpanded());
        dock->expand();

        dock->setActive(false);
        QVERIFY(!page.parentWidget()); // at once, so the full window can have it
        settle();
        QCOMPARE(tools(), before);

        // The dock dies while its closed windows still wait to be deleted.
        {
            Application app;
            std::unique_ptr<DockUi> brief(DockUi::create(app, nullptr));
            brief->setActive(true);
            QPointer<QWidget> waiting = topLevel(Bubble);
            brief->setActive(false);
            brief.reset();
            QVERIFY(waiting);
            QTest::keyClick(waiting, Qt::Key_Escape);
            settle();
            QVERIFY(!waiting);
        }

        dock->showPage(&page);
        dock->setActive(true);
        shell.app.hosts.clear();
        shell.dock.reset(); // destroyed while active
        QVERIFY(!page.parentWidget());
        QCOMPARE(tools(), before);
    }

    void dockButtonsAndCorner()
    {
        Dock shell;
        DockUi* dock = shell.dock.get();
        dock->setActive(true);
        QWidget* strip = topLevel(Strip);
        QWidget* bubble = topLevel(Bubble);
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        QVERIFY(strip->x() < area.center().x());
        click(buttonNamed(strip, QStringLiteral("Move dock to next corner")));
        QCOMPARE(shell.app.snapshot.settings.dockCorner, DockCorner::BottomRight);
        QVERIFY(strip->x() > area.center().x());
        QVERIFY(bubble->geometry().right() < strip->x());
        shoot(strip, QStringLiteral("dock-strip-right"));
        click(buttonNamed(strip, QStringLiteral("Move dock to next corner")));
        QCOMPARE(shell.app.snapshot.settings.dockCorner, DockCorner::TopRight);
        QVERIFY(strip->y() < area.center().y());

        dock->showStatus(QStringLiteral("Couldn't reload"), Tone::Error);
        QCOMPARE(bubble->findChild<StatusPill*>()->text(), QStringLiteral("Couldn't reload"));
        dock->openFind();
        QVERIFY(bubble->findChild<FindBar*>());
        shell.app.calls.clear();
        QTest::keyClick(bubble->findChild<FindBar*>(), Qt::Key_Escape); // closes the find bar only
        QVERIFY(dock->isExpanded());

        // The editor needs the bubble.
        dock->collapse();
        dock->editService(QStringLiteral("app-1"));
        QVERIFY(dock->isExpanded());
        QPointer<ServiceDialog> dialog = bubble->findChild<ServiceDialog*>();
        QVERIFY(dialog);

        // "Open full app" switches the dock off from inside its own button.
        dialog->close();
        settle();
        shell.app.onCall = [&](const QString& call) { if (call == QLatin1String("full")) { dock->setActive(false); } };
        click(buttonNamed(strip, QStringLiteral("Open full app")));
        settle();
        QVERIFY(!topLevel(Strip) && !topLevel(Bubble));
        dock->setActive(true);
        click(buttonNamed(topLevel(Bubble), QStringLiteral("Open full app")));
        settle();
        QVERIFY(!topLevel(Bubble));
    }

    void bubbleResizesFromItsFreeEdges()
    {
        Dock shell;
        shell.app.snapshot.settings.bubbleSize = QSize(560, 520);
        shell.app.draw();
        DockUi* dock = shell.dock.get();
        dock->setActive(true);
        QWidget* bubble = topLevel(Bubble);
        const QRect before = bubble->geometry();
        QSignalSpy resized(dock, &DockUi::bubbleResized);
        // Bottom left dock: the right and the top edge move, the other two stay.
        const QPoint edge(bubble->width() - 2, bubble->height() / 2);
        QTest::mousePress(bubble, Qt::LeftButton, {}, edge);
        QTest::mouseMove(bubble, edge + QPoint(30, 0));
        shell.app.draw(); // a title change in the middle of the drag must not snap it back
        QVERIFY(bubble->width() > before.width());
        QCOMPARE(resized.size(), 0);
        QTest::mouseRelease(bubble, Qt::LeftButton, {}, QPoint(bubble->width() - 2, edge.y()));
        QCOMPARE(resized.size(), 1);
        QCOMPARE(resized.first().at(0).toSize(), bubble->size());
        QCOMPARE(bubble->geometry().bottomLeft(), before.bottomLeft());

        const QSize now = bubble->size();
        QTest::mousePress(bubble, Qt::LeftButton, {}, QPoint(0, bubble->height() / 2)); // the anchored side
        QTest::mouseMove(bubble, QPoint(50, bubble->height() / 2));
        QTest::mouseRelease(bubble, Qt::LeftButton, {}, QPoint(50, bubble->height() / 2));
        QCOMPARE(bubble->size(), now);
        QCOMPARE(resized.size(), 1);
    }

    void dockStaysUntilItIsPutAway()
    {
        Dock shell;
        DockUi* dock = shell.dock.get();
        FakePage page;
        dock->showPage(&page);
        dock->setActive(true);
        QWidget* bubble = topLevel(Bubble);
        QVERIFY(QTest::qWaitForWindowActive(bubble));
        QWidget other; // one of our own windows
        other.show();
        other.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QTest::qWait(250);
        QVERIFY(dock->isExpanded());
        other.hide();

        // Another program comes to the front: a file dialog of the browser's process, or whatever the user clicked. Then
        // no window here has the focus, as when one that had it is destroyed.
        {
            QWindow stranger;
            stranger.show();
            stranger.requestActivate();
            QTRY_COMPARE(QGuiApplication::focusWindow(), &stranger);
        }
        QTRY_VERIFY(!QGuiApplication::focusWindow());
        emit qGuiApp->focusWindowChanged(nullptr);
        QTest::qWait(400);
        QVERIFY(dock->isExpanded());
        QVERIFY(topLevel(Strip)->isVisible());

        // Escape in the page is the page's: it closes a menu there. Anywhere else it puts the dock away.
        bubble->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(bubble));
        page.setFocus();
        QTRY_VERIFY(page.hasFocus());
        QTest::keyClick(&page, Qt::Key_Escape);
        QVERIFY(dock->isExpanded());
        QAbstractButton* reload = buttonNamed(bubble, QStringLiteral("Reload"));
        reload->setFocus();
        QTest::keyClick(reload, Qt::Key_Escape);
        QVERIFY(!dock->isExpanded());
        dock->showPage(nullptr);
    }

    void popupOwnsItsView()
    {
        bool destroyed = false;
        auto view = std::make_unique<FakeView>(&destroyed);
        FakeView* raw = view.get();
        QPointer<PopupWindow> popup = new PopupWindow(std::move(view), QStringLiteral("Gmail"), QIcon(), QRect(40, 60, 500, 400));
        QSignalSpy closed(popup, &PopupWindow::closed);
        QCOMPARE(popup->view(), raw);
        // Without an address our own words come first, whatever the page writes into the title.
        QCOMPARE(popup->windowTitle(), QStringLiteral("No address, opened by Gmail"));
        raw->setTitle(QStringLiteral("accounts.google.com — Sign in - Google Accounts"));
        QCOMPARE(popup->windowTitle(), QStringLiteral("No address, opened by Gmail — accounts.google.com — Sign in - Google Accounts"));
        raw->load(QUrl(QStringLiteral("about:blank")));
        QVERIFY(popup->windowTitle().startsWith(QStringLiteral("No address, opened by Gmail — ")));
        raw->load(QUrl(QStringLiteral("https://accounts.google.com/signin?x=1")));
        raw->setTitle(QStringLiteral("Sign in\u202E - paypal.com"));
        QCOMPARE(popup->windowTitle(), QStringLiteral("accounts.google.com — Sign in - paypal.com — Gmail"));
        raw->load(QUrl(QStringLiteral("http://login.example/")));
        QVERIFY(popup->windowTitle().startsWith(QStringLiteral("Not secure: login.example — ")));
        raw->load(QUrl(QStringLiteral("https://") + QStringLiteral("accounts.google.com.").repeated(4) + QStringLiteral("evil.example/")));
        QVERIFY(popup->windowTitle().section(QStringLiteral(" — "), 0, 0).endsWith(QStringLiteral("evil.example")));
        popup->show();
        QVERIFY(QTest::qWaitForWindowExposed(popup));
        shoot(popup, QStringLiteral("popup"));
        popup->close();
        QCOMPARE(closed.size(), 1);
        settle();
        QVERIFY(!popup);
        QVERIFY(destroyed);
        QCOMPARE(closed.size(), 1);

        // Deleted by its owner, and closed because the page crashed.
        destroyed = false;
        popup = new PopupWindow(std::make_unique<FakeView>(&destroyed), QStringLiteral("Gmail"), QIcon(), QRect(0, 0, 400, 400));
        QSignalSpy closedByDelete(popup, &PopupWindow::closed);
        delete popup;
        QVERIFY(destroyed);
        QCOMPARE(closedByDelete.size(), 1);
        destroyed = false;
        popup = new PopupWindow(std::make_unique<FakeView>(&destroyed), QStringLiteral("Gmail"), QIcon(), QRect(0, 0, 400, 400));
        popup->show();
        emit popup->view()->rendererGone(QStringLiteral("crashed"));
        settle();
        QVERIFY(!popup);
        QVERIFY(destroyed);
    }

    void iconsAreBoundedAndConfined()
    {
        QTemporaryDir folder;
        QVERIFY(QDir(folder.path()).mkdir(QStringLiteral("icons")));
        const QString icons = folder.filePath(QStringLiteral("icons"));
        QImage image(300, 100, QImage::Format_RGB32);
        image.fill(Qt::magenta);
        QVERIFY(image.save(icons + QStringLiteral("/mine.png")));
        QVERIFY(image.save(folder.filePath(QStringLiteral("outside.png"))));

        Service service;
        service.name = QStringLiteral("Zed");
        const auto centre = [&](const QString& icon)
        {
            service.icon = icon;
            const QImage drawn = serviceIcon(service, icons).pixmap(QSize(32, 32), 1.0).toImage();
            return drawn.isNull() ? QColor() : drawn.pixelColor(5, 16);
        };
        QCOMPARE(centre(QStringLiteral("mine.png")), QColor(Qt::magenta));
        for (const QString& bad : { QStringLiteral("../outside.png"), folder.filePath(QStringLiteral("outside.png")),
                                    QStringLiteral("gone.png"), QStringLiteral("builtin:../icon"), QString() })
        {
            const QColor color = centre(bad); // a letter tile, not that picture and not nothing
            QVERIFY2(color.isValid() && color.alpha() == 255 && color != QColor(Qt::magenta), qPrintable(bad));
        }
        QVERIFY(centre(QStringLiteral("builtin:gmail")).isValid());

        // Not a picture, whatever it is called.
        QFile fake(icons + QStringLiteral("/fake.png"));
        QVERIFY(fake.open(QIODevice::WriteOnly));
        fake.write("%PDF-1.7 not a picture");
        fake.close();
        QVERIFY(loadPicture(fake.fileName(), 32).isNull());
        QVERIFY(QPixmapCache::cacheLimit() <= 10240);
    }

    void pictures()
    {
        if (qEnvironmentVariableIsEmpty("COMMSHUB_SHOTS")) { QSKIP("COMMSHUB_SHOTS is not set."); }
        Shell shell;
        FakePage page;
        shell.window->showPage(&page);
        shell.window->showStatus(QStringLiteral("Saved Gmail."), Tone::Info);
        shoot(shell.window.get(), QStringLiteral("main"));
        auto* sidebar = shell.window->findChild<Sidebar*>();
        QPixmap whole(sidebar->widget()->size());
        whole.fill(QColor(0x0b, 0x13, 0x20));
        sidebar->widget()->render(&whole, QPoint(), QRegion(), QWidget::DrawChildren);
        QVERIFY(whole.save(QDir(qEnvironmentVariable("COMMSHUB_SHOTS")).filePath(QStringLiteral("sidebar.png"))));
        shell.window->resize(800, 560);
        shoot(shell.window.get(), QStringLiteral("small"));
        shell.window->showPage(nullptr);
    }
};

QTEST_MAIN(TestUiShell)
#include "tst_ui_shell.moc"
