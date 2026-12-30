/**
 * @file tst_ui_dock.cpp
 * @brief The dock on a desktop with two screens: where it goes, what may cover it, whose the keyboard is, and pulling at it.
 */
#include "Screens.h"
#include "core/Geometry.h"
#include "ui_driver.h"

#include <QDialog>

#include <algorithm>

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

    /** Its button is in the strip as well. The page beside it stays what it is. */
    void anotherProgramIsOnlyAskedFor()
    {
        HubSnapshot snapshot = preview::sample();
        snapshot.programs = { { u"wechat"_s, 0 } };
        Dock desk(snapshot);
        desk.dock->setActive(true);
        const QString active = desk.app.snapshot.activeId;
        desk.app.calls.clear();
        AppTile* const wechat = tile(topLevel(Strip), u"program:wechat"_s);
        QVERIFY(wechat);
        click(wechat);
        QCOMPARE(desk.app.calls, QStringList { u"open program:wechat"_s });
        QCOMPARE(desk.app.snapshot.activeId, active);
        QVERIFY(desk.dock->isExpanded());                   // Whether it steps aside the program says, once the other one has started.
    }

    void onlyACallTakesTheKeyboard()
    {
        Dock desk;
        desk.dock->setActive(true);
        desk.dock->collapse();
        click(topLevel(Handle));
        QVERIFY(desk.dock->isExpanded());
        QVERIFY(!desk.stage.openedByCall);
        QTRY_VERIFY(!topLevel(Handle)->isVisible());        // As long as this could become a double click, the strip does not listen.
        click(tile(topLevel(Strip), u"discord"_s));
        click(buttonNamed(topLevel(Strip), u"Move to the next corner"_s));
        QTest::qWait(50);
        QVERIFY(desk.stage.keysGiven.isEmpty());

        desk.dock->collapse();
        desk.dock->call();                                  // "Show dock", a second start, or a click on an alert.
        QVERIFY(desk.dock->isExpanded());
        QVERIFY(desk.stage.isCalled());
        QVERIFY(desk.stage.openedByCall);                   // Else GNOME would put it below the film first.
        QCOMPARE(desk.stage.keysGiven.size(), 1);
        QCOMPARE(desk.stage.keysGiven.first().first, topLevel(Bubble));
        desk.dock->call();                                  // The same again while it is open.
        QCOMPARE(desk.stage.keysGiven.size(), 2);
        QVERIFY(desk.dock->isExpanded() && desk.stage.isCalled());

        // The user goes to another program before the dock has opened. Later it opens as always.
        desk.dock->collapse();
        screens::keyboardElsewhere();
        click(topLevel(Handle));
        QVERIFY(!desk.stage.isCalled() && !desk.stage.openedByCall);
        QCOMPARE(desk.stage.keysGiven.size(), 2);
    }

    /**
     * The second click of a double click on the handle comes when the strip may stand there already, or may not yet be drawn. It
     * must not reach another program behind, and must not open the app that is by chance under the mouse.
     */
    void aDoubleClickOnTheHandleOnlyOpens()
    {
        Dock desk;
        desk.dock->setActive(true, false);
        QWidget* const handle = topLevel(Handle);
        const QPoint mouse = handle->mapToGlobal(handle->rect().center());
        const auto hit = [&]                                // What the desktop does: whichever of our windows is the uppermost there.
        {
            const QList<QWidget*> windows = windowsOf(desk.stage.last());
            const auto at = std::find_if(windows.crbegin(), windows.crend(), [&](const QWidget* one) { return one->geometry().contains(mouse); });
            QVERIFY(at != windows.crend());
            QTest::mouseClick((*at)->windowHandle(), Qt::LeftButton, {}, (*at)->mapFromGlobal(mouse), 10); // Milliseconds after the last.
        };
        hit();
        QVERIFY(desk.dock->isExpanded());
        QCOMPARE(desk.stage.last().first().window, handle); // Below all of the dock, until the click cannot become a double click.
        QCOMPARE(desk.stage.last().size(), 4);
        QCOMPARE(desk.stage.placeOf(desk.stage.last().first()).center().y(), mouse.y());
        desk.app.calls.clear();
        for (int more = 0; more < 3; ++more) { hit(); }
        QCOMPARE(desk.app.calls, QStringList());
        QVERIFY(desk.dock->isExpanded());

        // Then the handle goes, and the strip listens.
        QTRY_VERIFY(!handle->isVisible());
        QTest::lastMouseTimestamp += QApplication::doubleClickInterval();
        QCOMPARE(desk.stage.last().size(), 3);
        const AppTile* const one = tile(topLevel(Strip), u"slack"_s);
        QTest::mouseClick(topLevel(Strip)->windowHandle(), Qt::LeftButton, {}, one->mapTo(topLevel(Strip), one->rect().center()));
        QCOMPARE(desk.app.calls, QStringList { u"select slack"_s });

        // Folded again at once, there is nothing left of it.
        desk.dock->collapse();
        click(handle);
        desk.dock->collapse();
        QCOMPARE(windowsOf(desk.stage.last()), QList<QWidget*> { handle });
        QVERIFY(handle->isVisible());
        QTest::qWait(QApplication::doubleClickInterval() + 100);
        QCOMPARE(windowsOf(desk.stage.last()), QList<QWidget*> { handle });

        // Opened in another way it is there at once.
        desk.dock->expand();
        QCOMPARE(desk.stage.last().size(), 3);
        desk.app.calls.clear();
        click(tile(topLevel(Strip), u"discord"_s));
        QCOMPARE(desk.app.calls, QStringList { u"select discord"_s });
    }

    /** GNOME loses a window now and then that is shown right after others have gone. So the handle never goes there. */
    void theHandleStaysWhereWindowsGetLost()
    {
        struct Hides : QObject
        {
            int count = 0;
            bool eventFilter(QObject*, QEvent* event) override { count += event->type() == QEvent::Hide; return false; }
        } hides;
        Dock desk;
        desk.stage.loses = true;
        desk.dock->setActive(true);
        QWidget* const handle = topLevel(Handle);
        QVERIFY(handle);
        handle->installEventFilter(&hides);
        const auto shows = [&]
        {
            QImage image(handle->size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            handle->render(&image, handle->mask().boundingRect().topLeft(), {}, QWidget::DrawChildren);
            return image.pixelColor(image.width() / 2, image.height() / 2).alpha() > 1;
        };
        for (int fold = 0; fold < 3; ++fold)
        {
            QCOMPARE(desk.stage.last().size(), 4);
            QCOMPARE(desk.stage.last().first().window, handle);
            QVERIFY(handle->isVisible() && !shows());
            desk.dock->setAway(true);                       // For the page's own film.
            QCOMPARE(windowsOf(desk.stage.last()), QList<QWidget*> { handle });
            QVERIFY(!shows());
            desk.dock->setAway(false);
            QCOMPARE(desk.stage.last().size(), 4);
            desk.dock->collapse();
            QCOMPARE(windowsOf(desk.stage.last()), QList<QWidget*> { handle });
            QTRY_VERIFY(shows());
            click(handle);
            QVERIFY(!shows());
            if (fold == 1) { QTest::qWait(QApplication::doubleClickInterval() + 100); } // Once the click is over, and twice before.
        }
        QCOMPARE(hides.count, 0);
        desk.dock->setActive(false);
        QVERIFY(desk.stage.last().isEmpty());
    }

    /** People double click on icons. A click on the open app puts the dock away, but not the second half of the click that opened it. */
    void aDoubleClickOnAnAppOpensIt()
    {
        Dock desk;
        desk.dock->setActive(true);
        Hand slack(tile(topLevel(Strip), u"slack"_s));
        desk.app.calls.clear();
        slack.click();
        slack.click();
        QCOMPARE(desk.app.calls, QStringList { u"select slack"_s });
        QVERIFY(desk.dock->isExpanded());
        slack.click(1000);
        QVERIFY(!desk.dock->isExpanded());
    }

    /** Folded, a dot says that there is something new, and the text how much. */
    void theHandleTellsOfNews()
    {
        for (const Appearance appearance : { Appearance::Dark, Appearance::Light })
        {
            QFETCH_GLOBAL(const QString, theme);
            wear(theme, appearance);
            Dock desk;
            for (ServiceRow& row : desk.app.snapshot.services) { row.badge = 0; }
            desk.app.draw();
            desk.dock->setActive(true, false);
            QWidget* const handle = topLevel(Handle);
            const auto words = [&] { return handle->accessibleName(); };
            const auto dot = [&]
            {
                handle->setAttribute(Qt::WA_UnderMouse, false); // The tests' mouse rests in this corner.
                handle->clearFocus();
                const QImage image = handle->grab().toImage().convertToFormat(QImage::Format_RGB32);
                const double scale = image.devicePixelRatio();
                return QColor(image.pixel(qRound(9 * scale), qRound((handle->height() / 2 - 28) * scale)));
            };
            const QColor ground = theme::colours().frame;
            QTRY_COMPARE(dot(), ground);
            QCOMPARE(words(), u"Open Comms Hub dock"_s);

            for (ServiceRow& row : desk.app.snapshot.services) { row.badge = row.service.id == "gmail"_L1 ? 5 : row.service.id == "slack"_L1 ? 3 : 0; }
            desk.app.draw();
            QCOMPARE(words(), u"Open Comms Hub dock: 8 unread"_s);
            QCOMPARE(handle->toolTip(), words());
            QTRY_VERIFY2(contrast(dot(), ground) >= 3.0, qPrintable(dot().name()));
            QVERIFY(dot().hslSaturation() > 80);
            shoot(handle, u"dock-handle-news-%1-%2"_s.arg(theme, appearance == Appearance::Dark ? u"dark"_s : u"light"_s));

            // Opened and folded again it is still there, and it goes when everything is read.
            desk.dock->expand();
            desk.dock->collapse();
            QTRY_VERIFY(contrast(dot(), ground) >= 3.0);
            for (ServiceRow& row : desk.app.snapshot.services) { row.badge = 0; }
            desk.app.draw();
            QTRY_COMPARE(dot(), ground);
        }
    }

    /** The click that folds it brings the keyboard as well, but only when the page is out of sight. */
    void aCallAfterFoldingTypesIntoThePage()
    {
        Dock desk;
        QWidget page;
        page.setFocusPolicy(Qt::StrongFocus);
        desk.dock->showPage(&page);
        desk.dock->setActive(true);
        QWidget* const bubble = topLevel(Bubble);
        click(buttonNamed(bubble, u"Collapse"_s));
        QVERIFY(!bubble->isVisible());
        screens::keyboardTo(bubble->windowHandle());
        screens::keyboardElsewhere();
        QVERIFY(qobject_cast<QAbstractButton*>(bubble->focusWidget())); // Then Space would press it.

        desk.dock->call();
        bubble->activateWindow();
        QTRY_COMPARE(QApplication::focusWidget(), &page);
        desk.dock->showPage(nullptr);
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
        QVERIFY(!desk.stage.isCalled());                    // And that is all: it does not stay above the next film of somebody else.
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

    /** It looks like a tab that can be pulled out, so that opens it. Pulled away from another place, the strip only stays where it is. */
    void theHandleCanBePulledOut()
    {
        Dock desk;
        desk.app.snapshot.settings.dockCorner = DockCorner::BottomLeft;
        desk.app.draw();
        desk.dock->setActive(true, false);
        const auto pullAtHome = [](QWidget* grip)
        {
            const QPoint from = grip->mapToGlobal(grip->rect().center());
            Pull pull(grip);
            pull.to(from + QPoint(150, 0));
            QVERIFY(outline());
            pull.drop();
        };
        pullAtHome(topLevel(Handle));
        QVERIFY(!outline());
        QVERIFY(desk.dock->isExpanded());
        QVERIFY(!desk.app.calls.contains(u"settings"_s));
        pullAtHome(topLevel(Strip));
        QVERIFY(desk.dock->isExpanded());
        QCOMPARE(desk.app.snapshot.settings.dockCorner, DockCorner::BottomLeft);
    }

    void theSignsCanBePulledAndPressed()
    {
        Dock desk;
        desk.app.snapshot.settings.dockCorner = DockCorner::BottomLeft;
        desk.app.draw();
        desk.dock->setActive(true);
        QAbstractButton* const next = buttonNamed(topLevel(Strip), u"Move to the next corner"_s);
        QVERIFY(next);
        desk.app.calls.clear();
        {
            Pull pull(next);
            pull.to({ 100, 100 });
            QVERIFY(outline());
            QVERIFY(!next->isDown());
            pull.drop();
        }
        QCOMPARE(desk.app.calls, QStringList { u"settings"_s });
        QCOMPARE(desk.app.snapshot.settings.dockCorner, DockCorner::TopLeft); // Where it was let go, and not one further.
        click(next);
        QCOMPARE(desk.app.calls, (QStringList { u"settings"_s, u"settings"_s }));
        QVERIFY(desk.app.snapshot.settings.dockCorner != DockCorner::TopLeft);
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

    void aQuestionOverThePageEndsAPressInTheStrip_data()
    {
        QTest::addColumn<QString>("on");
        QTest::addColumn<QPoint>("way");
        QTest::newRow("held") << u"discord"_s << QPoint();
        QTest::newRow("an app dragged") << u"discord"_s << QPoint(0, 120);
        QTest::newRow("the dock pulled") << QString() << QPoint(-600, -300);
    }

    /** The question stops the page only, so the strip hears nothing of it. Qt forgets the press all the same, in every window. */
    void aQuestionOverThePageEndsAPressInTheStrip()
    {
        QFETCH(const QString, on);
        QFETCH(const QPoint, way);
        Dock desk;
        desk.dock->setActive(true);
        QWidget* const strip = topLevel(Strip);
        const QStringList order = railOrder(strip);
        AppTile* const app = tile(strip, u"discord"_s);
        QAbstractButton* const sign = buttonNamed(strip, u"Move to the next corner"_s);
        QVERIFY(app && sign);
        QWidget* const held = on.isEmpty() ? static_cast<QWidget*>(sign) : app;
        const QPoint place = held->mapTo(strip, held->rect().center());
        const DockCorner corner = desk.app.snapshot.settings.dockCorner;
        desk.app.calls.clear();

        // To the window, as the system does it: which widget gets what is what Qt forgets.
        QWindow* const window = strip->windowHandle();
        QTest::mousePress(window, Qt::LeftButton, {}, place);
        QVERIFY(on.isEmpty() || app->isDown());
        if (!way.isNull()) { QTest::mouseMove(window, place + way); }
        QCOMPARE(app->cursor().shape() == Qt::ClosedHandCursor, !on.isEmpty() && !way.isNull());
        QCOMPARE(outline() != nullptr, on.isEmpty());
        {
            QDialog question(topLevel(Bubble));
            question.open();
            QVERIFY(QTest::qWaitForWindowExposed(&question));
            QTest::mouseMove(window, place + way + QPoint(0, 5));
            QTest::mouseRelease(window, Qt::LeftButton, {}, place + way);
            QVERIFY(!app->isDown() && !sign->isDown());
            QCOMPARE(app->cursor().shape(), Qt::PointingHandCursor);
            QVERIFY(!outline());
            QCOMPARE(desk.app.calls, QStringList());

            // The strip can still be used, and what was held does what it always does.
            QTest::mouseClick(window, Qt::LeftButton, {}, app->mapTo(strip, app->rect().center()));
            QCOMPARE(desk.app.calls.count(u"select discord"_s), 1);
        }
        QCOMPARE(railOrder(strip), order);
        QCOMPARE(desk.app.snapshot.settings.dockCorner, corner);
        QTest::mouseClick(window, Qt::LeftButton, {}, sign->mapTo(strip, sign->rect().center()));
        QVERIFY(desk.app.snapshot.settings.dockCorner != corner);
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

    void thePageLiesOnWholePixels()
    {
        FakePage page;
        Dock desk;
        desk.dock->setActive(true);
        desk.dock->showPage(&page);
        for (const DockCorner corner : { DockCorner::BottomRight, DockCorner::TopLeft })
        {
            desk.app.snapshot.settings.dockCorner = corner;
            for (const int dpi : { 120, 144, 168, 96 })
            {
                QVERIFY(screens::set({ { Left.name, Left.area, dpi }, Right }));
                for (int more = 0; more < 4; ++more)
                {
                    desk.app.snapshot.settings.bubbleSize = QSize(700 + more, 540 + more);
                    desk.app.draw();
                    QWidget* const bubble = topLevel(Bubble);
                    QVERIFY(atRest(bubble));
                    QTRY_COMPARE(seen(bubble).size(), desk.app.snapshot.settings.bubbleSize);
                    QTRY_COMPARE(page.devicePixelRatioF(), dpi / 96.0);
                    QVERIFY(isOnWholePixels(&page));
                    // Beside the page six pixels are there to pull at and one for the dock's line. It may leave up to three more free.
                    const QRect window = seen(bubble).translated(-bubble->pos());
                    const QRect inside(page.mapTo(bubble, QPoint(0, 0)), page.size());
                    QVERIFY(window.contains(inside));
                    QCOMPARE_LE(window.width() - inside.width(), 6 + 1 + 2 * 3);
                }
            }
        }
        desk.dock->showPage(nullptr);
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
