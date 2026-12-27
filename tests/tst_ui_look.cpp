/**
 * @file tst_ui_look.cpp
 * @brief Themes: the table, light and dark, switching while everything is open, and pictures of every window.
 */
#include "boxes/Box.h"
#include "ui/Motion.h"
#include "ui/controls/Text.h"
#include "ui/dialogs/Questions.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/window/Messages.h"
#include "ui_driver.h"

#include <QAbstractAnimation>
#include <QContextMenuEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPixmapCache>
#include <QScrollBar>

#include <cmath>

using namespace driver;

namespace
{

/** Another look for the tests: other colours and measures, one shape and one view of its own, and it counts itself. */
class Probe : public Theme
{
public:
    static inline int alive = 0;

    explicit Probe(const Setting& setting) : Theme(setting)
    {
        ++alive;
        m_colours = { .frame = 0x204060, .group = 0x305070, .chosen = 0x406080, .picked = 0x406080, .field = 0x102030, .ink = 0xffffff, .quiet = 0xd0d8e0, .value = 0xffffff, .onInk = 0x102030,
                      .key = 0x406080, .keyOver = 0x507090, .keyDown = 0x6080a0, .over = 0x355575, .thumb = 0x507090, .track = 0x406080, .off = 0x506070, .offKnob = 0xa0b0c0,
                      .red = 0xc02020, .onRed = 0xffffff, .alarm = 0xc02020, .onAlarm = 0xffffff, .bad = 0xffb0b0, .closeOver = 0xc02020 };
        m_measures.titleBar = 40;
        m_measures.rail = 64;
        m_measures.panel = 380;
    }
    ~Probe() override { --alive; }

    class Panel : public PanelView
    {
    public:
        explicit Panel(QWidget* parent) : PanelView(parent) {}
        void render(const panel::Content& content) override { items = content.sections.size(); }
        int scrollPosition() const override { return position; }
        void setScrollPosition(int next) override { position = next; }
        QString focusedItem() const override { return {}; }
        void focusItem(const QString&) override {}
        bool isNameInSight() const override { return false; }
        qsizetype items = 0;
        int position = 0;
    };
    std::unique_ptr<PanelView> createPanel(QWidget* parent) const override { return std::make_unique<Panel>(parent); }
};

std::unique_ptr<Theme> createProbe(const Theme::Setting& setting) { return std::make_unique<Probe>(setting); }

double luminance(const QColor& colour)
{
    const auto part = [](double value) { return value <= 0.03928 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4); };
    return 0.2126 * part(colour.redF()) + 0.7152 * part(colour.greenF()) + 0.0722 * part(colour.blueF());
}

double contrast(const QColor& a, const QColor& b)
{
    const double one = luminance(a) + 0.05;
    const double two = luminance(b) + 0.05;
    return std::max(one, two) / std::min(one, two);
}

} // namespace

class TestUiLook : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<ThemeHost> m_host;
    double m_scale = 1.0;

    void use(Appearance appearance, const QString& theme = QStringLiteral("soft"))
    {
        Settings settings;
        settings.appearance = appearance;
        settings.theme = theme;
        m_host->apply(settings);
    }

private slots:
    void initTestCase()
    {
        std::vector<ThemeEntry> themes = ThemeHost::table();
        themes.push_back({ QStringLiteral("probe"), QStringLiteral("Probe"), &createProbe });
        m_host = std::make_unique<ThemeHost>([this] { return m_scale; }, themes);
    }
    void init()
    {
        m_scale = 1.0;
        motion::setReduced(false);
        use(Appearance::Light);
    }
    void cleanup() { expectNoWindows(); }
    void cleanupTestCase()
    {
        m_host.reset();
        QCOMPARE(Probe::alive, 0);
    }

    void theTableIsSound()
    {
        QStringList ids;
        for (const ThemeEntry& entry : ThemeHost::table())
        {
            ids.append(entry.id);
            QVERIFY(!entry.name.isEmpty());
        }
        QCOMPARE(ids.first(), Settings().theme); // The default of the settings file.
        QCOMPARE(ids.removeDuplicates(), 0);
        use(Appearance::Light, QStringLiteral("a theme of tomorrow"));
        QCOMPARE(m_host->themeId(), ids.first());
    }

    void textCanBeRead_data() { pictures_data(); }
    void textCanBeRead()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        use(appearance, theme);
        const Colours& c = theme::colours();
        const auto on = [](const QColor& ground, const QColor& over) { return theme::mix(ground, QColor(over.rgb()), over.alphaF()); };
        for (const QColor& ground : { c.frame, c.group, c.chosen, c.field, on(c.frame, c.key), on(c.group, c.key), on(c.group, c.keyDown), on(c.frame, c.over) })
        {
            QVERIFY2(contrast(c.ink, ground) >= 4.5, qPrintable(ground.name()));
        }
        for (const QColor& ground : { c.frame, c.group, c.chosen, c.field }) { QVERIFY2(contrast(c.quiet, ground) >= 4.5, qPrintable(ground.name())); }
        for (const QColor& ground : { c.frame, c.group, c.chosen }) { QVERIFY2(contrast(c.bad, ground) >= 4.5, qPrintable(ground.name())); }
        QVERIFY(contrast(c.onRed, c.red) >= 4.5);
        QVERIFY(contrast(c.onAlarm, c.alarm) >= 4.5);
        QVERIFY(contrast(c.onInk, c.ink) >= 4.5);
        // What Qt draws itself follows as well.
        QCOMPARE(QApplication::palette().color(QPalette::WindowText), c.ink);
        QVERIFY(!qApp->styleSheet().contains(u'@'));
    }

    void aSwitchKeepsWhatTheUserHas()
    {
        Shell shell(true, { 1100, 640 });
        MainWindow* window = shell.window.get();
        FakePage page;
        window->showPage(&page);
        for (int index = 0; index < 8; ++index)
        {
            shell.app.snapshot.services.append(preview::row(QStringLiteral("x%1").arg(index), QStringLiteral("Extra"), QStringLiteral("https://x.example/"),
                                                            QStringLiteral("builtin:globe"), ServiceStatus::Idle));
        }
        shell.app.draw();
        window->openFind();
        QTest::keyClicks(window->focusWidget(), QStringLiteral("swap"));
        int accepted = 0;
        window->showStatus(QStringLiteral("Offer"), Tone::Error, { QStringLiteral("Take"), [&] { ++accepted; } });
        QTest::qWait(300);
        const auto scrollOf = [&](QWidget* view) { return view->findChild<QScrollArea*>()->verticalScrollBar(); };
        scrollOf(window->findChild<PanelView*>())->setValue(333);
        scrollOf(window->findChild<RailView*>())->setValue(48);
        window->editService(QStringLiteral("app-1"));
        auto* dialog = window->findChild<ServiceDialog*>();
        const auto name = [&] { return dialog->findChildren<QLineEdit*>().at(0); };
        const auto address = [&] { return dialog->findChildren<QLineEdit*>().at(1); };
        name()->setFocus();
        name()->selectAll();
        QTest::keyClicks(name(), QStringLiteral("Our wiki"));
        name()->setCursorPosition(3);
        QTest::keyClicks(address(), QStringLiteral("page"));

        QList<QPointer<QWidget>> old;
        for (QWidget* view : { static_cast<QWidget*>(window->findChild<PanelView*>()), static_cast<QWidget*>(window->findChild<RailView*>()),
                               static_cast<QWidget*>(window->findChild<TitleBarView*>()), static_cast<QWidget*>(window->findChild<FindBarView*>()),
                               static_cast<QWidget*>(dialog->findChild<AppFormView*>()) })
        {
            QVERIFY(view);
            old.append(view);
        }
        const auto lives = [&] { return std::ranges::any_of(old, [](const QPointer<QWidget>& view) { return !view.isNull(); }); };
        const QString typed = address()->text();
        use(Appearance::Dark);
        QVERIFY(!lives()); // Gone, not hidden, when the call returns.
        QVERIFY(page.isVisible() && page.window() == window);
        QCOMPARE(scrollOf(window->findChild<PanelView*>())->value(), 333);
        QCOMPARE(scrollOf(window->findChild<RailView*>())->value(), 48);
        QCOMPARE(window->findChild<FindBarView*>()->text(), QStringLiteral("swap"));
        QVERIFY(dialog->isVisible());
        QCOMPARE(name()->text(), QStringLiteral("Our wiki"));
        QCOMPARE(name()->cursorPosition(), 3);
        QCOMPARE(address()->text(), typed);
        QCOMPARE(window->findChild<Messages*>()->text(), QStringLiteral("Offer"));
        click(buttonNamed(window, QStringLiteral("Take")));
        QCOMPARE(accepted, 1);
        QCOMPARE(window->grab().toImage().pixelColor(window->width() / 2, 2), theme::colours().frame);

        // A theme with a panel of its own, other measures, and back.
        const QRect before = page.geometry().translated(page.mapTo(window, QPoint()));
        use(Appearance::Dark, QStringLiteral("probe"));
        QCOMPARE(Probe::alive, 1);
        QVERIFY(dynamic_cast<Probe::Panel*>(window->findChild<PanelView*>()));
        QVERIFY(dynamic_cast<Probe::Panel*>(window->findChild<PanelView*>())->items == 3);
        QCOMPARE(page.mapTo(window, QPoint()).x(), 64 + 380);
        QCOMPARE(window->grab().toImage().pixelColor(window->width() / 2, 2), QColor(0x20, 0x40, 0x60));
        use(Appearance::Dark);
        QCOMPARE(Probe::alive, 0);
        QCOMPARE(page.geometry().translated(page.mapTo(window, QPoint())), before);
        dialog->reject();
        window->showPage(nullptr);
    }

    void switchingLeavesNothingBehind()
    {
        Shell shell;
        Dock dock;
        dock.dock->setActive(true);
        shell.window->editService(QStringLiteral("app-1"));
        shell.window->showPlaceholder({ .title = QStringLiteral("Opening"), .busy = true });
        shell.window->openFind();
        const auto round = [&]
        {
            use(Appearance::Dark);
            use(Appearance::Light, QStringLiteral("probe"));
            use(Appearance::Light);
            settle();
        };
        round();
        const qsizetype objects = shell.window->findChildren<QObject*>().size();
        const qsizetype widgets = QApplication::allWidgets().size();
        for (int index = 0; index < 10; ++index) { round(); }
        QCOMPARE(shell.window->findChildren<QObject*>().size(), objects);
        QCOMPARE(QApplication::allWidgets().size(), widgets);
        QCOMPARE(Probe::alive, 0);
        shell.window->findChild<ServiceDialog*>()->reject();
    }

    void aClickInThePanelMayReplaceThePanel()
    {
        Shell shell;
        shell.app.snapshot.settings.appearance = Appearance::Light;
        shell.app.draw();
        shell.app.onCall = [&](const QString& call) { if (call == QLatin1String("settings")) { m_host->applyLater(shell.app.snapshot.settings); } };
        const auto choose = [&](const char* id, const char* option)
        {
            PanelRow* choice = row(shell.window.get(), QString::fromLatin1(id));
            QVERIFY(choice);
            QAbstractButton* head = choice->findChild<QAbstractButton*>();
            click(head);
            QTest::qWait(300);
            for (QAbstractButton* button : choice->findChildren<QAbstractButton*>())
            {
                if (button != head && button->text() == QLatin1String(option)) { click(button); return; }
            }
            QFAIL(option);
        };
        choose("settings.colours", "Dark");
        QTRY_VERIFY(m_host->theme().setting().dark);
        choose("settings.theme", "Probe");
        QTRY_COMPARE(m_host->themeId(), QStringLiteral("probe"));
        settle();
        shell.app.onCall = {};
    }

    void theDockChangesToo()
    {
        Dock shell;
        FakePage page;
        shell.dock->showPage(&page);
        shell.dock->setActive(true);
        const QSize strip = topLevel(Strip)->size();
        use(Appearance::Dark);
        QVERIFY(page.isVisible());
        QCOMPARE(topLevel(Bubble)->grab().toImage().pixelColor(topLevel(Bubble)->width() / 2, 2), theme::colours().frame);
        QCOMPARE(topLevel(Strip)->size(), strip);
        QCOMPARE(railOrder(topLevel(Strip)).size(), 6);
        shell.dock->showPage(nullptr);
    }

    void everythingGrowsWithTheText_data() { pictures_data(); }
    void everythingGrowsWithTheText()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(appearance, theme);
            QCOMPARE(m_host->theme().setting().textScale, scale);
            Shell shell(true, { 1400, 820 });
            QTest::qWait(300);
            shoot(shell.window.get(), theme + QStringLiteral("-text-%1").arg(int(scale * 100)));
            for (const auto* button : shell.window->findChildren<QPushButton*>())
            {
                if (button->isVisible() && !button->text().isEmpty()) { QVERIFY2(button->width() >= button->minimumSizeHint().width(), qPrintable(button->accessibleName() + button->text())); }
            }
            for (const PanelRow* one : shell.window->findChildren<PanelRow*>())
            {
                QVERIFY2(!one->isVisible() || one->height() >= one->heightForWidth(one->width()), qPrintable(one->item().id));
            }
            for (const Label* label : shell.window->findChildren<Label*>())
            {
                if (!label->isVisible()) { continue; }
                QVERIFY2(label->height() >= label->heightForWidth(label->width()), qPrintable(label->text()));
                QVERIFY2(label->geometry().right() <= label->parentWidget()->width(), qPrintable(label->text()));
            }
        }
    }

    /** With larger text the panel is wider, so a window that had room for both may be a narrow one. */
    void narrowDependsOnTheText()
    {
        for (const auto& [scale, open] : { std::pair(1.0, true), std::pair(1.25, false) })
        {
            m_scale = scale;
            use(Appearance::Dark);
            Shell shell(true, { 1100, 700 });
            QTest::qWait(300);
            QCOMPARE(shell.window->isSidebarOpen(), open);
        }
    }

    void reducedMotionArrivesAtOnce()
    {
        motion::setReduced(true);
        Shell shell;
        shell.app.snapshot.services.last().state.status = ServiceStatus::Idle;
        shell.app.draw();
        FakePage page;
        shell.window->showPage(&page);
        settle();
        const auto still = [&]
        {
            return std::ranges::none_of(shell.window->findChildren<QAbstractAnimation*>(), [](const QAbstractAnimation* one) { return one->state() != QAbstractAnimation::Stopped; });
        };
        const int narrow = page.width();
        shell.window->toggleSidebar();
        QVERIFY(still());
        QVERIFY(page.width() > narrow + 200);
        shell.window->toggleSidebar();
        QCOMPARE(page.width(), narrow);
        shell.window->openFind();
        QVERIFY(still());
        shell.window->showPlaceholder({ .title = QStringLiteral("Opening Gmail"), .busy = true });
        QVERIFY(still());
        shell.window->showPage(nullptr);
    }

    void pictures_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<Appearance>("appearance");
        for (const ThemeEntry& entry : ThemeHost::table())
        {
            QTest::newRow(qPrintable(entry.id + QStringLiteral("-light"))) << entry.id << Appearance::Light;
            QTest::newRow(qPrintable(entry.id + QStringLiteral("-dark"))) << entry.id << Appearance::Dark;
        }
    }

    /** The same views as the designed pictures, under the same names. */
    void pictures()
    {
        if (qEnvironmentVariableIsEmpty("COMMSHUB_SHOTS")) { QSKIP("COMMSHUB_SHOTS is not set."); }
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        use(appearance, theme);
        const QString folder = QString::fromLatin1(QTest::currentDataTag());
        QVERIFY(QDir(qEnvironmentVariable("COMMSHUB_SHOTS")).mkpath(folder));
        const auto save = [&](QWidget* widget, const char* name) { shoot(widget, folder + u'/' + QString::fromLatin1(name)); };
        FakePage page;
        {
            Shell shell(true, { 1440, 900 }, preview::mockup());
            shell.app.snapshot.settings.appearance = appearance;
            shell.app.draw();
            MainWindow* window = shell.window.get();
            window->showPage(&page);
            save(window, "01-main");
            for (QScrollArea* area : window->findChildren<QScrollArea*>()) { area->verticalScrollBar()->setValue(100000); }
            save(window, "03-settings-bottom");
            window->toggleSidebar();
            save(window, "02-collapsed");
            window->openFind();
            QTest::keyClicks(window->focusWidget(), QStringLiteral("swap"));
            window->setFindResult(2, 7);
            save(window, "04-find");
            QTest::keyClick(window->focusWidget(), Qt::Key_Escape);
            window->showStatus(QStringLiteral("Slack is asleep. No alerts until you open it."), Tone::Info);
            save(window, "09-status");
            const Service& gmail = shell.app.snapshot.services[0].service;
            window->showPlaceholder({ .title = QStringLiteral("Gmail didn't load"), .body = QStringLiteral("Check your connection, then try again."),
                                      .offer = PagePlaceholder::Offer::Retry, .error = QStringLiteral("net::ERR_NAME_NOT_RESOLVED"),
                                      .address = QStringLiteral("mail.google.com"), .service = gmail });
            save(window, "07-failed");
            window->showPlaceholder({ .title = QStringLiteral("Waking Gmail"), .body = QStringLiteral("mail.google.com"), .busy = true, .service = gmail });
            save(window, "15-waking");
            window->editService(QString());
            save(window->findChild<ServiceDialog*>(), "05-add-app");
            window->findChild<ServiceDialog*>()->reject();
            settle();
            window->editService(QStringLiteral("gmail"));
            save(window->findChild<ServiceDialog*>(), "06-edit-app");
            window->findChild<ServiceDialog*>()->reject();
            askToRemove(window, shell.app, gmail);
            save(window->findChild<Box*>(), "16-remove");
            window->findChild<Box*>()->reject();
            settle();
            AppTile* slack = tile(window, QStringLiteral("slack"));
            QContextMenuEvent press(QContextMenuEvent::Mouse, QPoint(20, 20), slack->mapToGlobal(QPoint(20, 20)));
            QApplication::sendEvent(slack, &press);
            QVERIFY(QApplication::activePopupWidget());
            save(QApplication::activePopupWidget(), "17-menu");
            QApplication::activePopupWidget()->close();
            window->showPage(&page);
            window->move(0, 0);
            QWidget* tip = showTip(tile(window, QStringLiteral("tasks")));
            QVERIFY(tip);
            shootScreen({ window, tip }, folder + QStringLiteral("/13-tooltip"));
            tip = showTip(buttonNamed(window, QStringLiteral("Find in page")));
            QVERIFY(tip);
            shootScreen({ window, tip }, folder + QStringLiteral("/18-tooltip-below"));
            QToolTip::hideText();
            Box question(QStringLiteral("Gmail"), QStringLiteral("Gmail wants to use the camera"),
                         QStringLiteral("The page at mail.google.com asks for it. You can change this later under \"What sites may do\"."),
                         { QStringLiteral("Not now"), QStringLiteral("Allow"), QStringLiteral("Block") }, window);
            question.setWarning();
            question.open();
            shootScreen({ window, &question }, folder + QStringLiteral("/19-question"));
            QTest::keyClick(&question, Qt::Key_Tab);
            save(&question, "20-question-focus");
            question.reject();
            shell.app.snapshot.settings.sidebarCollapsed = false;
            shell.app.draw();
            window->resize(900, 700);
            save(window, "14-narrow");
            window->showPage(nullptr);
            for (ServiceRow& entry : shell.app.snapshot.services) { entry.service.enabled = false; }
            shell.app.snapshot.activeId.clear();
            shell.app.draw();
            save(window, "10-empty");
        }
        HubSnapshot docked = preview::mockup();
        docked.settings.dockHeight = 520;
        Dock dock(docked);
        dock.dock->showPage(&page);
        dock.dock->setActive(true);
        const QWidgetList all = QApplication::topLevelWidgets();
        const auto edge = std::ranges::find_if(all, [](const QWidget* one) { return one->objectName() == QLatin1String("bubbleEdge"); });
        QVERIFY(edge != all.end());
        shootScreen({ *edge, topLevel(Strip), topLevel(Bubble) }, folder + QStringLiteral("/11-dock"));
        save(topLevel(Strip), "11-strip");
        save(topLevel(Bubble), "12-bubble");
        dock.dock->collapse();
        save(topLevel(Handle), "13-trigger");
        dock.dock->showPage(nullptr);
    }

    void windowPictures_data() { pictures_data(); }
    /** The window's own parts in their other states: messages, waking, many apps, pointer and keyboard, larger text. */
    void windowPictures()
    {
        if (qEnvironmentVariableIsEmpty("COMMSHUB_SHOTS")) { QSKIP("COMMSHUB_SHOTS is not set."); }
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        const QString folder = QString::fromLatin1(QTest::currentDataTag());
        QVERIFY(QDir(qEnvironmentVariable("COMMSHUB_SHOTS")).mkpath(folder));
        const auto save = [&](MainWindow* window, const char* name) { shoot(window, folder + QStringLiteral("/w-") + QString::fromLatin1(name)); };
        const auto point = [](QWidget* widget) { QTest::mouseMove(widget->window()->windowHandle(), widget->mapTo(widget->window(), widget->rect().center())); };
        const auto away = [](QWidget* window) { QTest::mouseMove(window->windowHandle(), QPoint(window->width() / 2, 4)); };
        const QString full = QStringLiteral("The file couldn't be saved: the disk is full.");
        FakePage page;
        const auto shell = [&](bool panel, QSize size, const HubSnapshot& snapshot)
        {
            auto made = std::make_unique<Shell>(panel, size, snapshot);
            made->window->showPage(&page);
            made->window->activateWindow();
            return made;
        };
        for (const double scale : { 1.0, 1.25 })
        {
            m_scale = scale;
            use(appearance, theme);
            for (const bool panel : { true, false })
            {
                const std::unique_ptr<Shell> one = shell(panel, { 1440, 900 }, preview::mockup());
                MainWindow* window = one->window.get();
                if (scale > 1.0)
                {
                    save(window, panel ? "text125" : "text125-closed");
                    window->showStatus(full, Tone::Error);
                    save(window, panel ? "text125-error" : "text125-error-closed");
                    continue;
                }
                save(window, panel ? "main" : "closed");
                window->showStatus(full, Tone::Error);
                save(window, panel ? "error-open" : "error");
                window->findChild<Messages*>()->dismiss();
                if (!panel)
                {
                    window->showStatus(QStringLiteral("Messenger is asleep. No alerts until you open it."), Tone::Info);
                    save(window, "info-closed");
                    continue;
                }
                window->showStatus(QStringLiteral("Comms Hub can't reach the update server: the certificate of updates.example.com is not valid before the first of January, so nothing was "
                                                  "downloaded and the present version stays as it is. Try again later or open the release page."), Tone::Error);
                save(window, "long");
                window->findChild<Messages*>()->dismiss();
                window->openFind();
                save(window, "find-empty");
                QTest::keyClicks(window->focusWidget(), QStringLiteral("swap"));
                window->setFindResult(2, 7);
                save(window, "find");
                window->setFindResult(0, 0);
                save(window, "find-none");
                QTest::keyClick(window->focusWidget(), Qt::Key_Escape);
                const Service& gmail = one->app.snapshot.services[0].service;
                window->showPlaceholder({ .title = QStringLiteral("Waking Gmail"), .body = QStringLiteral("mail.google.com"), .busy = true, .service = gmail });
                save(window, "waking");
                window->showPlaceholder({ .title = QStringLiteral("Gmail didn't load"), .body = QStringLiteral("Check your connection, then try again."),
                                          .offer = PagePlaceholder::Offer::Retry, .error = QStringLiteral("net::ERR_NAME_NOT_RESOLVED"),
                                          .address = QStringLiteral("mail.google.com"), .service = gmail });
                save(window, "failed-code");
                window->showPage(&page);
                for (const auto& [name, widget] : std::initializer_list<std::pair<const char*, QWidget*>> {
                         { "hover-tile", tile(window, QStringLiteral("calendar")) }, { "hover-rest", tile(window, QStringLiteral("tasks")) },
                         { "hover-nav", buttonNamed(window->findChild<TitleBarView*>(), QStringLiteral("Reload")) }, { "hover-dock", buttonNamed(window, QStringLiteral("Dock mode")) },
                         { "hover-close", buttonNamed(window, QStringLiteral("Close")) }, { "hover-add", buttonNamed(window, QStringLiteral("Add an app")) } })
                {
                    point(widget);
                    save(window, name);
                }
                away(window);
                for (const auto& [name, widget] : std::initializer_list<std::pair<const char*, QWidget*>> {
                         { "focus-tile", tile(window, QStringLiteral("calendar")) }, { "focus-nav", buttonNamed(window, QStringLiteral("Back")) },
                         { "focus-dock", buttonNamed(window, QStringLiteral("Dock mode")) }, { "focus-gear", buttonNamed(window, QStringLiteral("Close the settings")) } })
                {
                    widget->setFocus(Qt::TabFocusReason);
                    save(window, name);
                }
                window->showMaximized();
                save(window, "maximized");
            }
            if (scale > 1.0) { continue; }
            HubSnapshot many = preview::mockup();
            const int counts[] = { 7, 0, 0, 0, 128, 0, 0, 0, 41, 0, 0, 0, 3, 0, 0, 0, 12, 0 };
            for (int index = 0; index < int(std::size(counts)); ++index)
            {
                ServiceRow extra = preview::row(QStringLiteral("x%1").arg(index), QStringLiteral("Extra"), QStringLiteral("https://x.example/"), QStringLiteral("builtin:globe"),
                                                index % 5 == 1 || index % 5 == 3 ? ServiceStatus::Sleeping : ServiceStatus::Idle);
                extra.badge = counts[index];
                many.services.append(extra);
            }
            for (const int height : { 900, 520 })
            {
                const std::unique_ptr<Shell> one = shell(true, { 1440, height < 560 ? 560 : height }, many);
                MainWindow* window = one->window.get();
                save(window, height > 600 ? "many" : "many-low");
                QWidget* down = nullptr;
                for (QWidget* widget : window->findChildren<QAbstractButton*>()) { if (widget->isVisible() && widget->accessibleName().startsWith(QStringLiteral("More apps"))) { down = widget; } }
                QVERIFY(down);
                QTest::mouseClick(down, Qt::LeftButton);
                save(window, height > 600 ? "many-mid" : "many-low-mid");
            }
            const std::unique_ptr<Shell> narrow = shell(true, { 900, 700 }, preview::mockup());
            save(narrow->window.get(), "narrow");
            narrow->window->showStatus(full, Tone::Error);
            save(narrow->window.get(), "narrow-msg");
            narrow->window->toggleSidebar();
            save(narrow->window.get(), "narrow-open");
        }
        page.setParent(nullptr);
    }
};

QTEST_MAIN(TestUiLook)
#include "tst_ui_look.moc"
