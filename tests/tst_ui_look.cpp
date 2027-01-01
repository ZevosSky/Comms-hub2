/**
 * @file tst_ui_look.cpp
 * @brief Themes: the table, light and dark, switching while everything is open, and pictures of every window.
 */
#include "boxes/Box.h"
#include "core/Catalog.h"
#include "core/Geometry.h"
#include "ui/Glass.h"
#include "ui/Motion.h"
#include "ui/Words.h"
#include "ui/controls/Drop.h"
#include "ui/controls/Rows.h"
#include "ui/controls/Text.h"
#include "ui/controls/WordChoice.h"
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
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QPixmapCache>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QSet>
#include <QStyleHints>
#include <QTimer>

#include <atomic>
#include <cmath>

#ifdef __SANITIZE_ADDRESS__
// Their header does not come with every compiler.
extern "C" std::size_t __sanitizer_get_current_allocated_bytes();
extern "C" int __sanitizer_install_malloc_and_free_hooks(void (*made)(const volatile void*, std::size_t), void (*freed)(const volatile void*));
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
    qint64 blocks = 0;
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

struct PaintCounter : QObject
{
    int paints = 0;
    bool eventFilter(QObject*, QEvent* event) override
    {
        paints += event->type() == QEvent::Paint;
        return false;
    }
};

std::atomic<qint64> s_blocks = 0;                          ///< More than when they were first counted. Other threads take some, too.

void countBlocks()
{
#ifdef __SANITIZE_ADDRESS__
    static const int s_counting = __sanitizer_install_malloc_and_free_hooks([](const volatile void*, std::size_t) { ++s_blocks; },
                                                                            [](const volatile void* block) { if (block) { --s_blocks; } });
    QVERIFY(s_counting > 0);
#endif
}

/** More apps than a low window has room for, and one with a long name is open. */
HubSnapshot crowded()
{
    HubSnapshot snapshot = preview::sample();
    snapshot.services.first().service.name = QStringLiteral("A rather long name of an app that is open");
    for (int index = 0; index < 6; ++index)
    {
        ServiceRow extra = preview::row(QStringLiteral("x%1").arg(index), QStringLiteral("Extra"), QStringLiteral("https://x.example/"), QStringLiteral("builtin:globe"), ServiceStatus::Idle);
        extra.badge = index == 4 ? 41 : 0;
        snapshot.services.append(extra);
    }
    return snapshot;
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
        glass::setUnwanted(false);                      // Whatever this computer asks for.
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
        for (const QColor& ground : { c.frame, c.group, c.chosen, c.picked, c.field }) { QVERIFY2(contrast(c.quiet, ground) >= 4.5, qPrintable(ground.name())); }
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
                if (list && !list->findChild<QRadioButton*>()->isVisibleTo(one))
                {
                    auto* const head = list->findChild<ShellButton*>();
                    head->setFocus(Qt::TabFocusReason);     // A key that comes from elsewhere just after rows have moved opens nothing.
                    QTest::keyClick(head, Qt::Key_Space);
                }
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
                now.blocks = s_blocks;
                now.bytes = allocated();
                return now;
            };
            // What is kept once and for all, such as glyphs and lists that found their size, comes with the first ones.
            for (int turn = 0; turn < 100; ++turn) { change(turn); }
            countBlocks();
            Count before = count();
            for (int turn = 0; turn < 200; ++turn) { change(turn); }
            Count after = count();
            if (after.blocks - before.blocks >= 100)
            {
                // Now and then something that is kept once and for all comes late. A leak comes with every round.
                qInfo("200 switches: %lld blocks more, so once again", qlonglong(after.blocks - before.blocks));
                before = after;
                for (int turn = 0; turn < 200; ++turn) { change(turn); }
                after = count();
            }
            QCOMPARE(after.objects, before.objects);
            QCOMPARE(after.widgets, before.widgets);
            QVERIFY(lists >= 90);
            QCOMPARE(Probe::alive, 0);
            const qint64 blocks = after.blocks - before.blocks;
            const qint64 bytes = after.bytes - before.bytes;
            qInfo("200 switches: %lld blocks and %lld bytes more", qlonglong(blocks), qlonglong(bytes));
            // Whatever is lost at each switch makes 200 blocks at least. Qt's tables take a few larger ones as they please.
            QVERIFY2(blocks < 100, qPrintable(QString::number(blocks)));
            QVERIFY2(bytes < 96 * 1024, qPrintable(QString::number(bytes)));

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

    /** What can be done without goes before a word of a message does. In a wider bar one never says less. */
    void aMessageInTheBubbleComesFirst_data() { pictures_data(); }
    void aMessageInTheBubbleComesFirst()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(appearance, theme);
            QWidget parent;
            const std::unique_ptr<BubbleBarView> bar = theme::current().createBubbleBar(&parent);
            bar->render({ .service = preview::mockup().services.at(0).service, .name = QStringLiteral("Gmail"), .canGoBack = true, .hasApp = true });
            parent.resize(1200, 80);
            parent.show();
            auto* const strip = bar->findChild<MessageStrip*>();
            const auto shown = [&](const char* name) { return buttonNamed(bar.get(), QString::fromLatin1(name)); };
            const auto name = [&] { return std::ranges::any_of(bar->findChildren<Label*>(), [](const Label* one) { return one->text() == QStringLiteral("Gmail") && one->isVisible(); }); };
            for (const Message& message : { Message { .text = QStringLiteral("Comms Hub 2.1.0 is ready."), .action = QStringLiteral("Restart now") },
                                            Message { .text = QStringLiteral("The file couldn't be saved: the disk is full."), .tone = Tone::Error, .action = {} },
                                            Message { .text = QStringLiteral("Comms Hub 2.1.0 did not start. 2.0.3 is back."), .tone = Tone::Error, .action = QStringLiteral("Open release page") } })
            {
                bar->showMessage(message);
                bool wasWhole = false;
                for (int width = 554; width <= 1190; width += 12)
                {
                    bar->setGeometry(0, 0, width, theme::current().titleBarHeight());
                    bar->layout()->activate();
                    const QString what = QStringLiteral("%1 at %2: %3").arg(width).arg(scale).arg(message.text);
                    for (const QAbstractButton* one : strip->findChildren<QAbstractButton*>())
                    {
                        QVERIFY2(one->isHidden() || (strip->rect().contains(one->geometry()) && one->width() >= one->sizeHint().width()), qPrintable(what));
                    }
                    const bool isWhole = strip->contentsRect().width() >= strip->wholeWidth();
                    const auto* fold = qobject_cast<const TextButton*>(shown("Collapse"));
                    QVERIFY2(isWhole || (!name() && !shown("Zoom in") && !(fold && fold->width() >= fold->widthWithWord())), qPrintable(what));
                    QVERIFY2(isWhole || !wasWhole, qPrintable(what));
                    QVERIFY2(isWhole || scale > 1.0 || width < 600, qPrintable(what));
                    wasWhole = isWhole;
                }
                QVERIFY(wasWhole);
                QVERIFY(scale > 1.0 || (name() && shown("Zoom in")));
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

    /** In a small window with the largest text a message still has room to be read, and leaves everything as it was. */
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

    /** One that needs its two lines in a small window has them, before the button beside it has its word. */
    void aLongMessageComesBeforeAWord()
    {
        for (const double scale : { 1.0, 1.25 })
        {
            m_scale = scale;
            use(Appearance::Dark, QStringLiteral("type"));
            Shell shell(false, { 800, 640 });
            MainWindow* window = shell.window.get();
            QTest::qWait(300);
            auto* const strip = window->findChild<TitleBarView*>()->findChild<MessageStrip*>();
            auto* const dock = buttonNamed<TextButton>(window, QStringLiteral("Dock mode"));
            window->showStatus(QStringLiteral("A security update of the browser engine is waiting. Quit Comms Hub and start it again to use it."), Tone::Error);
            settle();
            const bool isWhole = strip->width() >= strip->wholeWidth();
            QVERIFY2(isWhole || dock->width() < dock->widthWithWord(), qPrintable(QString::number(scale)));
            QVERIFY2(isWhole || scale > 1.0, qPrintable(QStringLiteral("%1 of %2").arg(strip->width()).arg(strip->wholeWidth())));
        }
    }

    /** What is said of the encryption is there as a whole in a small window, for the settings are closed then. */
    void whatIsSaidOfTheEncryptionFits()
    {
        using Obstacle = DiskProtection::Obstacle;
        use(Appearance::Dark, QStringLiteral("type"));
        Shell shell(false, { 800, 640 });
        MainWindow* window = shell.window.get();
        QTest::qWait(300);
        auto* const strip = window->findChild<TitleBarView*>()->findChild<MessageStrip*>();
        for (const QString& text : { words::obstacleBriefly(Obstacle::NoPackage), words::obstacleBriefly(Obstacle::Refused), words::notEncryptedBriefly(), words::noRoomBriefly(),
                                     words::notDecryptedBriefly(), words::leftAtQuitBriefly(), words::folderHadStoppedBriefly(), words::hadFrozenBriefly(), words::decrypted() })
        {
            window->findChild<Messages*>()->dismiss();
            window->showStatus(text, Tone::Error, {});
            settle();
            QVERIFY2(strip->width() >= strip->wholeWidth(), qPrintable(QStringLiteral("%1: %2 of %3").arg(text).arg(strip->width()).arg(strip->wholeWidth())));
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

    /** What an app's page says when it did not load, beside the open panel in a small window and in the dock. */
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
            PagePlaceholder content { .title = QStringLiteral("Can't reach A rather long name of an app"), .body = QStringLiteral("The address was not found. Check your connection, then try again."),
                                      .offer = PagePlaceholder::Offer::Retry, .error = QStringLiteral("ERR_NAME_NOT_RESOLVED"),
                                      .address = QStringLiteral("https://mail.example.com/mail/u/0/#inbox"), .service = preview::sample().services.constFirst().service };
            window->showPlaceholder(content);
            if (!window->isSidebarOpen()) { click(buttonNamed(window, QStringLiteral("Settings"))); }
            QTest::qWait(500);
            QVERIFY(window->isSidebarOpen());
            checkState(window);

            ServiceState refused;
            refused.reason = LoadFailure::Refused;
            refused.error = QStringLiteral("The site answered with error 403.");
            content.title = QStringLiteral("A rather long name of an app didn't load");
            content.body = words::didNotLoad(refused, QStringLiteral("A rather long name of an app"));
            content.error = refused.error;
            window->showPlaceholder(content);
            QTest::qWait(50);
            checkState(window);
            shoot(window, QStringLiteral("refused-%1-%2").arg(QLatin1String(QTest::currentDataTag())).arg(int(scale * 100)));
            Dock dock;
            dock.dock->showPlaceholder(content);
            dock.dock->setActive(true);
            QTRY_VERIFY(topLevel(Bubble) && topLevel(Bubble)->findChild<PageStateView*>());
            QTest::qWait(300);
            checkState(topLevel(Bubble));
            shoot(topLevel(Bubble), QStringLiteral("refused-dock-%1-%2").arg(QLatin1String(QTest::currentDataTag())).arg(int(scale * 100)));
        }
    }

    /** Every word and both buttons of it have their room. */
    static void checkState(const QWidget* window)
    {
        auto* const state = window->findChild<PageStateView*>();
        QVERIFY(state);
        auto* const area = state->findChild<QScrollArea*>();
        QCOMPARE(area->widget()->width(), area->viewport()->width()); // It can only be scrolled up and down.
        int buttons = 0;
        for (const QWidget* one : state->findChildren<QWidget*>())
        {
            const auto* const button = qobject_cast<const QAbstractButton*>(one);
            if (!one->isVisible() || !(button || qobject_cast<const Label*>(one))) { continue; }
            const QRect place(one->mapTo(area->widget(), QPoint()), one->size());
            const QString what = QStringLiteral("%1 px: %2").arg(state->width()).arg(button ? button->text() : static_cast<const Label*>(one)->text());
            QVERIFY2(area->widget()->rect().contains(place), qPrintable(what));
            if (button) { ++buttons; QVERIFY2(one->width() >= one->sizeHint().width(), qPrintable(what)); }
            else { QVERIFY2(one->height() >= one->heightForWidth(one->width()), qPrintable(what)); }
        }
        QCOMPARE(buttons, 2);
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
            // Not in the middle: there the sheet has words.
            const int middle = int((sheet.x() + sheet.width() / 4) * scale);
            const int half = int((sheet.y() + sheet.height() / 4) * scale);
            int bottom = half;
            while (bottom + 1 < image.height() && image.pixel(middle, bottom + 1) == image.pixel(middle, half)) { ++bottom; }
            int left = middle;
            while (left > 0 && image.pixel(left - 1, half) == image.pixel(middle, half)) { --left; }
            for (int x = left; x < left + 2; ++x) { QVERIFY2(image.pixel(x, bottom) == frame, qPrintable(QStringLiteral("%1 %2").arg(scale).arg(x))); }
            for (int y = bottom; y > bottom - 2; --y) { QVERIFY2(image.pixel(left, y) == frame, qPrintable(QStringLiteral("%1 %2").arg(scale).arg(y))); }
        }
        shell.window->showPage(nullptr);
    }

    void theDockHasAnEdge_data() { pictures_data(); }
    /**
     * What lies behind the dock is often of the same tone. So a line runs around all of it, page included, wherever it does not end
     * at the edge of the screen, and nowhere between its two windows.
     */
    void theDockHasAnEdge()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        use(appearance, theme);
        Dock shell(preview::mockup());
        FakePage page;
        page.setStyleSheet(QStringLiteral("background: #00ff00"));
        shell.dock->showPage(&page);
        shell.dock->setActive(true);
        const QColor frame = theme::colours().frame;
        const auto isLine = [&](const QColor& one) { return contrast(one, frame) >= 1.4 && one.hsvSaturation() < 60; };
        QVERIFY(contrast(theme::mix(frame, theme::colours().ink, .24), frame) < 2.5); // Quiet.
        for (const DockCorner corner : { DockCorner::TopLeft, DockCorner::TopRight, DockCorner::BottomLeft, DockCorner::BottomRight })
        {
            for (const int height : { 280, 420, 720 })      // Lower than the page, and higher.
            {
                shell.app.snapshot.settings.dockCorner = corner;
                shell.app.snapshot.settings.dockHeight = height;
                shell.app.snapshot.settings.bubbleSize = QSize(640, 560);
                shell.app.draw();
                QWidget* const strip = topLevel(Strip);
                QWidget* const bubble = topLevel(Bubble);
                QTRY_COMPARE(strip->findChild<DockStripView*>()->x(), 0);
                QTRY_VERIFY(!strip->geometry().intersects(seen(bubble)));
                const bool right = strip->x() > bubble->x();
                const QRect both = strip->geometry().united(seen(bubble));
                for (const double scale : { 1.0, 1.25, 1.5, 1.75, 2.0 })
                {
                    const auto note = [&](const char* what, int at)
                    {
                        return QStringLiteral("%1, corner %2, height %3, scale %4, at %5").arg(QLatin1String(what)).arg(int(corner)).arg(height).arg(scale).arg(at).toLatin1();
                    };
                    const auto pictureOf = [&](QWidget& window)
                    {
                        QImage image((QSizeF(window.size()) * scale).toSize(), QImage::Format_RGB32);
                        image.setDevicePixelRatio(scale);
                        image.fill(Qt::magenta);
                        window.render(&image, window.mask().boundingRect().topLeft()); // Qt begins at what the shape leaves.
                        return image;
                    };
                    const QImage ofStrip = pictureOf(*strip);
                    const QImage ofBubble = pictureOf(*bubble);
                    // The colour on the screen at the edge of a place: its first whole pixel, or with -1 its last one.
                    const auto shown = [&](const QPoint& global, const QPoint& side)
                    {
                        const bool onStrip = strip->geometry().contains(global);
                        const QWidget& window = onStrip ? *strip : *bubble;
                        const QImage& image = onStrip ? ofStrip : ofBubble;
                        const QPoint local = window.mapFromGlobal(global);
                        const auto pixel = [&](int at, int last, int size) { return last < 0 ? int(std::floor((at + 1) * scale)) - 1 : std::min(int(std::ceil(at * scale)), size - 1); };
                        return image.pixelColor(pixel(local.x(), side.x(), image.width()), pixel(local.y(), side.y(), image.height()));
                    };
                    // Every row from the side, every column from above and from below. The corners themselves are round.
                    constexpr int Round = 14;
                    for (int y = both.top() + Round; y <= both.bottom() - Round; y += 7)
                    {
                        const bool atPage = y >= seen(bubble).top() && y <= seen(bubble).bottom();
                        const bool atStrip = y >= strip->y() && y <= strip->geometry().bottom();
                        const QRect outer = atPage ? seen(bubble) : strip->geometry();
                        if (std::abs(y - outer.top()) < Round || std::abs(y - outer.bottom()) < Round) { continue; }
                        QVERIFY2(isLine(shown({ right ? outer.left() : outer.right(), y }, { right ? 0 : -1, 0 })), note("free side", y).constData());
                        const bool nearStripsEnd = std::min(std::abs(y - strip->y()), std::abs(y - strip->geometry().bottom())) < Round;
                        if (atPage && !nearStripsEnd)
                        {
                            const QColor side = shown({ right ? seen(bubble).right() : seen(bubble).left(), y }, { right ? -1 : 0, 0 });
                            QVERIFY2(atStrip ? !isLine(side) : isLine(side), note("beside the strip", y).constData());
                        }
                        if (atStrip && !nearStripsEnd) { QCOMPARE(shown({ right ? strip->geometry().right() : strip->x(), y }, { right ? -1 : 0, 0 }), frame); }
                    }
                    for (const QRect& piece : { strip->geometry(), seen(bubble) })
                    {
                        for (int x = piece.left() + Round; x <= piece.right() - Round; x += 5)
                        {
                            QVERIFY2(isLine(shown({ x, piece.top() }, { 0, 0 })), note("above", x).constData());
                            QVERIFY2(isLine(shown({ x, piece.bottom() }, { 0, -1 })), note("below", x).constData());
                        }
                    }
                }
            }
        }
        shoot(topLevel(Strip), QStringLiteral("dock-edge-strip-%1-%2").arg(theme, appearance == Appearance::Dark ? u"dark" : u"light"));
        shell.dock->showPage(nullptr);

        // The handle has it too, and its corners bend without a step.
        shell.dock->collapse();
        QWidget* const handle = topLevel(Handle);
        const auto side = [&] { return handle->grab().toImage().pixelColor(0, handle->height() / 2); };
        QTRY_COMPARE(side().alpha(), 255);                  // It has come out of the screen's edge.
        QVERIFY(isLine(side()));
        for (const double scale : { 1.0, 1.25, 1.5, 1.75, 2.0 })
        {
            QImage image((QSizeF(handle->size()) * scale).toSize(), QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(scale);
            image.fill(Qt::transparent);
            handle->render(&image, {}, {}, QWidget::DrawChildren);
            const auto starts = [&](int y)
            {
                int x = 0;
                while (x < image.width() && image.pixelColor(x, y).alpha() < 128) { ++x; }
                return x;
            };
            for (int y = 1; y < image.height() / 2; ++y) { QVERIFY2(starts(y) <= starts(y - 1), qPrintable(QString::number(y))); }
            const int radius = handle->width() / 2;
            QVERIFY(starts(0) > 0);
            QCOMPARE(starts(qRound((radius + 2) * scale)), 0);
        }
    }

    void theAppsMarksCanBeSeen_data() { pictures_data(); }
    /** In the panel the open app has a mark in its own colour, on the ground of the window. */
    void theAppsMarksCanBeSeen()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        use(appearance, theme);
        Service service;
        const auto check = [&]
        {
            const QColor mark = theme::current().appColour(service);
            const double difference = contrast(mark, theme::colours().frame);
            QVERIFY2(difference >= (theme == QLatin1String("type") ? 3.0 : 2.8), qPrintable(service.icon + service.id + QStringLiteral(" %1").arg(difference)));
        };
        for (const catalog::App& app : catalog::all())
        {
            service.id = app.key;
            service.name = app.name;
            service.url = app.address;
            service.icon = catalog::iconOf(app);
            check();
        }
        service.icon.clear();
        service.url = QUrl(QStringLiteral("https://example.org/"));
        for (int other = 0; other < 40; ++other)
        {
            service.id = QStringLiteral("app-%1").arg(other);
            check();
        }
        // The icon of an app that rests is paler, and still to be recognised: this is what the owner of a light desktop reads the rail by.
        const IconLook rest = theme::current().iconLook(true);
        QVERIFY(rest.opacity < 1);
        QVERIFY(rest.opacity >= (appearance == Appearance::Light ? .8 : .65));
    }

    void wordsOnGlassCanBeRead_data() { pictures_data(); }
    /** Measured in the picture: against the lightest and the darkest point that lies below the words, on the frame and on a dialog. */
    void wordsOnGlassCanBeRead()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        for (const bool plain : { false, true })
        {
            glass::setUnwanted(plain);
            use(appearance, theme);
            const Theme& look = theme::current();
            const auto check = [&](const char* what, const QColor& ground, const QRectF& words, const QColor& ink, const std::function<void(QPainter&)>& paint)
            {
                for (const double scale : { 1.0, 1.5, 2.0 })
                {
                    QImage image(QSize(int(120 * scale), int(60 * scale)), QImage::Format_RGB32);
                    image.setDevicePixelRatio(scale);
                    image.fill(ground);
                    QPainter painter(&image);
                    paint(painter);
                    painter.end();
                    double least = 21;
                    QPoint where;
                    for (int y = int(words.top() * scale); y < int(words.bottom() * scale); ++y)
                    {
                        for (int x = int(words.left() * scale); x < int(words.right() * scale); ++x)
                        {
                            const double here = contrast(ink, image.pixelColor(x, y));
                            if (here < least) { least = here; where = { x, y }; }
                        }
                    }
                    QVERIFY2(least >= 4.5, qPrintable(QStringLiteral("%1 at %2: %3 in %4, %5").arg(QLatin1String(what)).arg(scale).arg(least).arg(where.x()).arg(where.y())));
                }
            };
            const QRectF shape(20, 15, 80, 28);
            const QRectF words = shape.adjusted(7, 5, -7, -5); // As far as a letter can reach.
            if (look.hasDrops()) { check("the drop", theme::colours().frame, words, theme::colours().ink, [&](QPainter& on) { look.paintDrop(on, shape, 14); }); }
            for (const ButtonLook button : { ButtonLook::Command, ButtonLook::Sign, ButtonLook::Large, ButtonLook::Main })
            {
                for (const double warmth : { 0.0, .5, 1.0, 1.5, 2.0 })
                {
                    const ControlState state { .over = warmth > 0, .down = warmth > 1, .warmth = warmth };
                    for (const QColor& ground : { theme::colours().frame, theme::colours().group })
                    {
                        check(qPrintable(QStringLiteral("button %1 with %2").arg(int(button)).arg(warmth)), ground, words, look.buttonText(button, state), [&](QPainter& on) { look.paintButton(on, shape, button, state); });
                    }
                }
            }
        }
    }

    void wordsOnShelvesCanBeRead_data() { pictures_data(); }
    /** Whatever goes under a shelf, or lies behind a menu: white, black, or the panel's own ink in letters and in lines. */
    void wordsOnShelvesCanBeRead()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        for (const bool plain : { false, true })
        {
            glass::setUnwanted(plain);
            use(appearance, theme);
            const Theme& look = theme::current();
            const Colours& colours = theme::colours();
            if (!look.hasShelves()) { QSKIP("Nothing goes under anything here."); }
            QImage menuBefore;
            const auto least = [&](const QImage& image, const QRectF& words, const QColor& ink)
            {
                double worst = 21;
                const double scale = image.devicePixelRatio();
                for (int y = int(words.top() * scale); y < int(words.bottom() * scale); ++y)
                {
                    for (int x = int(words.left() * scale); x < int(words.right() * scale); ++x) { worst = std::min(worst, contrast(ink, image.pixelColor(x, y))); }
                }
                return worst;
            };
            for (const double scale : { 1.0, 1.25, 1.5, 2.0 })
            {
                const auto draw = [&](const QSize& size, const QColor& ground, const std::function<void(QPainter&)>& paint)
                {
                    QImage image(size * scale, QImage::Format_RGB32);
                    image.setDevicePixelRatio(scale);
                    image.fill(ground);
                    QPainter painter(&image);
                    paint(painter);
                    painter.end();
                    return image;
                };
                for (const QColor& below : { QColor(Qt::white), QColor(Qt::black), colours.ink })
                {
                    for (const int stripes : { 0, 3, 12 })
                    {
                        const auto rows = [&](QPainter& on)
                        {
                            if (stripes == 0) { on.fillRect(QRectF(-20, -20, 400, 200), below); }
                            for (int y = -20; stripes > 0 && y < 100; y += 2 * stripes) { on.fillRect(QRectF(-20, y, 400, stripes), below); }
                        };
                        // As high as the one in the title bar, and as the one of the heading. Between their rims stand letters without a descender.
                        for (const auto& [high, letters] : { std::pair(34, 12), std::pair(44, 22) })
                        {
                            const QRectF shape(8, 8, 160, high);
                            const QImage image = draw({ 180, 60 }, colours.frame, [&](QPainter& on) { look.paintShelf(on, shape, QColor(0xe8, 0x79, 0x1c), rows); });
                            const QRectF words(shape.left() + 16, shape.center().y() - letters / 2.0, shape.width() - 32, letters);
                            const double ink = least(image, words, colours.ink);
                            const double quiet = least(image, words, colours.quiet);
                            QVERIFY2(ink >= 7 && quiet >= 4.5, qPrintable(QStringLiteral("%1 high over %2 in stripes of %3: %4, quiet %5").arg(high).arg(below.name()).arg(stripes).arg(ink).arg(quiet)));
                            if (plain) { QCOMPARE(image.pixelColor(image.rect().center()), colours.group); }
                        }
                    }
                    // It lies above the frame. With a shade inside its upper edge it would be a hole in it.
                    const QImage alone = draw({ 180, 60 }, colours.frame, [&](QPainter& on) { look.paintShelf(on, { 8, 8, 160, 34 }); });
                    const double inside = luminance(alone.pixelColor(QPointF(88 * scale, 11 * scale).toPoint())) / luminance(colours.frame);
                    QVERIFY2(inside >= .97, qPrintable(QString::number(inside)));
                    const QRectF body(4, 4, 172, 92);
                    const QRectF chosen(9, 36, 162, 32);
                    const QImage menu = draw({ 180, 100 }, below, [&](QPainter& on) { look.paintMenu(on, body, chosen, 1); });
                    // Nothing behind it is seen through, not even at the rim: what a window lies on cannot be bent.
                    const QImage full = menu.copy(QRectF(body.left() * scale, body.top() * scale, body.width() * scale, body.height() * scale).toAlignedRect().adjusted(2, 20 * scale, -2, -20 * scale));
                    if (!menuBefore.isNull() && menuBefore.size() == full.size()) { QCOMPARE(full, menuBefore); }
                    menuBefore = full;
                    QVERIFY(least(menu, body.adjusted(18, 11, -18, -60), colours.ink) >= 7);
                    QVERIFY(least(menu, body.adjusted(18, 11, -18, -60), colours.quiet) >= 4.5); // An entry that is off.
                    QVERIFY(least(menu, chosen.adjusted(13, 7, -13, -7), colours.ink) >= 7);
                    // By brightness alone it is seen which one is chosen: its ground, or the line around it.
                    const auto edge = [&](double around)    // The strongest point of it there.
                    {
                        double most = 1;
                        for (double y = around - 3; y < around + 5; y += 1 / scale) { most = std::max(most, contrast(menu.pixelColor(QPointF(90 * scale, y * scale).toPoint()), menu.pixelColor(QPointF(90 * scale, 28 * scale).toPoint()))); }
                        return most;
                    };
                    const double upper = edge(chosen.top());
                    const double lower = edge(chosen.bottom());
                    QVERIFY2(upper >= 1.1 && lower >= 1.4, qPrintable(QStringLiteral("%1, %2").arg(upper).arg(lower)));
                }
            }
        }
    }

    /** Below the title bar and at the foot. Only while something moves is anything painted, and a change below a shelf paints it whole once. */
    void rowsGoUnderTheShelves()
    {
        glass::setUnwanted(false);
        for (const Appearance appearance : { Appearance::Light, Appearance::Dark })
        {
            use(appearance, QStringLiteral("type"));
            Shell shell(true, { 1280, 800 });
            MainWindow* window = shell.window.get();
            for (ServiceRow& entry : shell.app.snapshot.services) { if (entry.state.status == ServiceStatus::Loading) { entry.state.status = ServiceStatus::Idle; } }
            shell.app.draw();
            auto* panel = window->findChild<PanelView*>();
            auto* title = window->findChild<TitleBarView*>();
            QCOMPARE(panel->mapTo(window, QPoint()), QPoint(theme::measures().rail, 0));
            const QWidget* reload = buttonNamed(title, QStringLiteral("Reload"));
            const QRect sign(reload->mapTo(window, QPoint()), reload->size());
            QCOMPARE(window->childAt(sign.center()), reload); // They stay above all that goes under them.
            const auto rim = [&]                             // Of the shelf, below the signs.
            {
                QTest::qWait(400);
                const QImage all = window->grab().toImage();
                const double scale = all.devicePixelRatio();
                return all.copy(QRectF(sign.left() * scale, (sign.bottom() - 3) * scale, 3 * sign.width() * scale, 5 * scale).toRect());
            };
            const QImage nothing = rim();
            int changed = 0;
            // A figure beside a shelf that hides its name would seem to belong to what is on the shelf.
            const auto beside = [&](int top, int bottom)
            {
                const QImage all = window->grab().toImage().convertToFormat(QImage::Format_RGB32);
                const double scale = all.devicePixelRatio();
                const int left = theme::measures().rail + panel->width() * 2 / 3;
                const int right = theme::measures().rail + panel->width() - 24;
                for (int y = int(top * scale); y < int(bottom * scale); ++y)
                {
                    for (int x = int(left * scale); x < int(right * scale); ++x) { if (all.pixelColor(x, y) != theme::colours().frame) { return QStringLiteral("%1, %2: %3").arg(x).arg(y).arg(all.pixelColor(x, y).name()); } }
                }
                return QString();
            };
            const QWidget* foot = buttonNamed(window, QStringLiteral("Go to the settings"));
            for (int position = 60; position < 160; position += 9)
            {
                panel->setScrollPosition(position);
                if (position == 60) { QTest::qWait(400); }  // The name of the app comes.
                QCOMPARE(beside(0, theme::measures().titleBar * 3 / 4), QString());
                if (foot->isVisible()) { QCOMPARE(beside(foot->mapTo(window, QPoint()).y() + 8, window->height()), QString()); }
            }
            for (const int position : { 14, 18, 22, 26, 30 })
            {
                panel->setScrollPosition(position);
                changed += rim() != nothing;
            }
            QVERIFY2(changed >= 3, qPrintable(QString::number(changed)));

            PaintCounter counter;
            qApp->installEventFilter(&counter);
            QTest::qWait(700);
            QCOMPARE(counter.paints, 0);
            window->findChild<QScrollArea*>()->update();
            for (QWidget* row : panel->findChildren<PanelRow*>()) { row->update(); }
            QTest::qWait(300);
            QVERIFY(counter.paints > 0);
            counter.paints = 0;
            QTest::qWait(300);
            QCOMPARE(counter.paints, 0);
            qApp->removeEventFilter(&counter);
        }
    }

    /** Where the panel stands still, its foot is the button to the settings or their heading: never half of the one over half of the other. */
    void theFootIsAButtonOrTheHeading()
    {
        glass::setUnwanted(false);
        for (const Appearance appearance : { Appearance::Light, Appearance::Dark })
        {
            use(appearance, QStringLiteral("type"));
            Shell shell(true, { 1280, 700 });
            MainWindow* window = shell.window.get();
            QTest::qWait(400);
            auto* panel = window->findChild<PanelView*>();
            QWidget* const foot = buttonNamed(window, QStringLiteral("Go to the settings"));
            const QWidget* heading = nullptr;
            for (const Label* one : panel->findChildren<Label*>()) { if (one->text() == QStringLiteral("Settings")) { heading = one; } }
            QVERIFY(foot && heading);
            const auto middle = [&](const QWidget* one) { return one->mapTo(window, one->rect().center()).y(); };
            const auto picture = [&](const QWidget* one, const QMargins& less)
            {
                const QImage all = window->grab(QRect(one->mapTo(window, QPoint()), one->size()) - less).toImage();
                return all.convertToFormat(QImage::Format_RGB32);
            };
            const QMargins inShelf(12, 14, 18, 16);
            const QImage button = picture(foot, inShelf);
            const int change = middle(heading) - middle(foot);
            QVERIFY(change > 60);
            auto* bar = panel->findChild<QScrollArea*>()->verticalScrollBar(); // As the wheel turns it.
            bar->setValue(change + 120);
            QVERIFY(atRest(panel));
            const QMargins letters(0, 4, 0, heading->height() / 4);
            const QImage word = picture(heading, letters);
            int buttons = 0;
            int headings = 0;
            for (int position = change - 60; position <= change + 60; position += 4)
            {
                bar->setValue(position);
                QVERIFY(atRest(panel));
                const QString what = QStringLiteral("%1 of %2").arg(position).arg(change);
                if (foot->isVisible()) { ++buttons; QVERIFY2(picture(foot, inShelf) == button, qPrintable(what)); }
                else { ++headings; QVERIFY2(picture(heading, letters) == word, qPrintable(what)); }
            }
            QVERIFY2(buttons >= 12 && headings >= 12, qPrintable(QStringLiteral("%1, %2").arg(buttons).arg(headings)));
        }
    }

    /** The battery saver begins, and one thing in the window is painted. Then nothing keeps its glass. */
    void plainGroundsComeEverywhereAtOnce()
    {
        glass::setUnwanted(false);
        use(Appearance::Dark, QStringLiteral("type"));
        Shell shell(true, { 1280, 800 });
        for (ServiceRow& entry : shell.app.snapshot.services) { if (entry.state.status == ServiceStatus::Loading) { entry.state.status = ServiceStatus::Idle; } }
        shell.app.draw();
        QTest::qWait(500);
        QWidget* const foot = buttonNamed(shell.window.get(), QStringLiteral("Go to the settings"));
        QVERIFY(foot);
        for (const bool plain : { true, false })
        {
            PaintCounter counter;
            foot->installEventFilter(&counter);
            glass::setUnwanted(plain);
            shell.window->findChild<TitleBarView*>()->update();
            QTRY_VERIFY(counter.paints > 0);
            foot->removeEventFilter(&counter);
        }
        QTest::qWait(300);
        PaintCounter counter;
        qApp->installEventFilter(&counter);
        QTest::qWait(300);
        qApp->removeEventFilter(&counter);
        QCOMPARE(counter.paints, 0);
    }

    /** One picture is kept for all sizes of a body: its corners, and between them one line again and again. It is what the whole one would be. */
    void aKeptPictureIsThatOfEverySize()
    {
        glass::Body body;
        body.tint = QColor(0x2e, 0x2a, 0x27);
        body.light = QColor(255, 250, 245, 150);
        body.dark = QColor(0, 0, 0, 60);
        body.shadow = QColor(0, 0, 0, 90);
        body.fall = 1;
        body.blur = 3;
        for (const double scale : { 1.0, 1.25, 2.0 })
        {
            for (const QSize& size : { QSize(44, 44), QSize(204, 266), QSize(260, 431), QSize(60, 26), QSize(28, 120), QSize(27, 27) })
            {
                const auto draw = [&](const glass::Below& below)
                {
                    QImage image(((QSizeF(size) + QSizeF(16, 16)) * scale).toSize(), QImage::Format_ARGB32_Premultiplied);
                    image.setDevicePixelRatio(scale);
                    image.fill(Qt::white);
                    QPainter painter(&image);
                    // On whole pixels, where the kept one lies as well.
                    const QRect place = QTransform::fromScale(scale, scale).mapRect(QRectF(QPointF(8, 8), size)).toRect();
                    glass::paint(painter, QRectF(place.x() / scale, place.y() / scale, place.width() / scale, place.height() / scale), 16, body, below);
                    painter.end();
                    return image;
                };
                const QImage kept = draw({});
                const QImage whole = draw([](QPainter&) {});
                for (int y = 0; y < kept.height(); ++y)
                {
                    for (int x = 0; x < kept.width(); ++x)
                    {
                        const QColor one = kept.pixelColor(x, y);
                        const QColor other = whole.pixelColor(x, y);
                        const int off = std::max({ std::abs(one.red() - other.red()), std::abs(one.green() - other.green()), std::abs(one.blue() - other.blue()) });
                        QVERIFY2(off <= 2, qPrintable(QStringLiteral("%1 x %2 at %3, pixel %4, %5: %6").arg(size.width()).arg(size.height()).arg(scale).arg(x).arg(y).arg(off)));
                    }
                }
            }
        }
    }

    /** Two bodies in one line: the gear's plate and the shelf of the button beside it, whose capitals stand in its middle. The shelf begins below that of the title bar. */
    void theHeadingAtTheFootIsLevelWithTheGear()
    {
        glass::setUnwanted(false);
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(Appearance::Dark, QStringLiteral("type"));
            Shell shell(true, { 1700, 900 });
            MainWindow* window = shell.window.get();
            QTest::qWait(500);
            const QWidget* foot = buttonNamed(window, QStringLiteral("Go to the settings"));
            const QWidget* gear = buttonNamed(window, QStringLiteral("Close the settings"));
            const QWidget* back = buttonNamed(window, QStringLiteral("Back"));
            QVERIFY(foot && gear && back);
            const QImage image = window->grab().toImage();
            const double dots = image.devicePixelRatio();
            const auto bright = [&](double x, double y) { return qGray(image.pixel(QPointF(x * dots, y * dots).toPoint())); };
            const auto edge = [&](QPointF at, QPointF step) // From outside, the first point that is lighter than the frame and its shadow.
            {
                const int frame = qGray(theme::colours().frame.rgb());
                for (int i = 0; i < 60 * dots; ++i, at += step / dots) { if (bright(at.x(), at.y()) > frame + 8) { return at; } }
                return QPointF(-1, -1);
            };
            const QPointF left = foot->mapTo(window, QPointF(0, 0));
            const QPointF middle = gear->mapTo(window, QPointF(gear->rect().center()) + QPointF(.5, .5));
            const double word = left.x() + theme::measures().margin;
            const double top = edge({ middle.x(), middle.y() - 25 * scale }, { 0, 1 }).y();
            QVERIFY(top > 0);
            double shelf = 0;                               // Where a letter of a row stands above it one would find that.
            for (int x = 10; x < 45; ++x) { shelf = std::max(shelf, edge({ word + x, middle.y() - 25 * scale }, { 0, 1 }).y()); }
            QVERIFY2(std::abs(shelf - top) <= 1, qPrintable(QStringLiteral("%1: %2 and %3").arg(scale).arg(shelf).arg(top)));
            const double begins = edge({ left.x() - 1, middle.y() }, { 1, 0 }).x();
            const double above = edge({ left.x() - 1, back->mapTo(window, QPointF(back->rect().center())).y() }, { 1, 0 }).x();
            QVERIFY2(begins > 0 && std::abs(begins - above) <= .5, qPrintable(QStringLiteral("%1 and %2").arg(begins).arg(above)));
            // The S reaches as far above the capitals as below them.
            double first = 0;
            double last = 0;
            for (double y = middle.y() - 20 * scale; y < middle.y() + 20 * scale; y += 1 / dots)
            {
                bool ink = false;
                for (double x = word; x < word + 12 * scale; x += 1 / dots) { ink = ink || bright(x, y) > 180; }
                if (ink && first == 0) { first = y; }
                if (ink) { last = y + 1 / dots; }
            }
            QVERIFY2(first > 0 && std::abs((first + last) / 2 - middle.y()) <= 1, qPrintable(QStringLiteral("%1: %2 .. %3 around %4").arg(scale).arg(first).arg(last).arg(middle.y())));
        }
    }

    /** Whatever its width and the size of the text, nothing in the bubble's bar lies on something else. */
    void theSignsOfTheBubbleHaveRoom()
    {
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(Appearance::Dark, QStringLiteral("type"));
            QWidget parent;
            const std::unique_ptr<BubbleBarView> bar = theme::current().createBubbleBar(&parent);
            BubbleBarState state { .service = preview::mockup().services.at(0).service, .name = QStringLiteral("Gmail"), .canGoBack = true, .hasApp = true };
            bar->render(state);
            parent.resize(900, 60);
            parent.show();
            // The press that sets the page zoom back stands apart from the shelf beside it, however large the figure is.
            state.zoomPercent = 200;
            bar->render(state);
            bar->setGeometry(0, 0, 890, theme::current().measure(40));
            bar->layout()->activate();
            const QWidget* back = buttonNamed(bar.get(), QStringLiteral("Back"));
            const QWidget* reload = buttonNamed(bar.get(), QStringLiteral("Reload"));
            QWidget* const row = buttonNamed(bar.get(), QStringLiteral("Zoom in"))->parentWidget();
            const auto buttons = row->findChildren<QAbstractButton*>();
            const int first = std::ranges::min(buttons, {}, &QWidget::x)->x();
            QVERIFY2(first >= 0, qPrintable(QStringLiteral("%1 at %2").arg(first).arg(scale)));
            QVERIFY(row->x() + first >= theme::current().shelfOf(back->geometry(), reload->geometry(), true).right() + 8);
            bool hadZoom = false;
            for (int width = 300; width <= 700; width += 7)
            {
                bar->setGeometry(0, 0, width, theme::current().measure(40));
                bar->layout()->activate();
                const QWidgetList parts = bar->findChildren<QWidget*>(Qt::FindDirectChildrenOnly);
                for (const QWidget* one : parts)
                {
                    if (one->isHidden()) { continue; }
                    QVERIFY2(one->x() >= 0 && one->geometry().right() < width, qPrintable(QStringLiteral("%1 at %2").arg(width).arg(scale)));
                    for (const QWidget* other : parts) { QVERIFY2(other == one || other->isHidden() || !other->geometry().intersects(one->geometry()), qPrintable(QStringLiteral("%1 at %2").arg(width).arg(scale))); }
                }
                const QWidget* zoom = buttonNamed(bar.get(), QStringLiteral("Zoom in"));
                QVERIFY(!hadZoom || zoom);                  // Once there is room for it, a wider bar has it too.
                hadZoom = zoom;
            }
            QVERIFY(hadZoom);
            state.hasApp = false;
            bar->render(state);
            QVERIFY(!buttonNamed(bar.get(), QStringLiteral("Zoom in")));
        }
    }

    /** In "Type" the tall letters are for headings, and all the rest has one size. A second one close to it looks like a mistake. */
    void aHeadingAndOneSizeForAllTheRest()
    {
        for (const double scale : { 1.0, 1.25 })
        {
            m_scale = scale;
            use(Appearance::Dark, QStringLiteral("type"));
            const Theme& theme = theme::current();
            QCOMPARE(theme.measures().small, theme.measures().body);
            QCOMPARE(theme.buttonFont(ButtonLook::Command), theme.font(Text::Body, false));
            Shell shell(true, { 1280, 800 });
            QTest::qWait(300);
            const auto* panel = shell.window->findChild<PanelView*>();
            QStringList headings;
            for (const Label* label : shell.window->findChildren<Label*>())
            {
                if (label->text().isEmpty()) { continue; }
                const bool isTall = label->font().families().constFirst() == QStringLiteral("Barlow Condensed");
                QVERIFY2(label->font().pixelSize() == theme.measure(isTall ? theme.measures().title : theme.measures().body), qPrintable(label->text()));
                if (isTall && panel->isAncestorOf(label)) { headings.append(label->text()); }
            }
            headings.sort();
            QCOMPARE(headings, QStringList({ QStringLiteral("Apps"), shell.app.snapshot.services.constFirst().service.name, QStringLiteral("Settings") }));
            const QWidget* foot = buttonNamed(shell.window.get(), QStringLiteral("Go to the settings"));
            QVERIFY(foot);
            QCOMPARE(foot->font(), theme.font(Text::Body, true)); // A button, and no heading.
        }
    }

    /** What lies on a shelf moves, and the shelf is painted by the bar below. Its old edge must not stay on the screen. */
    void noGlassStaysBehind()
    {
        glass::setUnwanted(false);
        for (const Appearance appearance : { Appearance::Dark, Appearance::Light })
        {
            use(appearance, QStringLiteral("type"));
            QWidget host;
            QPalette ground = host.palette();
            ground.setColor(QPalette::Window, theme::colours().frame);
            host.setPalette(ground);
            const std::unique_ptr<BubbleBarView> bubble = theme::current().createBubbleBar(&host);
            const std::unique_ptr<FindBarView> find = theme::current().createFindBar(&host);
            const std::unique_ptr<TitleBarView> title = theme::current().createTitleBar(&host);
            bubble->setGeometry(0, 0, 900, 40);
            find->setGeometry(0, 60, 700, 44);
            title->setGeometry(0, 120, 900, 40);
            BubbleBarState state { .service = preview::mockup().services.at(0).service, .name = QStringLiteral("P6"), .hasApp = true };
            bubble->render(state);
            find->setText(QStringLiteral("word"));
            find->setResult(1, 2);
            title->render({ .name = QStringLiteral("P6"), .service = state.service, .hasApp = true, .canDock = true });
            host.resize(900, 160);
            host.show();
            QVERIFY(QTest::qWaitForWindowExposed(&host));
            const auto isClean = [&]
            {
                QTest::qWait(500);                          // Until nothing moves.
                const QImage seen = host.screen()->grabWindow(host.winId()).toImage().convertToFormat(QImage::Format_RGB32);
                const QImage painted = host.grab().toImage().convertToFormat(QImage::Format_RGB32);
                if (seen.size() != painted.size()) { return false; }
                for (int y = 0; y < seen.height(); ++y)
                {
                    for (int x = 0; x < seen.width(); ++x)
                    {
                        if (std::abs(qGray(seen.pixel(x, y)) - qGray(painted.pixel(x, y))) > 2) { qWarning("%d, %d", x, y); return false; }
                    }
                }
                return true;
            };
            QVERIFY(isClean());
            state.name = QStringLiteral("A much longer name");
            bubble->render(state);
            find->setResult(123, 4567);
            title->showMessage(Message { .text = QString(12, QChar(u'm')) + QString(60, QChar(u'e')), .action = QStringLiteral("Restart now") });
            QVERIFY(isClean());
            state.name = QStringLiteral("P6");
            bubble->render(state);
            find->setResult(1, 2);
            title->showMessage(std::nullopt);
            QVERIFY(isClean());
        }
    }

    void aMenusDropGoesToWhatIsChosen()
    {
        glass::setUnwanted(false);
        use(Appearance::Dark, QStringLiteral("type"));
        QMenu menu;
        for (const char* word : { "Reload", "Sleep", "Edit", "Hide" }) { menu.addAction(QLatin1String(word)); }
        menu.actions().at(2)->setEnabled(false);
        menu.popup({ 40, 40 });
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        const auto isLit = [&](int index)                   // Beside the word, in the picture of the menu.
        {
            const QRect entry = menu.actionGeometry(menu.actions().at(index));
            const QImage image = menu.grab().toImage();
            return image.pixelColor(QPoint(entry.right() - 14, entry.center().y()) * image.devicePixelRatio()) == theme::colours().chosen;
        };
        for (int index = 0; index < 4; ++index) { QVERIFY(!isLit(index)); }
        menu.setActiveAction(menu.actions().at(0));
        QTRY_VERIFY(isLit(0));
        menu.setActiveAction(menu.actions().at(3));
        QTRY_VERIFY(isLit(3));
        QVERIFY(!isLit(0));
        QTest::qWait(500);
        PaintCounter counter;
        qApp->installEventFilter(&counter);
        QTest::qWait(500);
        qApp->removeEventFilter(&counter);
        QCOMPARE(counter.paints, 0);                        // It has arrived, and nothing runs.
        menu.setActiveAction(nullptr);
        QTRY_VERIFY(!isLit(3));

        motion::setReduced(true);
        const auto again = qScopeGuard([] { motion::setReduced(false); });
        menu.setActiveAction(menu.actions().at(0));
        QVERIFY(isLit(0));
        menu.setActiveAction(menu.actions().at(1));
        QVERIFY(isLit(1) && !isLit(0));
        menu.close();
    }

    void aSwitchTellsItsStateWithoutColour()
    {
        for (const Appearance appearance : { Appearance::Light, Appearance::Dark })
        {
            for (const bool plain : { false, true })
            {
                glass::setUnwanted(plain);
                use(appearance, QStringLiteral("type"));
                const QSize size = theme::measures().toggle;
                for (const QColor& ground : { theme::colours().frame, theme::colours().group })
                {
                    const auto draw = [&](double position)
                    {
                        QImage image(size * 2, QImage::Format_RGB32);
                        image.setDevicePixelRatio(2);
                        image.fill(ground);
                        QPainter painter(&image);
                        theme::current().paintSwitch(painter, QRectF(QPointF(0, 0), size), position, {});
                        painter.end();
                        return image;
                    };
                    const auto line = [&](const QImage& image, int x) // The strongest of the upper half.
                    {
                        double most = 0;
                        for (int y = 0; y < image.height() / 2; ++y) { most = std::max(most, contrast(image.pixelColor(x, y), ground)); }
                        return most;
                    };
                    // Beside the drop the groove is empty, with a line around it, or full; and the drop stands out from it and from the ground.
                    const QImage off = draw(0);
                    const int beside = off.width() * 8 / 10;
                    QCOMPARE(off.pixelColor(beside, off.height() / 2), ground);
                    QVERIFY2(line(off, beside) >= 3, qPrintable(QString::number(line(off, beside))));
                    QVERIFY2(line(off, off.width() * 3 / 10) >= 3, qPrintable(QString::number(line(off, off.width() * 3 / 10))));
                    const QImage on = draw(1);
                    const QColor full = on.pixelColor(on.width() * 2 / 10, on.height() / 2);
                    const QColor drop = on.pixelColor(on.width() * 7 / 10, on.height() / 2);
                    QVERIFY2(contrast(full, ground) >= 3, qPrintable(full.name()));
                    QVERIFY2(contrast(full, drop) >= 4.5, qPrintable(full.name() + drop.name()));
                    QVERIFY2(line(on, on.width() * 7 / 10) >= 3, qPrintable(QString::number(line(on, on.width() * 7 / 10))));
                }
            }
        }
    }

    /** By brightness alone, and also while the pointer is over another one. */
    void theOpenAppIsFound()
    {
        for (const Appearance appearance : { Appearance::Light, Appearance::Dark })
        {
            for (const bool plain : { false, true })
            {
                glass::setUnwanted(plain);
                use(appearance, QStringLiteral("type"));
                Service service;
                service.icon = QStringLiteral("builtin:gmail");
                // On the line from above through the middle of the plate, down to where the icon begins: the flat ground, and all of the edge.
                const auto look = [&](const ControlState& state)
                {
                    const int side = theme::measures().tile;
                    QImage image(QSize(side, side) * 2, QImage::Format_RGB32);
                    image.setDevicePixelRatio(2);
                    image.fill(theme::colours().frame);
                    QPainter painter(&image);
                    theme::current().paintPlate(painter, QRectF(0, 0, side, side), state, &service);
                    painter.end();
                    const int middle = image.width() / 2;
                    const int icon = side - theme::measures().tileIcon;
                    double edge = 0;
                    for (int y = 0; y < icon; ++y) { edge = std::max(edge, contrast(image.pixelColor(middle, y), image.pixelColor(middle, icon))); }
                    return std::pair(contrast(image.pixelColor(middle, icon), theme::colours().frame), edge);
                };
                const auto [ground, edge] = look({ .chosen = true });
                const auto [over, overEdge] = look({ .over = true, .warmth = 1 });
                QVERIFY2(ground >= 1.17, qPrintable(QString::number(ground)));
                QVERIFY2(over >= 1.05 && over < ground - .05, qPrintable(QStringLiteral("%1, open %2").arg(over).arg(ground)));
                QVERIFY2(edge >= overEdge * 1.15, qPrintable(QStringLiteral("%1, open %2").arg(overEdge).arg(edge)));
            }
        }
    }

    /** At rest its app lies on it, on the way below it. At the last step both are the same picture. */
    void aDropArrivesWithoutAJump()
    {
        for (const Appearance appearance : { Appearance::Light, Appearance::Dark })
        {
            use(appearance, QStringLiteral("type"));
            const Theme& look = theme::current();
            Service service;
            service.icon = QStringLiteral("builtin:discord");
            const QRectF plate(8, 8, 44, 44);
            const auto icon = [&](QPainter& on) { paintServiceIcon(on, plate.adjusted(6, 6, -6, -6), service, {}); };
            const auto draw = [&](const std::function<void(QPainter&)>& paint)
            {
                QImage image(120, 120, QImage::Format_RGB32);
                image.setDevicePixelRatio(2);
                image.fill(theme::colours().frame);
                QPainter painter(&image);
                paint(painter);
                return image;
            };
            const QColor trace = look.appColour(service);
            const QImage rests = draw([&](QPainter& on) { look.paintDrop(on, plate, 14, { .trace = trace }); icon(on); });
            const auto apart = [&](double bend)
            {
                const QImage moves = draw([&](QPainter& on) { look.paintDrop(on, plate, 14, { .trace = trace, .bend = bend }, icon); });
                int most = 0;
                for (int y = 0; y < moves.height(); ++y)
                {
                    for (int x = 0; x < moves.width(); ++x)
                    {
                        const QColor a = moves.pixelColor(x, y);
                        const QColor b = rests.pixelColor(x, y);
                        most = std::max({ most, std::abs(a.red() - b.red()), std::abs(a.green() - b.green()), std::abs(a.blue() - b.blue()) });
                    }
                }
                return most;
            };
            QVERIFY2(apart(0) <= 6, qPrintable(QString::number(apart(0))));
            QVERIFY(apart(1) > 40);
        }
    }

    void aUsualQuestionStaysOnOneLine()
    {
        use(Appearance::Dark, QStringLiteral("type"));
        Shell shell;
        Box box(QStringLiteral("Gmail"), QStringLiteral("Gmail wants to use the camera"), {}, { QStringLiteral("Block"), QStringLiteral("Allow") }, shell.window.get());
        box.setWarning();
        box.open();
        const auto* text = box.findChild<PlainText*>(QStringLiteral("boxText"));
        QVERIFY(text);
        QCOMPARE(text->heightForWidth(text->width()), theme::current().measure(32));
        box.reject();
    }

    /** The large letters make one word alone below a line look like a slip. */
    void aQuestionOfTwoLinesIsEven()
    {
        use(Appearance::Dark, QStringLiteral("type"));
        Shell shell;
        for (const char* question : { "Sign out of Google Calendar and clear its data?", "Slack wants to use your camera and microphone", "Close Messenger's open windows and put it to sleep?" })
        {
            Box box(QStringLiteral("Comms Hub"), QString::fromLatin1(question), {}, { QStringLiteral("Cancel"), QStringLiteral("OK") }, shell.window.get());
            box.open();
            auto* text = box.findChild<PlainText*>(QStringLiteral("boxText"));
            const int line = text->lineHeight();
            QCOMPARE(text->height(), 2 * line);
            const QImage image = text->grab().toImage();
            const double dots = image.devicePixelRatio();
            const auto end = [&](int index)                 // The last letter of a line.
            {
                for (int x = image.width() - 1; x >= 0; --x)
                {
                    for (int y = int((index * line + 6) * dots); y < int(((index + 1) * line - 8) * dots); ++y) { if (qGray(image.pixel(x, y)) > 140) { return x / dots; } }
                }
                return 0.0;
            };
            const double shorter = std::min(end(0), end(1));
            const double longer = std::max(end(0), end(1));
            QVERIFY2(shorter > longer * .6, qPrintable(QStringLiteral("%1: %2 and %3").arg(QString::fromLatin1(question)).arg(end(0)).arg(end(1))));
            box.reject();
        }
    }

    /** It lies over the others only while it glides, and at rest nothing runs and nothing is painted. */
    void aDropGlidesAndComesToRest()
    {
        use(Appearance::Dark, QStringLiteral("type"));
        Shell shell(true, { 1440, 900 }, preview::mockup());
        FakePage page;
        shell.window->showPage(&page);
        settle();
        const auto moving = [&] { return std::ranges::count_if(shell.window->findChildren<Drop*>(), [](const Drop* drop) { return drop->isMoving() && drop->isVisible(); }); };
        QCOMPARE(moving(), 0);
        QVERIFY(shell.app.snapshot.activeId != QStringLiteral("slack"));
        shell.app.selectService(QStringLiteral("slack"));
        QCOMPARE(moving(), 1);
        shell.app.selectService(QStringLiteral("calendar"));    // Another way, begun where it is.
        QCOMPARE(moving(), 1);
        QTRY_COMPARE(moving(), 0);
        QVERIFY(std::ranges::none_of(shell.window->findChildren<Drop*>(), [](const Drop* drop) { return drop->isVisible(); }));
        settle();
        PaintCounter counter;
        qApp->installEventFilter(&counter);
        QTest::qWait(400);
        qApp->removeEventFilter(&counter);
        QCOMPARE(counter.paints, 0);

        motion::setReduced(true);
        shell.app.selectService(QStringLiteral("slack"));
        QCOMPARE(moving(), 0);
        shell.window->showPage(nullptr);
    }

    /** From here to there in one piece: at once under way, never thin, never longer than a drop can be, and softly at rest. */
    void aGlideIsThatOfADrop()
    {
        const QRectF from(8, 2, 44, 44);
        for (const QRectF& to : { QRectF(8, 50, 44, 44), QRectF(8, 290, 44, 44), QRectF(120, 2, 90, 44) })
        {
            glass::Glide glide;
            glide.start(from, to);
            QVERIFY(QLineF(glide.at(0).topLeft(), from.topLeft()).length() < .01 && QLineF(glide.at(0).bottomRight(), from.bottomRight()).length() < .01);
            QCOMPARE(glide.at(glass::Glide::Ms), to);
            const double way = QLineF(from.center(), to.center()).length();
            double before = 0;
            for (int ms = 1; ms < int(glass::Glide::Ms); ++ms)
            {
                const QRectF now = glide.at(ms);
                const double done = QLineF(from.center(), now.center()).length() / way;
                QVERIFY2(done >= before - .002 && done <= 1.02, qPrintable(QStringLiteral("%1 ms: %2").arg(ms).arg(done)));
                QVERIFY(done - before < .02);               // No leap between two pictures.
                before = done;
                QVERIFY(now.width() >= 38 && now.height() >= 38);
                QVERIFY(now.width() <= std::max(from.width(), to.width()) + 27 && now.height() <= 71);
            }
            QVERIFY(QLineF(from.center(), glide.at(50).center()).length() > .15 * way);
            QVERIFY(QLineF(to.center(), glide.at(200).center()).length() < .12 * way);
            const QRectF last = glide.at(glass::Glide::Ms - 1);
            QVERIFY(QLineF(last.topLeft(), to.topLeft()).length() < .3 && QLineF(last.bottomRight(), to.bottomRight()).length() < .3);
        }
    }

    /** Somebody presses the next one while it is on its way: it neither jumps nor stands still. */
    void aGlideThatIsSentElsewhereKeepsItsSpeed()
    {
        const QRectF from(8, 2, 44, 44);
        for (const double when : { 20.0, 60.0, 110.0, 180.0 })
        {
            for (const QRectF& next : { QRectF(8, 290, 44, 44), QRectF(8, 2, 44, 44), QRectF(8, 50, 44, 44) })
            {
                glass::Glide glide;
                glide.start(from, { 8, 146, 44, 44 });
                const QRectF there = glide.at(when);
                const double pace = there.center().y() - glide.at(when - 1).center().y();
                glide.turn(when, next);
                QVERIFY2(std::abs(glide.at(0).center().y() - there.center().y()) < 4, qPrintable(QStringLiteral("%1 ms: %2").arg(when).arg(glide.at(0).center().y() - there.center().y())));
                QVERIFY(std::abs(glide.at(1).center().y() - glide.at(0).center().y() - pace) < .5);
                QCOMPARE(glide.at(glass::Glide::Ms), next);
            }
        }
    }

    void aTooltipHasAnEdge_data() { pictures_data(); }
    /** It has the colour of the text, so on a page of the other brightness nothing else says where it ends. */
    void aTooltipHasAnEdge()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        use(appearance, theme);
        Shell shell;
        QWidget* const tip = showTip(tile(shell.window.get(), shell.app.snapshot.services.constFirst().service.id));
        QVERIFY(tip);
        const QImage image = tip->grab().toImage();
        const QColor edge = image.pixelColor(0, image.height() / 2);
        QCOMPARE(image.pixelColor(3, image.height() / 2), theme::colours().ink);
        QCOMPARE(image.pixelColor(image.width() - 1, image.height() / 2), edge);
        QCOMPARE(image.pixelColor(image.width() / 2, 0), edge);
        QVERIFY(contrast(edge, theme::colours().ink) >= 4.5);
        QVERIFY2(std::abs(image.height() - theme::current().measure(32)) <= 1, qPrintable(QString::number(image.height()))); // Qt's own share of it hardly leaves room for more letters.
        QToolTip::hideText();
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

    void updatePictures_data() { pictures_data(); }

    /** The panel and the strip in every state of an update. */
    void updatePictures()
    {
        if (qEnvironmentVariableIsEmpty("COMMSHUB_SHOTS")) { QSKIP("COMMSHUB_SHOTS is not set."); }
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        use(appearance, theme);
        const QString folder = QString::fromLatin1(QTest::currentDataTag());
        QVERIFY(QDir(qEnvironmentVariable("COMMSHUB_SHOTS")).mkpath(folder));
        using Status = UpdateInfo::Status;
        const struct { const char* name; Status status; bool canInstall; } states[] = {
            { "1-available", Status::Available, true }, { "2-only-the-page", Status::Available, false }, { "3-fetching", Status::Fetching, true },
            { "4-installing", Status::Installing, true }, { "5-ready", Status::Ready, true }, { "6-failed", Status::InstallFailed, true },
            { "7-altered", Status::Altered, false } };
        FakePage page;
        Shell shell(true, { 1180, 760 }, mockup(theme, appearance));
        MainWindow* window = shell.window.get();
        window->showPage(&page);
        // The quiet ones first: they do not push an error away.
        window->showStatus(QStringLiteral("Comms Hub is now 2.1.0."), Tone::Info, { QStringLiteral("What's new"), [] {} });
        shoot(window, folder + QStringLiteral("/update-0-now"));
        for (const auto& state : states)
        {
            shell.app.snapshot.update = { state.status, QStringLiteral("2.1.0"), {}, state.canInstall, true };
            shell.app.draw();
            settle();
            for (QScrollArea* area : window->findChildren<QScrollArea*>()) { area->verticalScrollBar()->setValue(100000); }
            const UpdateInfo& info = shell.app.snapshot.update;
            if (state.status == Status::Ready) { window->showStatus(words::updateNews(info), Tone::Info, { words::restartLabel(info), [] {} }); }
            if (state.status == Status::Altered || state.status == Status::InstallFailed) { window->showStatus(words::updateNews(info), Tone::Error, {}); }
            shoot(window, folder + QStringLiteral("/update-") + QString::fromLatin1(state.name));
        }
        shell.app.snapshot.update = { Status::UpToDate, {}, {}, false, true };
        shell.app.draw();
        window->showStatus(words::wentBack(QStringLiteral("2.1.0"), QStringLiteral("2.0.3")), Tone::Error, { QStringLiteral("Open release page"), [] {} });
        shoot(window, folder + QStringLiteral("/update-8-went-back"));
        Box question(QStringLiteral("Comms Hub"), QStringLiteral("Restart Comms Hub?"), QStringLiteral("Slack has unsent text."),
                     { QStringLiteral("Cancel"), QStringLiteral("Restart") }, window);
        question.show();
        shoot(&question, folder + QStringLiteral("/update-9-question"));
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
            window->showStatus(QStringLiteral("Slack is asleep. No alerts until you open it."), Tone::Info, { QStringLiteral("Stay awake"), [] {} });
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

    void everythingFitsIntoTheSmallestWindow_data() { pictures_data(); }
    /** Nothing lies on anything else, and nothing outside, in the largest text as well. What there is no room for has gone. */
    void everythingFitsIntoTheSmallestWindow()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        for (const auto& [scale, systemBar] : { std::pair(1.0, false), std::pair(1.25, false), std::pair(1.5, false), std::pair(1.5, true) })
        {
            m_scale = scale;
            use(appearance, theme);
            HubSnapshot snapshot = crowded();
            snapshot.settings.systemTitleBar = systemBar;
            Shell shell(false, geometry::MainMinimum, snapshot);
            MainWindow* window = shell.window.get();
            QCOMPARE(window->size(), geometry::MainMinimum);
            FakePage page;
            window->showPage(&page);
            auto* const title = window->findChild<TitleBarView*>();
            const auto apart = [&](const char* when)
            {
                QVERIFY(atRest(window));
                settle();
                for (const QWidget* part : { static_cast<QWidget*>(title), static_cast<QWidget*>(window->findChild<RailView*>()), static_cast<QWidget*>(window->findChild<FindBarView*>()) })
                {
                    if (!part || !part->isVisible() || !window->rect().contains(QRect(part->mapTo(window, QPoint()), part->size()))) { continue; }
                    QList<QWidget*> all = part->findChildren<QWidget*>(Qt::FindDirectChildrenOnly);
                    all.removeIf([](const QWidget* one) { return !one->isVisible() || one->size().isEmpty(); });
                    QVERIFY(all.size() >= 3);
                    for (const QWidget* one : std::as_const(all))
                    {
                        const auto say = [&] { return QStringLiteral("%1 at %2, %3 (%4)").arg(QLatin1String(when)).arg(scale).arg(QLatin1String(one->metaObject()->className()), one->accessibleName()); };
                        QVERIFY2(part->rect().contains(one->geometry()), qPrintable(say()));
                        for (const QWidget* other : std::as_const(all)) { QVERIFY2(one == other || !one->geometry().intersects(other->geometry()), qPrintable(say() + u'/' + other->accessibleName())); }
                    }
                }
            };
            apart("nothing special");
            for (const auto& [text, offer] : { std::pair(QStringLiteral("Gmail tried to open a site without a click."), QStringLiteral("Open")),
                                               std::pair(QStringLiteral("A security update of the browser engine is waiting. Quit Comms Hub and start it again to use it."), QString()) })
            {
                window->showStatus(text, offer.isEmpty() ? Tone::Error : Tone::Info, { offer, [] {} });
                apart("with a message");
                if (QTest::currentTestFailed()) { return; }
                int beside = title->findChild<MessageStrip*>()->width();
                for (const QAbstractButton* button : title->findChild<MessageStrip*>()->findChildren<QAbstractButton*>())
                {
                    if (!button->isVisible()) { continue; }
                    QVERIFY(title->findChild<MessageStrip*>()->rect().contains(button->geometry()));
                    beside = std::min(beside, button->x());
                }
                QVERIFY2(beside >= theme::current().measure(125), qPrintable(QStringLiteral("%1: %2").arg(scale).arg(beside))); // Some words in two lines.
                QVERIFY(buttonNamed(title, QStringLiteral("Dismiss message")));
                window->findChild<Messages*>()->dismiss();
            }
            window->openFind();
            window->setFindResult(2, 7);
            apart("with the find bar");
            if (QTest::currentTestFailed()) { return; }
            QVERIFY(buttonNamed(window, QStringLiteral("Dock mode")) && buttonNamed(window, QStringLiteral("Reload")));

            // Every app comes into sight between the arrows of the list, and the two signs below it stay whole.
            QSet<QString> seen;
            for (int turn = 0; turn < 30; ++turn)
            {
                QVERIFY(atRest(window));
                for (AppTile* one : window->findChildren<AppTile*>())
                {
                    const QWidget* const hit = window->childAt(one->mapTo(window, one->rect().center()));
                    if (one->isVisible() && (hit == one || one->isAncestorOf(hit))) { seen.insert(one->id()); }
                }
                QAbstractButton* down = nullptr;
                for (QAbstractButton* one : window->findChild<RailView*>()->findChildren<QAbstractButton*>())
                {
                    const bool isArrow = one->isVisible() && one->isEnabled() && one->accessibleName().startsWith(QStringLiteral("More apps"));
                    if (isArrow && (!down || one->y() > down->y())) { down = one; }
                }
                if (!down || (turn > 0 && down->y() == 0)) { break; }
                QTest::mouseClick(down, Qt::LeftButton);
            }
            const auto enabled = std::ranges::count_if(snapshot.services, [](const ServiceRow& each) { return each.service.enabled; });
            QVERIFY2(seen.size() == enabled, qPrintable(QStringLiteral("%1: %2 of %3").arg(scale).arg(seen.size()).arg(enabled)));
            page.setParent(nullptr);
        }
    }

    void theSettingsTakeThePlaceOfThePage_data() { pictures_data(); }
    /** Where a page would get less than any can manage with beside them, it waits at its size until it is asked for. */
    void theSettingsTakeThePlaceOfThePage()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        for (const double scale : { 1.0, 1.5 })
        {
            m_scale = scale;
            use(appearance, theme);
            Shell shell(false, geometry::MainMinimum);
            MainWindow* window = shell.window.get();
            FakePage page;
            window->showPage(&page);
            page.setFocus();
            QVERIFY(atRest(window));
            const QSize whole = page.size();
            const auto placeOf = [&](const QWidget* one) { return QRect(one->mapTo(window, QPoint()), one->size()); };
            const auto covered = [&] { return atRest(window) && placeOf(&page).left() >= window->width() && page.size() == whole; };
            const auto back = [&] { return atRest(window) && !window->isSidebarOpen() && window->rect().contains(placeOf(&page)) && page.size() == whole; };
            const auto open = [&] { click(buttonNamed(window, QStringLiteral("Settings"))); settle(); };
            QVERIFY(back());
            open();
            QVERIFY(covered());
            const auto panel = [&] { return window->findChild<PanelView*>(); };
            QCOMPARE(placeOf(panel()).right(), window->rect().right());
            QCOMPARE(panel()->x(), window->findChild<RailView*>()->width());
            // What is typed now is not for the page, and Tab does not lead there.
            QVERIFY(!page.hasFocus());
            window->showPlaceholder({ .title = QStringLiteral("Gmail didn't load"), .offer = PagePlaceholder::Offer::Retry, .service = shell.app.snapshot.services.constFirst().service }, &page);
            QTRY_VERIFY(window->findChild<PageStateView*>());
            // Not for a moment either: an engine takes the keyboard on its own time.
            QStringList behind;
            QObject listener;
            connect(qApp, &QApplication::focusChanged, &listener, [&](QWidget*, const QWidget* now)
            {
                if (now && window->isAncestorOf(now) && placeOf(now).left() >= window->width()) { behind.append(QLatin1String(now->metaObject()->className())); }
            });
            for (QWidget* shown : { static_cast<QWidget*>(nullptr), static_cast<QWidget*>(&page) })
            {
                if (shown) { window->showPage(shown); }
                for (const Qt::Key key : { Qt::Key_Tab, Qt::Key_Backtab })
                {
                    QSet<const QWidget*> stops;
                    for (int stop = 0; stop < 60; ++stop)
                    {
                        QTest::keyClick(window->focusWidget() ? window->focusWidget() : window, key);
                        QVERIFY(window->focusWidget() && window->rect().contains(placeOf(window->focusWidget()).center()));
                        stops.insert(window->focusWidget());
                    }
                    QVERIFY2(behind.isEmpty(), qPrintable(behind.join(u' ')));
                    for (const char* name : { "Settings", "Close the settings", "Dock mode", "Add an app" })
                    {
                        const QWidget* const one = buttonNamed(window, QString::fromLatin1(name));
                        QVERIFY2(!one || !(one->focusPolicy() & Qt::TabFocus) || stops.contains(one), name);
                    }
                }
            }
            qApp->disconnect(&listener);
            // Whatever asks for the page brings it back: its app in the rail, moving in it, the search.
            click(tile(window, shell.app.snapshot.activeId));
            QVERIFY(back());
            open();
            click(tile(window, QStringLiteral("slack")));
            QVERIFY(back());
            open();
            click(buttonNamed(window, QStringLiteral("Reload")));
            QVERIFY(back());
            open();
            window->openFind();
            QVERIFY(atRest(window) && !window->isSidebarOpen() && window->findChild<FindBarView*>()->isVisible());
            QTest::keyClick(window->focusWidget(), Qt::Key_Escape);
            open();
            click(buttonNamed(window, QStringLiteral("Close the settings")));
            QVERIFY(back());
            QVERIFY(page.hasFocus());
            // With more room it stands beside them, and it goes when the room does.
            open();
            window->resize(theme::current().measure(980), 700);
            QVERIFY(atRest(window) && window->isSidebarOpen() && page.width() >= 320 && window->rect().contains(placeOf(&page)));
            QCOMPARE(placeOf(panel()).width(), theme::current().panelWidth());
            page.setFocus();
            window->resize(geometry::MainMinimum);
            QVERIFY(covered() && !page.hasFocus());
            page.setParent(nullptr);
        }
    }

    /** Behind the settings nobody sees an open find bar: there "Find in page" leads back to it and does not close it. */
    void findLeadsBackToItsBar()
    {
        for (const char* theme : { "soft", "type" })
        {
            use(Appearance::Dark, QString::fromLatin1(theme));
            Shell shell(false, { 700, 560 });
            MainWindow* window = shell.window.get();
            FakePage page;
            window->showPage(&page);
            window->openFind();
            const auto isFindOpen = [&] { const auto* bar = window->findChild<FindBarView*>(); return bar && bar->isVisible() && bar->isEnabled(); };
            QVERIFY(atRest(window) && isFindOpen());
            window->toggleSidebar();
            QVERIFY(atRest(window) && window->isPageCovered());
            click(buttonNamed(window, QStringLiteral("Find in page")));
            QVERIFY(atRest(window) && !window->isPageCovered() && isFindOpen());
            click(buttonNamed(window, QStringLiteral("Find in page")));
            QVERIFY(atRest(window) && !isFindOpen());
            page.setParent(nullptr);
        }
    }

    void aMessageLiesOnNoRows_data() { pictures_data(); }
    /** In a narrow window it is above the panel, whose rows go on below the title bar in one of the looks. */
    void aMessageLiesOnNoRows()
    {
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(appearance, theme);
            Shell shell(false, geometry::MainMinimum, crowded());
            MainWindow* window = shell.window.get();
            window->toggleSidebar();
            const auto say = [&] { window->showStatus(QStringLiteral("The file couldn't be saved: the disk is full."), Tone::Error); return atRest(window); };
            QVERIFY(say());
            auto* const strip = window->findChild<MessageStrip*>();
            QRect words(strip->mapTo(window, QPoint()), strip->size());
            words.setBottom(words.bottom() - 6);            // There its ground begins to fade.
            const auto picture = [&](int position)
            {
                window->findChild<PanelView*>()->setScrollPosition(position);
                return say() ? window->grab(words).toImage() : QImage(); // Said again: a slow machine takes longer than it stays.
            };
            const QImage alone = picture(0);
            QVERIFY(!alone.isNull());
            for (int position = 12; position <= 96; position += 12) { QVERIFY2(picture(position) == alone, qPrintable(QStringLiteral("%1 at %2").arg(position).arg(scale))); }
        }
    }

    void theSmallestWindowInPictures_data() { pictures_data(); }
    /** At its minimum: what may fold there, and what lies beside or below what. */
    void theSmallestWindowInPictures()
    {
        if (qEnvironmentVariableIsEmpty("COMMSHUB_SHOTS")) { QSKIP("COMMSHUB_SHOTS is not set."); }
        QFETCH(QString, theme);
        QFETCH(Appearance, appearance);
        const QString folder = QString::fromLatin1(QTest::currentDataTag());
        QVERIFY(QDir(qEnvironmentVariable("COMMSHUB_SHOTS")).mkpath(folder));
        FakePage page;
        for (const double scale : { 1.0, 1.25, 1.5 })
        {
            m_scale = scale;
            use(appearance, theme);
            Shell shell(false, geometry::MainMinimum, crowded());
            MainWindow* window = shell.window.get();
            const auto save = [&](const char* name) { shoot(window, QStringLiteral("%1/small%2-%3").arg(folder).arg(int(scale * 100)).arg(QLatin1String(name))); };
            window->showPage(&page);
            save("closed");
            window->showStatus(QStringLiteral("Gmail tried to open a site without a click."), Tone::Info, { QStringLiteral("Open"), [] {} });
            save("message");
            window->findChild<Messages*>()->dismiss();
            window->openFind();
            QTest::keyClicks(window->focusWidget(), QStringLiteral("swap"));
            window->setFindResult(2, 7);
            save("find");
            QTest::keyClick(window->focusWidget(), Qt::Key_Escape);
            window->toggleSidebar();
            save("open");
            window->showStatus(QStringLiteral("The file couldn't be saved: the disk is full."), Tone::Error);
            save("open-message");
            window->toggleSidebar();
            window->showPlaceholder({ .title = QStringLiteral("Can't reach A rather long name of an app"), .body = QStringLiteral("The address was not found. Check your connection, then try again."),
                                      .offer = PagePlaceholder::Offer::Retry, .error = QStringLiteral("ERR_NAME_NOT_RESOLVED"),
                                      .address = QStringLiteral("https://mail.example.com/mail/u/0/#inbox"), .service = preview::sample().services.constFirst().service });
            save("state");
            window->editService({});
            const QPointer<ServiceDialog> dialog = window->findChild<ServiceDialog*>();
            QVERIFY(dialog);
            shoot(dialog, QStringLiteral("%1/small%2-%3").arg(folder).arg(int(scale * 100)).arg(QStringLiteral("add")));
            dialog->close();
            settle();
            page.setParent(nullptr);
        }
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
                for (const auto& [name, id] : std::initializer_list<std::pair<const char*, const char*>> { { "command", "app.clear" }, { "switch", "app.awake" }, { "stepper", "app.zoom" },
                         { "app", "apps.discord" }, { "resting", "apps.tasks" }, { "choice", "settings.sleepAfter" }, { "slow", "settings.slow" }, { "colours", "settings.colours" } })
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
