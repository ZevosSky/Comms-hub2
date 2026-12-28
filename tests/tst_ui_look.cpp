/**
 * @file tst_ui_look.cpp
 * @brief Themes: the table, light and dark, switching while everything is open, and pictures of every window.
 */
#include "boxes/Box.h"
#include "ui/Motion.h"
#include "ui/controls/Rows.h"
#include "ui/controls/Text.h"
#include "ui/dialogs/Questions.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/window/MessageStrip.h"
#include "ui/window/Messages.h"
#include "ui_driver.h"

#include <QAbstractAnimation>
#include <QAbstractButton>
#include <QAccessible>
#include <QContextMenuEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPixmapCache>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QStyleHints>
#include <QTimer>

#include <cmath>

#ifdef __SANITIZE_ADDRESS__
extern "C" std::size_t __sanitizer_get_current_allocated_bytes(); // Its header does not come with every compiler.
#endif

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
        QList<QWidget*> tabStops() const override { return {}; }
        bool isNameInSight() const override { return false; }
        qsizetype items = 0;
        int position = 0;
    };
    std::unique_ptr<PanelView> createPanel(QWidget* parent) const override { return std::make_unique<Panel>(parent); }
};

std::unique_ptr<Theme> createProbe(const Theme::Setting& setting) { return std::make_unique<Probe>(setting); }

struct Count
{
    qsizetype objects = 0;
    qsizetype widgets = 0;
    qint64 bytes = 0;
};

/** On the heap at this moment, as far as this build can tell. */
qint64 allocated()
{
#ifdef __SANITIZE_ADDRESS__
    return qint64(__sanitizer_get_current_allocated_bytes());
#else
    return 0;
#endif
}

} // namespace

class TestUiLook : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<ThemeHost> m_host;
    double m_scale = 1.0;

    void use(Appearance appearance, const QString& theme = ThemeHost::table().front().id)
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
        for (const QColor& ground : { c.frame, c.group, c.chosen, c.picked, c.field, on(c.frame, c.key), on(c.group, c.key), on(c.group, c.keyDown), on(c.frame, c.over) })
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

    /**
     * What can be read, chosen and pressed in the panel does not depend on the theme: the same names for a screen reader,
     * in the same order, and a press on each does the same.
     */
    void everyItemInEveryTheme_data()
    {
        QTest::addColumn<HubSnapshot>("snapshot");
        QTest::newRow("all states") << preview::sample();
        HubSnapshot quiet = preview::mockup();
        quiet.settings.memorySaver = false;
        quiet.settings.notificationsEnabled = false;
        quiet.services[0].service.zoom = 1.5;
        quiet.services[0].service.builtIn = false;
        QTest::newRow("another app") << quiet;
        HubSnapshot none = preview::mockup();
        for (ServiceRow& entry : none.services) { entry.service.enabled = false; }
        none.activeId.clear();
        QTest::newRow("no app") << none;
    }
    void everyItemInEveryTheme()
    {
        QFETCH(HubSnapshot, snapshot);
        QStringList first;
        for (const ThemeEntry& entry : ThemeHost::table())
        {
            use(Appearance::Dark, entry.id);
            Shell shell(true, { 1280, 820 }, snapshot);
            MainWindow* window = shell.window.get();
            // The theme that is chosen is the one thing that differs.
            const auto begin = [&]
            {
                shell.app.snapshot = snapshot;
                shell.app.snapshot.settings.theme = QStringLiteral("probe");
                shell.app.draw();
                shell.app.calls.clear();
            };
            begin();
            QVector<panel::Option> themes;
            for (const ThemeEntry& one : ThemeHost::table()) { themes.append({ one.name, one.id }); }
            panel::Model model(themes);
            model.update(shell.app.snapshot);
            // A list of values has to be opened first; a line of words shows them all.
            const auto controls = [&](const QString& id)
            {
                PanelRow* one = row(window, id);
                const bool choice = one->item().kind == panel::Kind::Choice;
                auto* list = choice ? one->findChild<ChoiceRow*>() : nullptr;
                if (list && !list->findChild<QRadioButton*>()->isVisibleTo(one)) { QTest::keyClick(list->findChild<ShellButton*>(), Qt::Key_Space); }
                QList<QAbstractButton*> found;
                for (QAbstractButton* button : one->findChildren<QAbstractButton*>())
                {
                    if (button->isVisibleTo(one) && (!choice || qobject_cast<QRadioButton*>(button))) { found.append(button); }
                }
                return found;
            };
            const auto nameOf = [](const QAccessibleInterface* one) { return one->text(QAccessible::Name); };
            QStringList said;
            for (const panel::Section& section : model.content().sections)
            {
                for (const panel::Group& group : section.groups)
                {
                    for (const panel::Item& item : group.items)
                    {
                        QVERIFY2(row(window, item.id), qPrintable(item.id));
                        begin();
                        const QList<QAbstractButton*> there = controls(item.id);
                        const auto count = there.size();
                        if (item.kind == panel::Kind::Choice && !item.enabled) // Closed, or in sight and pale.
                        {
                            for (const QAbstractButton* button : there) { QVERIFY(!button->isEnabled()); }
                            said.append(item.id + QStringLiteral(": not now"));
                            continue;
                        }
                        said.append(QStringLiteral("%1: %2, %3 controls").arg(item.id, nameOf(QAccessible::queryAccessibleInterface(row(window, item.id)))).arg(count));
                        for (qsizetype index = 0; index < count; ++index)
                        {
                            begin();
                            QAbstractButton* button = controls(item.id).at(index);
                            const QAccessibleInterface* one = QAccessible::queryAccessibleInterface(button);
                            const QAccessible::State state = one->state();
                            QString line = QStringLiteral("    %1, role %2").arg(nameOf(one)).arg(int(one->role()));
                            if (state.checkable) { line += state.checked ? QStringLiteral(", on") : QStringLiteral(", off"); }
                            if (state.disabled) { line += QStringLiteral(", not now"); }
                            else
                            {
                                button->setFocus(Qt::TabFocusReason);
                                QTest::keyClick(button, Qt::Key_Space);
                                line += QStringLiteral(" -> ") + shell.app.calls.join(QStringLiteral(" | "));
                                const Settings& now = shell.app.snapshot.settings;
                                line += QStringLiteral(" %1 %2 %3 %4").arg(now.theme).arg(int(now.appearance)).arg(now.sleepAfterMinutes).arg(now.dockHeight);
                                for (QDialog* dialog : window->findChildren<QDialog*>())
                                {
                                    line += QStringLiteral(" opens ") + dialog->windowTitle();
                                    dialog->reject();
                                }
                                // The panel takes no key for half a second after "Hide", as its button belongs to the next app then.
                                if (shell.app.calls.join(u' ').startsWith(QLatin1String("enable "))) { QTest::qWait(600); }
                                settle();
                            }
                            said.append(line);
                        }
                    }
                }
            }
            begin();
            settle();
            QStringList texts;                              // Headings, facts and notes: each theme makes them in its own order.
            for (const QLabel* label : window->findChild<PanelView*>()->findChildren<QLabel*>())
            {
                if (label->isVisible()) { texts.append(QStringLiteral("text: ") + nameOf(QAccessible::queryAccessibleInterface(const_cast<QLabel*>(label)))); }
            }
            texts.sort();
            said.append(texts);
            if (first.isEmpty()) { first = said; continue; }
            for (qsizetype line = 0; line < std::min(first.size(), said.size()); ++line) { QCOMPARE(said.at(line), first.at(line)); }
            QCOMPARE(said.size(), first.size());
        }
        if (qEnvironmentVariableIsSet("COMMSHUB_SAY")) { for (const QString& line : first) { qInfo().noquote() << line; } }
    }

    /** Back and forth between all themes, light and dark, with everything open and something always moving. */
    void twoHundredSwitches()
    {
        /** Counts what it notices of a switch. */
        class Watched : public FakePage
        {
        public:
            int moved = 0;
            int hidden = 0;

        protected:
            bool event(QEvent* event) override
            {
                if (event->type() == QEvent::ParentChange || event->type() == QEvent::WindowChangeInternal) { ++moved; }
                return FakePage::event(event);
            }
            void hideEvent(QHideEvent* event) override { ++hidden; FakePage::hideEvent(event); }
        };
        Watched page;
        Watched docked;
        {
            Shell shell(true, { 1280, 820 });
            MainWindow* window = shell.window.get();
            window->showPage(&page);
            window->openFind();
            QTest::keyClicks(window->focusWidget(), QStringLiteral("swap"));
            window->editService(QStringLiteral("app-1"));
            QPointer dialog = window->findChild<ServiceDialog*>();
            QLineEdit* name = dialog->findChildren<QLineEdit*>().at(0);
            name->selectAll();
            QTest::keyClicks(name, QStringLiteral("Our wiki"));
            Dock dock;
            dock.dock->showPage(&docked);
            dock.dock->setActive(true);
            QTest::qWait(300);
            const int moved = page.moved + docked.moved;
            const int hidden = page.hidden + docked.hidden;

            int lists = 0;
            const auto change = [&](int turn)
            {
                const std::vector<ThemeEntry>& themes = ThemeHost::table();
                use(turn / int(themes.size()) % 2 ? Appearance::Light : Appearance::Dark, themes.at(turn % themes.size()).id);
                QCoreApplication::processEvents();
                // Under way at the next switch: an app that travels, the panel that comes back, a list of values that opens.
                shell.app.snapshot.services.move(0, 1);
                shell.app.draw();
                dock.app.snapshot.services.move(0, 1);
                dock.app.draw();
                if (turn % 5 == 0) { window->toggleSidebar(); QTest::qWait(5); window->toggleSidebar(); }
                PanelRow* colours = row(window, QStringLiteral("settings.colours"));
                if (auto* list = colours ? colours->findChild<ChoiceRow*>() : nullptr)
                {
                    QTest::mouseClick(list->findChild<ShellButton*>(), Qt::LeftButton);
                    ++lists;
                }
                QTest::qWait(1);
            };
            const auto count = [&]
            {
                use(Appearance::Dark);
                settle();
                QTest::qWait(1200);                         // What moves arrives, and is gone then.
                settle();
                dock.stage.arranged = { dock.stage.last() }; // The desktop of this test writes down what it is told.
                Count now;
                now.widgets = QApplication::allWidgets().size();
                for (const QWidget* top : QApplication::topLevelWidgets()) { now.objects += top->findChildren<QObject*>().size(); }
                now.objects += qApp->findChildren<QObject*>().size();
                now.bytes = allocated();
                return now;
            };
            for (int turn = 0; turn < 12; ++turn) { change(turn); }
            const Count before = count();
            for (int turn = 0; turn < 200; ++turn) { change(turn); }
            const Count after = count();
            QCOMPARE(after.objects, before.objects);
            QCOMPARE(after.widgets, before.widgets);
            QVERIFY(lists >= 90);
            QCOMPARE(Probe::alive, 0);
            qInfo("200 switches: %lld bytes more", qlonglong(after.bytes - before.bytes));
            QVERIFY2(after.bytes - before.bytes < 64 * 1024, qPrintable(QString::number(after.bytes - before.bytes)));

            // The pages noticed nothing but new sizes.
            QCOMPARE(page.moved + docked.moved, moved);
            QCOMPARE(page.hidden + docked.hidden, hidden);
            QVERIFY(page.isVisible() && page.window() == window && docked.isVisible());
            QVERIFY(dialog && dialog->isVisible());
            QCOMPARE(dialog->findChildren<QLineEdit*>().at(0)->text(), QStringLiteral("Our wiki"));
            QCOMPARE(window->findChild<FindBarView*>()->text(), QStringLiteral("swap"));

            // No timer without a movement: once the app that loads has loaded, nothing ticks.
            dialog->reject();
            for (preview::Application* app : { &shell.app, &dock.app })
            {
                for (ServiceRow& entry : app->snapshot.services) { if (entry.state.status == ServiceStatus::Loading) { entry.state.status = ServiceStatus::Idle; } }
                app->draw();
            }
            window->setFocus();                             // A text cursor blinks.
            QTest::qWait(600);
            QList<QObject*> all = qApp->findChildren<QObject*>();
            for (const QWidget* top : QApplication::topLevelWidgets()) { all.append(top->findChildren<QObject*>()); }
            for (const QObject* one : std::as_const(all))
            {
                const auto* timer = qobject_cast<const QTimer*>(one);
                const auto* movement = qobject_cast<const QAbstractAnimation*>(one);
                QVERIFY2(!timer || !timer->isActive(), qPrintable(QLatin1String(one->parent()->metaObject()->className())));
                QVERIFY2(!movement || movement->state() != QAbstractAnimation::Running, qPrintable(QLatin1String(one->parent()->metaObject()->className())));
            }
            window->showPage(nullptr);
            dock.dock->showPage(nullptr);
        }
        QVERIFY(!page.parentWidget() && !docked.parentWidget());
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
        for (int index = 0; index < 3; ++index) { round(); } // twoHundredSwitches() is the long run.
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
        QTest::qWait(600);                                  // A new panel takes no click at first.
        choose("settings.theme", "Probe");
        QTRY_COMPARE(m_host->themeId(), QStringLiteral("probe"));
        settle();
        shell.app.onCall = {};
    }

    void aChangeDuringAChangeIsNotLost()
    {
        QObject context;
        bool once = false;
        connect(m_host.get(), &ThemeHost::changed, &context, [&]
        {
            if (std::exchange(once, true)) { return; }
            m_scale = 1.25;                                 // The desktop's font changes while the views are being made again,
            emit QGuiApplication::styleHints()->colorSchemeChanged(Qt::ColorScheme::Dark); // and the news of it comes at once.
        });
        use(Appearance::Dark, QStringLiteral("soft"));
        QVERIFY(once);
        QTRY_COMPARE(m_host->theme().setting().textScale, 1.25);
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

    /** On its way to another group a row carries a ground of its own. Nothing of that may stay when the list is ordered anew meanwhile. */
    void aTravellerArrivesLikeTheOthers_data() { pictures_data(); }
    void aTravellerArrivesLikeTheOthers()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        use(appearance, theme);
        Shell shell;
        MainWindow* window = shell.window.get();
        QTest::qWait(300);
        const auto rowOf = [](MainWindow* of, const QString& id) { return row(of, QStringLiteral("apps.") + id); };
        const QString id = QStringLiteral("teams");
        const auto teams = std::ranges::find(shell.app.snapshot.services, id, [](const ServiceRow& each) { return each.service.id; });
        QVERIFY(teams != shell.app.snapshot.services.end() && !teams->state.hasView);
        const int from = rowOf(window, id)->y();
        shell.app.snapshot.activeId = id;
        teams->state.status = ServiceStatus::Loading;
        teams->state.hasView = true;
        shell.app.draw();
        QTRY_VERIFY(rowOf(window, id)->y() < from - 10);
        teams->state.status = ServiceStatus::Active;
        teams->memoryBytes = qint64(900) << 20;             // Now the largest, so it goes to the top of its new group.
        shell.app.draw();
        QTest::qWait(400);
        teams->state.status = ServiceStatus::Idle;
        shell.app.snapshot.activeId = QStringLiteral("gmail");
        shell.app.draw();
        QTest::qWait(400);

        Shell fresh(true, window->size(), shell.app.snapshot);
        QTest::qWait(300);
        for (const ServiceRow& each : shell.app.snapshot.services)
        {
            const QString app = each.service.id;
            QVERIFY2(rowOf(window, app)->grab().toImage() == rowOf(fresh.window.get(), app)->grab().toImage(), qPrintable(app));
        }
    }

    /** Whatever happens while something else still moves: in the end the window looks like one that was opened just now. */
    void whatHasMovedLeavesNoTrace_data() { pictures_data(); }
    void whatHasMovedLeavesNoTrace()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        use(appearance, theme);
        Shell shell(true, { 1280, 1500 });                  // The whole list is in sight.
        MainWindow* window = shell.window.get();
        HubSnapshot& snapshot = shell.app.snapshot;
        // The second column of "Type" keeps the width of its longest word, on purpose. Here all are of one width.
        for (ServiceRow& each : snapshot.services) { each.service.name = QStringLiteral("Discord"); }
        const int seed = qEnvironmentVariableIntValue("COMMSHUB_SEED");
        QRandomGenerator dice(seed ? seed : 7);
        const auto idle = [&](qsizetype index)
        {
            ServiceRow& each = snapshot.services[index];
            each.state = {};
            each.state.status = ServiceStatus::Idle;
            each.state.hasView = true;
            each.memoryBytes = qint64(100 * (1 + index + 8 * dice.bounded(2))) << 20;
        };
        const auto rest = [&](ServiceRow& each)
        {
            each.state = {};
            each.state.status = each.service.enabled ? ServiceStatus::Sleeping : ServiceStatus::Disabled;
            each.memoryBytes = -1;
            each.badge = 0;
        };
        for (int step = 0; step < 40; ++step)
        {
            const qsizetype index = dice.bounded(int(snapshot.services.size()));
            ServiceRow& each = snapshot.services[index];
            const bool open = each.service.id == snapshot.activeId;
            switch (dice.bounded(7))
            {
            case 0: if (!open) { rest(each); } break;
            case 1: if (each.service.enabled) { idle(index); } break;
            case 2: if (each.service.enabled) { idle(index); snapshot.activeId = each.service.id; } break;
            case 3: if (each.service.enabled) { rest(each); each.state.status = ServiceStatus::Loading; each.state.hasView = true; } break;
            case 4: if (!open) { each.service.enabled = !each.service.enabled; rest(each); } break;
            case 5: if (each.state.hasView) { each.badge = dice.bounded(2) ? 128 : 3; } break;
            case 6: if (each.service.enabled) { rest(each); each.state.status = ServiceStatus::Error; each.state.error = QStringLiteral("The network connection was lost."); } break;
            }
            shell.app.draw();
            QTest::qWait(dice.bounded(120));
        }
        for (qsizetype index = 0; index < snapshot.services.size(); ++index) { if (snapshot.services[index].state.status == ServiceStatus::Loading) { idle(index); } }
        shell.app.draw();
        QTest::qWait(600);
        const QImage now = window->grab().toImage();        // Each while it is the active window.

        Shell fresh(true, window->size(), snapshot);
        QTest::qWait(400);
        const QImage then = fresh.window->grab().toImage();
        if (const QString folder = qEnvironmentVariable("COMMSHUB_SHOTS"); !folder.isEmpty())
        {
            now.save(folder + QStringLiteral("/trace-now.png"));
            then.save(folder + QStringLiteral("/trace-then.png"));
        }
        QCOMPARE(now.size(), then.size());
        QRect other;
        for (int y = 0; y < now.height(); ++y)
        {
            for (int x = 0; x < now.width(); ++x) { if (now.pixel(x, y) != then.pixel(x, y)) { other |= QRect(x, y, 1, 1); } }
        }
        QCOMPARE(other, QRect());
    }

    void everythingGrowsWithTheText_data() { pictures_data(); }
    void everythingGrowsWithTheText()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        QHash<QString, int> signsBefore;
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(appearance, theme);
            QCOMPARE(m_host->theme().setting().textScale, scale);
            Shell shell(true, { int(1400 * scale), 820 });  // Wide enough for the panel.
            QTest::qWait(300);
            QVERIFY(shell.window->isSidebarOpen());
            shoot(shell.window.get(), theme + QStringLiteral("-text-%1").arg(int(scale * 100)));
            for (const auto* button : shell.window->findChildren<QPushButton*>())
            {
                if (button->isVisible() && !button->text().isEmpty()) { QVERIFY2(button->width() >= button->minimumSizeHint().width(), qPrintable(button->accessibleName() + button->text())); }
            }
            // Signs as well, or they look lost beside the words.
            for (const auto* sign : shell.window->findChildren<SignButton*>())
            {
                if (!sign->isVisible()) { continue; }
                const int side = sign->sizeHint().width();
                if (scale == 1.0) { signsBefore.insert(sign->accessibleName(), side); }
                QVERIFY2(std::abs(side - signsBefore.value(sign->accessibleName()) * scale) <= 1, qPrintable(sign->accessibleName()));
                QVERIFY2(sign->parentWidget()->rect().contains(sign->geometry()), qPrintable(sign->accessibleName()));
            }
            int rows = 0;
            for (const PanelRow* one : shell.window->findChildren<PanelRow*>())
            {
                if (!one->isVisible()) { continue; }
                ++rows;
                QVERIFY2(one->height() >= one->heightForWidth(one->width()), qPrintable(one->item().id));
            }
            QVERIFY(rows > 10);
            for (const Label* label : shell.window->findChildren<Label*>())
            {
                if (!label->isVisible()) { continue; }
                QVERIFY2(label->height() >= label->heightForWidth(label->width()), qPrintable(label->text()));
                QVERIFY2(label->geometry().right() <= label->parentWidget()->width(), qPrintable(label->text()));
            }
        }
    }

    /** The two ways out of the bubble are words as long as these fit, however large they are. */
    void theBubblesWordsGoOnlyForWantOfRoom()
    {
        const auto fold = [] { return qobject_cast<TextButton*>(buttonNamed(topLevel(Bubble), QStringLiteral("Collapse"))); };
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(Appearance::Dark, QStringLiteral("type"));
            Dock dock(mockup(QStringLiteral("type"), Appearance::Dark));
            dock.dock->setActive(true);
            settle();
            QWidget* bubble = topLevel(Bubble);
            TextButton* button = fold();
            QVERIFY(button);
            QCOMPARE(button->toolTip(), QStringLiteral("Collapse"));
            const QWidget* bar = button->parentWidget();
            const QList<QWidget*> parts = bar->findChildren<QWidget*>(Qt::FindDirectChildrenOnly);
            // Nothing is pushed out of the bar or over something else.
            const auto isTidy = [&]
            {
                return std::ranges::all_of(parts, [&](const QWidget* one)
                {
                    return !one->isVisible() || (bar->rect().contains(one->geometry()) && std::ranges::none_of(parts, [one](const QWidget* other)
                    {
                        return one != other && other->isVisible() && one->geometry().intersects(other->geometry());
                    }));
                });
            };
            const auto speaks = [button] { return button->width() >= button->widthWithWord(); };
            QTest::qWait(300);                              // It has come out from under the strip.
            for (int width = 920; width >= 560; width -= 40)
            {
                bubble->resize(width, 520);
                QTRY_COMPARE(bubble->width(), width);
                if (width == 920) { QTRY_VERIFY(speaks()); }
                if (width == 560) { QTRY_VERIFY(!speaks()); }     // As small as it gets.
                QTRY_VERIFY2(isTidy(), qPrintable(QString::number(width)));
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
        // Also when the text changes while the window is there, and nothing else is about to be drawn.
        m_scale = 1.0;
        use(Appearance::Dark);
        Shell shell(true, { 1100, 700 });
        for (const auto& [scale, open] : { std::pair(1.25, false), std::pair(1.0, true) })
        {
            m_scale = scale;
            use(Appearance::Dark);
            QCOMPARE(shell.window->isSidebarOpen(), open);
            QTest::qWait(300);
            QCOMPARE(shell.window->findChild<PanelView*>() != nullptr, open);
        }
    }

    /** A dialog is made anew as well. Whatever had the keyboard has it again, and never nobody. */
    void theKeyboardStaysInADialog()
    {
        for (const QString& app : { QString(), QStringLiteral("app-1") })
        {
            m_scale = 1.0;
            use(Appearance::Dark);
            Shell shell(false);
            shell.window->editService(app);
            auto* const dialog = shell.window->findChild<ServiceDialog*>();
            QVERIFY(QTest::qWaitForWindowExposed(dialog));
            const auto name = [&] { const QWidget* const one = dialog->focusWidget(); return one ? one->accessibleName() + u'|' + (qobject_cast<const QAbstractButton*>(one) ? static_cast<const QAbstractButton*>(one)->text() : QString()) : QStringLiteral("nobody"); };
            const auto stops = [&]
            {
                int count = 0;
                for (const QWidget* one : dialog->findChildren<QWidget*>()) { count += one->isVisible() && one->isEnabled() && one->focusPolicy() & Qt::TabFocus; }
                return count;
            };
            QVERIFY(stops() > 2);
            for (int stop = 0; stop < stops(); ++stop)
            {
                const QString before = name();
                m_scale = m_scale == 1.0 ? 1.25 : 1.0;
                use(Appearance::Dark);
                settle();
                QVERIFY2(dialog->focusWidget() && dialog->focusWidget()->isVisible(), qPrintable(before));
                if (!app.isEmpty()) { QCOMPARE(name(), before); } // In the list of apps the field stands for "Cancel".
                QTest::keyClick(dialog->focusWidget(), Qt::Key_Tab);
            }
            dialog->reject();
        }
    }

    /** In the smallest window with the largest text a message still has room to be read, and leaves everything as it was. */
    void aMessageHasRoom_data() { pictures_data(); }
    void aMessageHasRoom()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        m_scale = 1.5;
        use(appearance, theme);
        for (const int width : { 800, 960, 1280 })
        {
            Shell shell(false, { width, 640 });
            MainWindow* window = shell.window.get();
            QTest::qWait(300);
            auto* const title = window->findChild<TitleBarView*>();
            auto* const strip = title->findChild<MessageStrip*>();
            auto* const dock = buttonNamed(title, QStringLiteral("Dock mode"));
            const auto places = [&] { QList<QRect> all; for (const QWidget* one : title->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) { all.append(one->geometry()); } return all; };
            const QList<QRect> before = places();
            window->showStatus(QStringLiteral("Gmail tried to open a site without a click."), Tone::Info, { QStringLiteral("Open"), [] {} });
            settle();
            const auto buttons = strip->findChildren<QAbstractButton*>();
            QCOMPARE(buttons.size(), 2);
            for (const QAbstractButton* button : buttons)
            {
                QVERIFY(button->isVisible());
                QVERIFY2(strip->rect().contains(button->geometry()), qPrintable(QString::number(width)));
            }
            const int text = std::min(buttons.constFirst()->x(), buttons.constLast()->x());
            QVERIFY2(text >= 100, qPrintable(QStringLiteral("%1: %2").arg(width).arg(text)));
            for (const QWidget* one : title->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            {
                if (one != strip && one->isVisible() && one->width() > 0) { QVERIFY2(!one->geometry().intersects(strip->geometry()), qPrintable(one->objectName() + one->accessibleName())); }
            }
            QVERIFY(dock->width() > 0);
            click(buttonNamed(window, QStringLiteral("Dismiss message")));
            QVERIFY(atRest(window));
            QCOMPARE(places(), before);
        }
    }

    /** The find bar gives up what the keyboard does as well before anything in it lies on something else. */
    void theFindBarFitsIntoANarrowWindow_data() { pictures_data(); }
    void theFindBarFitsIntoANarrowWindow()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(appearance, theme);
            Shell shell(false, { 800, 640 });
            MainWindow* window = shell.window.get();
            FakePage page;
            window->showPage(&page);
            window->openFind();
            QTest::keyClicks(window->focusWidget(), QStringLiteral("swap"));
            window->setFindResult(2, 7);
            auto* const bar = window->findChild<FindBarView*>();
            const auto parts = [&]
            {
                QList<QWidget*> all = bar->findChildren<QWidget*>(Qt::FindDirectChildrenOnly);
                all.removeIf([](const QWidget* one) { return !one->isVisible(); });
                return all;
            };
            for (const bool open : { true, false })
            {
                if (window->isSidebarOpen() != open) { window->toggleSidebar(); }
                QTest::qWait(500);
                const QList<QWidget*> all = parts();
                for (const QWidget* one : all)
                {
                    QVERIFY2(bar->rect().contains(one->geometry()), qPrintable(QStringLiteral("%1: %2").arg(scale).arg(one->accessibleName())));
                    for (const QWidget* other : all) { QVERIFY2(one == other || !one->geometry().intersects(other->geometry()), qPrintable(QStringLiteral("%1: %2").arg(scale).arg(one->accessibleName()))); }
                }
                QVERIFY(buttonNamed(bar, QStringLiteral("Close find bar"))->isVisible());
                QVERIFY(open || all.size() == 5);           // With the panel closed there is room for all.
            }
        }
    }

    /** What an app's page says when it did not load, beside the open panel in the smallest window. */
    void aStateIsWholeInANarrowWindow_data() { pictures_data(); }
    void aStateIsWholeInANarrowWindow()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(appearance, theme);
            Shell shell(false, { 800, 640 });
            MainWindow* window = shell.window.get();
            window->showPlaceholder({ .title = QStringLiteral("Can't reach A rather long name of an app"), .body = QStringLiteral("The address was not found. Check your connection, then try again."),
                                      .offer = PagePlaceholder::Offer::Retry, .error = QStringLiteral("ERR_NAME_NOT_RESOLVED"),
                                      .address = QStringLiteral("https://mail.example.com/mail/u/0/#inbox"), .service = preview::sample().services.constFirst().service });
            if (!window->isSidebarOpen()) { click(buttonNamed(window, QStringLiteral("Settings"))); }
            QTest::qWait(500);
            QVERIFY(window->isSidebarOpen());
            auto* const state = window->findChild<PageStateView*>();
            QVERIFY(state);
            auto* const area = state->findChild<QScrollArea*>();
            QCOMPARE(area->widget()->width(), area->viewport()->width()); // It can only be scrolled up and down.
            for (const QWidget* one : state->findChildren<QWidget*>())
            {
                const auto* const button = qobject_cast<const QAbstractButton*>(one);
                if (!one->isVisible() || !(button || qobject_cast<const Label*>(one))) { continue; }
                const QRect place(one->mapTo(area->widget(), QPoint()), one->size());
                const QString what = QStringLiteral("%1: %2").arg(scale).arg(button ? button->text() : static_cast<const Label*>(one)->text());
                QVERIFY2(area->widget()->rect().contains(place), qPrintable(what));
                if (button) { QVERIFY2(one->width() >= one->sizeHint().width(), qPrintable(what)); }
                else { QVERIFY2(one->height() >= one->heightForWidth(one->width()), qPrintable(what)); }
            }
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

    void theCornersAreCleanOnEveryScreen()
    {
        use(Appearance::Dark);
        Shell shell(true, { 1101, 703 });                   // At an odd size an edge comes to lie within a pixel.
        FakePage page;
        shell.window->showPage(&page);
        settle();
        const QRect sheet(page.mapTo(shell.window.get(), QPoint(0, 0)), page.size());
        const QRgb frame = theme::colours().frame.rgb();
        for (const double scale : { 1.0, 1.25, 1.5, 1.75, 2.0 })
        {
            QImage image((QSizeF(shell.window->size()) * scale).toSize(), QImage::Format_RGB32);
            image.setDevicePixelRatio(scale);
            shell.window->QWidget::render(&image);
            const int middle = int(sheet.center().x() * scale);
            const int half = int(sheet.center().y() * scale);
            int bottom = half;
            while (bottom + 1 < image.height() && image.pixel(middle, bottom + 1) == image.pixel(middle, half)) { ++bottom; }
            int left = middle;
            while (left > 0 && image.pixel(left - 1, half) == image.pixel(middle, half)) { --left; }
            for (int x = left; x < left + 2; ++x) { QVERIFY2(image.pixel(x, bottom) == frame, qPrintable(QStringLiteral("%1 %2").arg(scale).arg(x))); }
            for (int y = bottom; y > bottom - 2; --y) { QVERIFY2(image.pixel(left, y) == frame, qPrintable(QStringLiteral("%1 %2").arg(scale).arg(y))); }
        }
        shell.window->showPage(nullptr);
    }

    /** One word that is wider than a tooltip gets. */
    void aLongWordIsWholeInItsTooltip()
    {
        Shell shell;
        shell.app.snapshot.services[0].service.name = QStringLiteral("Donaudampfschifffahrtselektrizitätenhauptbetriebswerkbauunterbeamtengesellschaft");
        shell.app.draw();
        const QString id = shell.app.snapshot.services.constFirst().service.id;
        const auto* tip = qobject_cast<QLabel*>(showTip(tile(shell.window.get(), id)));
        QVERIFY(tip);
        const QFontMetrics metrics(tip->font());
        QVERIFY(tip->width() <= theme::current().measure(320));
        QVERIFY(metrics.horizontalAdvance(tip->text()) > tip->width());
        QVERIFY(tip->height() >= 2 * metrics.height());     // So it is broken.
        QVERIFY(metrics.boundingRect(tip->contentsRect(), Qt::TextWordWrap, tip->text()).width() <= tip->contentsRect().width());
        QToolTip::hideText();
    }

    void aPagesQuestionReachesOverItsEdge_data() { pictures_data(); }
    /** A page can draw a box that looks like the program's, but not one that lies on the bar above it as well. */
    void aPagesQuestionReachesOverItsEdge()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        use(appearance, theme);
        Shell shell;
        FakePage page;
        shell.window->showPage(&page);
        settle();
        const auto above = [&](Box& box)
        {
            box.open();
            QTest::qWait(300);                              // Some themes let it rise into its place.
            const int over = page.mapToGlobal(QPoint(0, 0)).y() - box.y();
            box.reject();
            return over;
        };
        const QStringList buttons { QStringLiteral("Cancel"), QStringLiteral("OK") };
        Box own(QStringLiteral("Hub"), QStringLiteral("Remove it?"), {}, buttons, &page);
        QVERIFY(above(own) < 0);
        Box asked(QStringLiteral("Hub"), QStringLiteral("Gmail wants to use the camera"), {}, buttons, &page);
        asked.setAskedByPage();
        QCOMPARE(above(asked), 10);
        QVERIFY(asked.y() >= shell.window->y());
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

    /** The apps of the designed pictures, with the settings that go with the look. */
    static HubSnapshot mockup(const QString& theme, Appearance appearance)
    {
        HubSnapshot snapshot = preview::mockup();
        snapshot.settings.theme = theme;
        snapshot.settings.appearance = appearance;
        return snapshot;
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
            Shell shell(true, { 1440, 900 }, mockup(theme, appearance));
            MainWindow* window = shell.window.get();
            window->showPage(&page);
            save(window, "01-main");
            for (QScrollArea* area : window->findChildren<QScrollArea*>()) { area->verticalScrollBar()->setValue(100000); }
            save(window, "03-settings-bottom");
            for (ServiceRow& entry : shell.app.snapshot.services)
            {
                if (entry.service.id != QLatin1String("slack")) { continue; }
                entry.state.status = ServiceStatus::Error;
                entry.badge = 0;
                entry.memoryBytes = 0;
            }
            shell.app.snapshot.services[4].service.enabled = false;
            shell.app.selectService(QStringLiteral("slack"));
            for (QScrollArea* area : window->findChildren<QScrollArea*>()) { area->verticalScrollBar()->setValue(0); }
            save(window, "07-failed-panel");
            shell.app.snapshot.services = preview::mockup().services;
            shell.app.selectService(QStringLiteral("gmail"));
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
            save(window->findChild<ServiceDialog*>(), "05-add-app"); // Its other states are in tst_ui_picker.cpp.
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
                         { QStringLiteral("Not now"), QStringLiteral("Block"), QStringLiteral("Allow") }, window);
            question.setWarning();
            question.setAskedByPage();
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
        HubSnapshot docked = mockup(theme, appearance);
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
        dock.dock->showStatus(QStringLiteral("The file couldn't be saved: the disk is full."), Tone::Error);
        save(topLevel(Bubble), "12-bubble-message");
        shoot(topLevel(Strip), folder + QStringLiteral("/11-strip-message"));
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
                const std::unique_ptr<Shell> one = shell(panel, { 1440, 900 }, mockup(theme, appearance));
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
                // The same in the panel, on one of every kind of row.
                for (const auto& [name, id] : std::initializer_list<std::pair<const char*, const char*>> { { "command", "app.reload" }, { "switch", "app.awake" }, { "stepper", "app.zoom" },
                         { "app", "apps.discord" }, { "resting", "apps.tasks" }, { "choice", "settings.sleepAfter" }, { "colours", "settings.colours" } })
                {
                    const QList<QAbstractButton*> buttons = row(window, QString::fromLatin1(id))->findChildren<QAbstractButton*>();
                    QAbstractButton* control = *std::ranges::find_if(buttons, [](const QAbstractButton* button) { return button->isVisible() && button->isEnabled(); });
                    window->findChild<PanelView*>()->findChild<QScrollArea*>()->ensureWidgetVisible(control, 0, 200);
                    point(control);
                    save(window, qPrintable(QStringLiteral("panel-hover-") + QLatin1String(name)));
                    away(window);
                    control->setFocus(Qt::TabFocusReason);
                    save(window, qPrintable(QStringLiteral("panel-focus-") + QLatin1String(name)));
                }
                window->showMaximized();
                save(window, "maximized");
            }
            if (scale > 1.0) { continue; }
            HubSnapshot many = mockup(theme, appearance);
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
            const std::unique_ptr<Shell> narrow = shell(true, { 900, 700 }, mockup(theme, appearance));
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
