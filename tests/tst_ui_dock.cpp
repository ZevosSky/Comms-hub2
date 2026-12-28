/**
 * @file tst_ui_dock.cpp
 * @brief The dock on a desktop with two screens: where it goes, what may cover it, whose the keyboard is, and pulling at it.
 */
#include "Screens.h"
#include "core/Geometry.h"
#include "ui_driver.h"

#include <QDialog>

using namespace hub;
using namespace driver;
using namespace Qt::StringLiterals;

namespace
{

const screens::Screen Left { u"left"_s, { 0, 0, 1920, 1080 } };
const screens::Screen Right { u"right"_s, { 1920, 0, 1280, 720 } };

ScreenId idOf(const screens::Screen& screen) { return ScreenWatch::idOf(*screens::named(screen.name)); }

QList<QWidget*> windowsOf(const QList<DockStage::Piece>& pieces)
{
    QList<QWidget*> windows;
    for (const DockStage::Piece& piece : pieces) { windows.append(piece.window); }
    return windows;
}

/** Presses at `grip`, moves the mouse to each place in turn, and lets go there. */
class Pull
{
public:
    explicit Pull(QWidget* grip) : m_grip(grip), m_mouse(grip->mapToGlobal(grip->rect().center())) { QTest::mousePress(grip, Qt::LeftButton); }

    void to(const QPoint& global)
    {
        m_mouse = global;
        const QPoint local = m_grip->mapFromGlobal(global);
        QMouseEvent move(QEvent::MouseMove, local, global, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(m_grip, &move);
    }
    void drop()
    {
        QMouseEvent release(QEvent::MouseButtonRelease, m_grip->mapFromGlobal(m_mouse), m_mouse, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(m_grip, &release);
    }

private:
    QWidget* m_grip;
    QPoint m_mouse;
};

QWidget* outline()
{
    for (QWidget* window : QApplication::topLevelWidgets()) { if (window->objectName() == "dockOutline"_L1 && window->isVisible()) { return window; } }
    return nullptr;
}

} // namespace

class TestDock : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase_data() { eachTheme(); }
    void initTestCase() { m_host = std::make_unique<ThemeHost>([] { return 1.0; }); }
    void init()
    {
        if (!screens::set({ Left, Right })) { QSKIP("This Qt cannot add screens."); }
        QFETCH_GLOBAL(const QString, theme);
        wear(theme);
    }
    void cleanup() { expectNoWindows(); }
    void cleanupTestCase() { m_host.reset(); }

    void onlyWhatIsWantedIsHandedOver()
    {
        Dock desk;
        desk.dock->setActive(true, false);                  // Folded from the start: the page's window is not even made.
        QCOMPARE(windowsOf(desk.stage.last()), QList<QWidget*> { topLevel(Handle) });
        QVERIFY(!topLevel(Bubble));
        QVERIFY(!desk.dock->isExpanded() && !desk.dock->window());

        desk.dock->expand();
        const QList<DockStage::Piece> open = desk.stage.last();
        QCOMPARE(open.size(), 3);
        QCOMPARE(open.at(0).window->objectName(), u"bubbleEdge"_s); // The lowest, right below the page.
        QCOMPARE(open.at(1).window, topLevel(Bubble));
        QCOMPARE(open.at(2).window, topLevel(Strip));
        QCOMPARE(open.at(0).size, open.at(1).size);
        QCOMPARE(open.at(0).inset, open.at(1).inset);
        QVERIFY(open.at(1).takesKeys && !open.at(0).takesKeys && !open.at(2).takesKeys);
        QVERIFY(!topLevel(Handle)->isVisible());

        desk.dock->collapse();
        QCOMPARE(windowsOf(desk.stage.last()), QList<QWidget*> { topLevel(Handle) });
        desk.dock->setActive(false);
        QVERIFY(desk.stage.last().isEmpty());
    }

    void onlyACallTakesTheKeyboard()
    {
        Dock desk;
        desk.dock->setActive(true);
        desk.dock->collapse();
        click(topLevel(Handle));
        QVERIFY(desk.dock->isExpanded());
        click(tile(topLevel(Strip), u"discord"_s));
        click(buttonNamed(topLevel(Strip), u"Move to the next corner"_s));
        QTest::qWait(50);
        QVERIFY(desk.stage.keysGiven.isEmpty());

        desk.dock->collapse();
        desk.dock->call();                                  // "Show dock", a second start, or a click on an alert.
        QVERIFY(desk.dock->isExpanded());
        QVERIFY(desk.stage.isCalled());
        QCOMPARE(desk.stage.keysGiven.size(), 1);
        QCOMPARE(desk.stage.keysGiven.first().first, topLevel(Bubble));
    }

    void aDoubleClickDoesOneThing()
    {
        Dock desk;
        desk.dock->setActive(true);
        desk.dock->collapse();
        const QPoint place = topLevel(Handle)->geometry().center();
        const QString before = desk.app.snapshot.activeId;
        Hand handle(place);                                 // The dock comes out below it, with an app or its ground there.
        handle.click();
        QVERIFY(desk.dock->isExpanded());
        QWidget* strip = topLevel(Strip);
        QWidget* there = strip->childAt(strip->mapFromGlobal(place));
        while (there && !qobject_cast<AppTile*>(there)) { there = there->parentWidget(); }
        QVERIFY(there);                                     // Else this looks at nothing.
        handle.click();
        handle.click();
        QCOMPARE(desk.app.snapshot.activeId, before);
        QVERIFY(desk.dock->isExpanded());

        // An app that is not open yet: the first click opens it, and the second one would fold the dock again.
        AppTile* discord = tile(strip, u"discord"_s);
        Hand app(discord);
        app.click();
        app.click();
        app.click();
        QCOMPARE(desk.app.snapshot.activeId, u"discord"_s);
        QVERIFY(desk.dock->isExpanded());
        app.click(1000);
        QVERIFY(!desk.dock->isExpanded());
    }

    void ourOwnFilmHidesIt_data()
    {
        QTest::addColumn<bool>("open");
        QTest::newRow("open") << true;
        QTest::newRow("folded") << false;
    }

    void ourOwnFilmHidesIt()
    {
        QFETCH(bool, open);
        Dock desk;
        desk.dock->setActive(true, open);
        const QList<QWidget*> before = windowsOf(desk.stage.last());
        QWidget film;
        film.show();
        film.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&film));

        desk.dock->setAway(true);
        QVERIFY(desk.stage.last().isEmpty());
        QCOMPARE(desk.dock->isExpanded(), open);
        QCOMPARE(desk.dock->window(), open ? topLevel(Bubble) : nullptr); // What the page asks from there still has a parent.

        // Nothing that happens meanwhile brings it back.
        screens::set({ Left });
        QTest::qWait(50);
        emit desk.stage.changed();
        desk.app.snapshot.settings.dockCorner = DockCorner::TopRight;
        desk.app.draw();
        screens::set({ Left, Right });
        QTest::qWait(50);
        for (const QWidget* window : before) { QVERIFY(!window->isVisible()); }

        desk.dock->setAway(false);
        QCOMPARE(windowsOf(desk.stage.last()), before);
        QCOMPARE(desk.stage.last().last().spot.corner, DockCorner::TopRight);
        QCOMPARE(desk.stage.keysGiven.size(), open ? 1 : 0); // The film had the keyboard, so its page keeps it.
    }

    void aFilmOnAnotherScreenGivesNoKeyboard()
    {
        // The user went on to another program while the film was running.
        Dock desk;
        desk.dock->setActive(true);
        desk.dock->setAway(true);
        QTRY_VERIFY(!QGuiApplication::focusWindow());
        desk.dock->setAway(false);
        QVERIFY(desk.stage.keysGiven.isEmpty());
    }

    void theCornerButtonGoesOnToTheNextScreen()
    {
        Dock desk;
        desk.app.snapshot.settings.dockCorner = DockCorner::BottomLeft;
        desk.app.draw();
        desk.dock->setActive(true);
        QStringList way;
        for (int press = 0; press < 9; ++press)
        {
            const QPoint place = desk.stage.placeOf(desk.stage.last().last()).center();
            const DockSpot spot = desk.stage.spotAt(place);
            way.append(u"%1 %2"_s.arg(spot.screen->name()).arg(int(spot.corner)));
            const Settings& settings = desk.app.snapshot.settings;
            QCOMPARE(settings.dockCorner, spot.corner);
            if (press > 3) { QCOMPARE(settings.dockScreen, idOf(press < 8 ? Right : Left)); }
            click(buttonNamed(topLevel(Strip), u"Move to the next corner"_s));
        }
        QCOMPARE(QSet<QString>(way.cbegin(), way.cend()).size(), 8); // Four corners on two screens.
        QCOMPARE(way.first(), way.last());
        QCOMPARE(desk.app.calls.count(u"settings"_s), 9);

        // On one screen it goes round and keeps the home it has, which may be a screen that is away.
        screens::set({ Left });
        QTRY_COMPARE(desk.stage.screen(), screens::named(Left.name));
        desk.app.snapshot.settings.dockScreen = ScreenId { u"away"_s, u""_s };
        desk.app.draw();
        for (int press = 0; press < 5; ++press) { click(buttonNamed(topLevel(Strip), u"Move to the next corner"_s)); }
        QCOMPARE(desk.app.snapshot.settings.dockScreen, (ScreenId { u"away"_s, u""_s }));
    }

    void itGoesHomeWhenItsScreenReturns()
    {
        Dock desk;
        desk.app.snapshot.settings.dockScreen = idOf(Right);
        desk.app.draw();
        desk.dock->setActive(true);
        QWidget* strip = topLevel(Strip);
        QTRY_VERIFY(Right.area.contains(strip->geometry())); // Before Qt 6.11 a widget learns a little later where it stands.
        const QRect home = strip->geometry();
        screens::set({ Left });
        QTRY_VERIFY(Left.area.contains(strip->geometry()));
        QVERIFY(Left.area.contains(seen(topLevel(Bubble))));
        QCOMPARE(desk.app.snapshot.settings.dockScreen.name, Right.name);
        screens::set({ Left, Right });
        QTRY_COMPARE(strip->geometry(), home);
    }

    void pulledToAnotherCorner_data()
    {
        QTest::addColumn<bool>("open");
        QTest::newRow("strip") << true;
        QTest::newRow("handle") << false;
    }

    void pulledToAnotherCorner()
    {
        QFETCH(bool, open);
        Dock desk;
        desk.app.snapshot.settings.dockCorner = DockCorner::BottomLeft;
        desk.app.draw();
        desk.dock->setActive(true, open);
        QWidget* const grip = open ? topLevel(Strip) : topLevel(Handle);
        const QRect before = grip->geometry();
        const qsizetype pieces = desk.stage.last().size();
        {
            Pull pull(grip);
            pull.to(grip->mapToGlobal(grip->rect().center()) + QPoint(2, 0)); // A hand that shakes.
            QVERIFY(!outline());
            pull.to({ 1800, 100 });
            QVERIFY(outline());
            QCOMPARE(desk.stage.last().size(), pieces + 1);
            QCOMPARE(outline()->geometry(), geometry::dockBounds(Left.area, DockCorner::TopRight, desk.app.snapshot.settings.dockHeight, topLevel(Strip) ? topLevel(Strip)->width() : outline()->width()));
            const int asked = desk.stage.applied;
            pull.to({ 1700, 120 });                         // Still the same corner.
            QCOMPARE(desk.stage.applied, asked);
            pull.to({ 3100, 600 });
            QTRY_VERIFY(Right.area.contains(outline()->geometry()) && outline()->x() > 2560 && outline()->y() > 0);
            QCOMPARE(grip->geometry(), before);             // The dock itself waits.
            QVERIFY(!desk.app.calls.contains(u"settings"_s));
            pull.drop();
        }
        QVERIFY(!outline());
        QCOMPARE(desk.app.snapshot.settings.dockCorner, DockCorner::BottomRight);
        QCOMPARE(desk.app.snapshot.settings.dockScreen, idOf(Right));
        QCOMPARE(desk.app.calls.count(u"settings"_s), 1);
        QTRY_VERIFY(Right.area.contains(grip->geometry()));
        QCOMPARE(desk.dock->isExpanded(), open);            // It was not a click.
        if (!open)
        {
            click(grip);
            QVERIFY(desk.dock->isExpanded());
        }
    }

    void theSignsCanBePulledAndPressed()
    {
        Dock desk;
        desk.app.snapshot.settings.dockCorner = DockCorner::BottomLeft;
        desk.app.draw();
        desk.dock->setActive(true);
        QAbstractButton* const full = buttonNamed(topLevel(Strip), u"Open full window"_s);
        QVERIFY(full);
        desk.app.calls.clear();
        {
            Pull pull(full);
            pull.to({ 100, 100 });
            QVERIFY(outline());
            QVERIFY(!full->isDown());
            pull.drop();
        }
        QCOMPARE(desk.app.calls, QStringList { u"settings"_s }); // Not what the button stands for.
        QCOMPARE(desk.app.snapshot.settings.dockCorner, DockCorner::TopLeft);
        click(full);
        QCOMPARE(desk.app.calls, (QStringList { u"settings"_s, u"full"_s }));
    }

    void aPullEndsWithTheWindow()
    {
        Dock desk;
        desk.dock->setActive(true);
        Pull pull(topLevel(Strip));
        pull.to({ 1800, 100 });
        QVERIFY(outline());
        desk.dock->setAway(true);
        QVERIFY(!outline());
        desk.dock->setAway(false);
        pull.drop();
        QVERIFY(!outline());
        QVERIFY(!desk.app.calls.contains(u"settings"_s));
    }

    void aPullEndsWithAQuestion()
    {
        Dock desk;
        desk.dock->setActive(true);
        QStringList sizes;
        QObject::connect(desk.dock.get(), &DockUi::bubbleResized, desk.dock.get(), [&](const QSize& size) { sizes.append(QStringLiteral("%1x%2").arg(size.width()).arg(size.height())); });
        const auto ask = [] { QDialog question; question.setModal(true); question.show(); settle(); };
        Pull pull(topLevel(Strip));
        pull.to({ 1800, 100 });
        QVERIFY(outline());
        ask();
        QVERIFY(!outline());
        pull.drop();
        QVERIFY(!desk.app.calls.contains(u"settings"_s));

        QWidget* const bubble = topLevel(Bubble);
        QTRY_VERIFY(!bubble->visibleRegion().isEmpty());
        const QSize before = seen(bubble).size();
        const bool atTheLeft = seen(bubble).center().x() < 960;
        const QPoint edge(atTheLeft ? bubble->width() - 2 : 2, bubble->height() / 2);
        QTest::mousePress(bubble, Qt::LeftButton, {}, edge);
        QTest::mouseMove(bubble, edge + QPoint(atTheLeft ? 60 : -60, 0));
        ask();
        QTRY_COMPARE(seen(bubble).size(), before);
        sizes.clear();
        QTest::mouseMove(bubble, edge + QPoint(atTheLeft ? 90 : -90, 0)); // Nobody holds it any more.
        QTest::mouseRelease(bubble, Qt::LeftButton, {}, edge);
        QCOMPARE(sizes, QStringList());
        QCOMPARE(seen(bubble).size(), before);
    }

    void theDockMayGoInTheMiddleOfAPull_data()
    {
        QTest::addColumn<bool>("open");
        QTest::newRow("strip") << true;
        QTest::newRow("handle") << false;
    }

    void theDockMayGoInTheMiddleOfAPull()
    {
        QFETCH(bool, open);
        Dock desk;
        desk.dock->setActive(true, open);
        Pull pull(topLevel(open ? Strip : Handle));
        pull.to({ 1800, 100 });
        QVERIFY(outline());
        desk.dock.reset();
        QVERIFY(!outline());
        QVERIFY(!desk.app.calls.contains(u"settings"_s));
    }

    void whereTheDesktopIsSlowAnOutlineShowsTheSize()
    {
        Dock desk;
        desk.stage.live = false;
        desk.app.snapshot.settings.dockCorner = DockCorner::BottomLeft;
        desk.app.snapshot.settings.bubbleSize = { 560, 520 };
        desk.app.draw();
        desk.dock->setActive(true);
        QObject::connect(desk.dock.get(), &DockUi::bubbleResized, desk.dock.get(), [&](const QSize& size) { desk.app.snapshot.settings.bubbleSize = size; desk.app.draw(); });
        QWidget* const bubble = topLevel(Bubble);
        QTRY_COMPARE(seen(bubble).size(), QSize(560, 520));
        const QRect before = bubble->geometry();
        const QPoint edge(bubble->width() - 2, bubble->height() / 2);
        QTest::mousePress(bubble, Qt::LeftButton, {}, edge);
        QTest::mouseMove(bubble, edge + QPoint(100, 0));
        QCOMPARE(bubble->geometry(), before);
        QVERIFY(outline());
        QCOMPARE(outline()->geometry(), seen(bubble).adjusted(0, 0, 100, 0));
        QTest::mouseRelease(bubble, Qt::LeftButton, {}, edge + QPoint(100, 0));
        QVERIFY(!outline());
        QCOMPARE(bubble->geometry(), before.adjusted(0, 0, 100, 0));
        QCOMPARE(desk.app.snapshot.settings.bubbleSize, QSize(660, 520));
    }

    void theFreeAreaDecides()
    {
        Dock desk;
        desk.dock->setActive(true);
        QWidget* const strip = topLevel(Strip);
        desk.stage.panels = { 0, 40, 0, 60 };
        emit desk.stage.changed();
        for (int press = 0; press < 4; ++press)
        {
            QVERIFY(QRect(0, 40, 1920, 980).contains(strip->geometry()));
            QVERIFY(QRect(0, 40, 1920, 980).contains(seen(topLevel(Bubble))));
            if (press < 3) { click(buttonNamed(strip, u"Move to the next corner"_s)); }
        }
    }

    void anotherThemeWhileItIsOpen()
    {
        QFETCH_GLOBAL(const QString, theme);
        Dock desk;
        desk.app.snapshot.settings.dockCorner = DockCorner::TopRight;
        desk.app.draw();
        desk.dock->setActive(true);
        QWidget* const strip = topLevel(Strip);
        QWidget* const bubble = topLevel(Bubble);
        for (const ThemeEntry& entry : ThemeHost::table())
        {
            if (entry.id == theme) { continue; }
            wear(entry.id);
            QCOMPARE(topLevel(Strip), strip);               // The same windows, so nothing flickers and the page stays.
            QCOMPARE(topLevel(Bubble), bubble);
            const QRect place = geometry::dockBounds(Left.area, DockCorner::TopRight, desk.app.snapshot.settings.dockHeight, theme::current().measure(theme::measures().dockStrip));
            QTRY_COMPARE(strip->geometry(), place);
            QTRY_COMPARE(seen(bubble).right() + 1, place.left()); // When it has arrived there.

            Pull pull(buttonNamed(strip, u"Move to the next corner"_s)); // One of the buttons that are new.
            pull.to({ 100, 100 });
            QVERIFY(outline());
            pull.drop();
            QCOMPARE(desk.app.snapshot.settings.dockCorner, DockCorner::TopLeft);
            desk.app.snapshot.settings.dockCorner = DockCorner::TopRight;
            desk.app.draw();
        }
    }

private:
    std::unique_ptr<ThemeHost> m_host;
};

QTEST_MAIN(TestDock)
#include "tst_ui_dock.moc"
