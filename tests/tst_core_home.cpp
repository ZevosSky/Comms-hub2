/**
 * @file tst_core_home.cpp
 * @brief Games, unplugged monitors, docks and turned screens against the decisions in Home.h.
 */
#include "core/Home.h"

#include <QTest>

#include <algorithm>

using namespace hub;

namespace
{

constexpr QSize Minimum { 800, 560 };

ScreenArea monitor(const QRect& area, double scale = 1.0, int bar = 48) { return { area, area.adjusted(0, 0, 0, -bar), scale }; }

const QList<ScreenArea> Desk { monitor({ 0, 0, 2560, 1440 }) };
const QList<ScreenArea> Game { monitor({ 0, 0, 1920, 1080 }) };
const QList<ScreenArea> Two { monitor({ 0, 0, 1920, 1200 }), monitor({ 1920, -120, 2560, 1440 }) };
const QList<ScreenArea> Laptop { monitor({ 0, 0, 1920, 1200 }) };

/** A window that does what it is told, and what user and system do to it. */
struct Window
{
    Home home { Minimum, 0 };
    WindowPlacement here;
    bool movable = true;
    int moves = 0;
    int saved = 0;

    void user(const QRect& bounds, const QList<ScreenArea>& screens) { here.bounds = bounds; saved += home.rested(here, screens); }
    void screens(const QList<ScreenArea>& now)
    {
        const auto to = home.screensRested(here, movable, now);
        if (!to) { return; }
        here.bounds = *to;
        ++moves;
        QVERIFY(!home.rested(here, now));                   // The echo of the move is not the user's wish.
        QVERIFY(!home.screensRested(here, movable, now));   // And one move is enough.
    }
    void screens(const QList<ScreenArea>& now, const QRect& movedBySystem) { here.bounds = movedBySystem; screens(now); }
};

Window opened(const QRect& bounds, const QList<ScreenArea>& screens)
{
    Window w;
    w.user(bounds, screens);
    return w;
}

} // namespace

class TestHome : public QObject
{
    Q_OBJECT

private slots:
    void gameSwitchesAndReturns()
    {
        Window w = opened({ 1700, 300, 850, 1000 }, Desk);
        QCOMPARE(w.saved, 1);
        w.screens(Game);
        QCOMPARE(w.here.bounds, QRect(1070, 32, 850, 1000));    // All of it can be seen, and it is no smaller than it was.
        QCOMPARE(w.home.place()->bounds, QRect(1700, 300, 850, 1000)); // This is what is saved, also if the computer crashes now.
        w.screens(Desk);
        QCOMPARE(w.here.bounds, QRect(1700, 300, 850, 1000));
        QCOMPARE(w.moves, 2);
    }

    void startedWhileAGameRuns()
    {
        Window w { Home(Minimum, 0, WindowPlacement { { 1700, 300, 850, 1000 }, false }), { { 1700, 300, 850, 1000 }, false } };
        w.screens(Game);
        QCOMPARE(w.here.bounds, QRect(1070, 32, 850, 1000));
        w.screens(Desk);
        QCOMPARE(w.here.bounds, QRect(1700, 300, 850, 1000));
    }

    void systemMovesItFirst()
    {
        // Windows may move windows itself. A good place is left alone, but it is not the user's.
        Window w = opened({ 1700, 300, 850, 1000 }, Desk);
        w.screens(Game, { 900, 10, 850, 1000 });
        QCOMPARE(w.moves, 0);
        QCOMPARE(w.home.place()->bounds, QRect(1700, 300, 850, 1000));
        w.screens(Desk);
        QCOMPARE(w.here.bounds, QRect(1700, 300, 850, 1000));
    }

    void userMovesItMeanwhile()
    {
        Window w = opened({ 1700, 300, 850, 1000 }, Desk);
        w.screens(Game);
        w.user({ 0, 0, 900, 700 }, Game);
        QCOMPARE(w.saved, 2);
        w.screens(Desk);
        QCOMPARE(w.here.bounds, QRect(0, 0, 900, 700));     // The last word was the user's.
    }

    void monitorUnpluggedAndBack()
    {
        Window w = opened({ 2600, 100, 1400, 1100 }, Two);
        w.screens(Laptop);
        QCOMPARE(w.here.bounds, QRect(520, 52, 1400, 1100));
        w.screens(Two);
        QCOMPARE(w.here.bounds, QRect(2600, 100, 1400, 1100));
    }

    void systemPutsItBack()
    {
        // Moved on the laptop's screen, then docked: Windows 11 and KWin remember a place of their own for the two screens.
        Window w = opened({ 100, 100, 900, 700 }, Laptop);
        w.screens(Two, { 2600, 100, 900, 700 });
        QCOMPARE(w.here.bounds, QRect(2600, 100, 900, 700));    // Theirs counts. No tug-of-war.
        QCOMPARE(w.moves, 0);
    }

    void savedOnAMonitorThatIsMissing()
    {
        // Started without the second monitor, or before it has woken up.
        const WindowPlacement saved { { 2600, 100, 1400, 1100 }, false };
        Window w { Home(Minimum, 0, saved), saved };
        w.screens(Laptop);
        QCOMPARE(w.here.bounds.size(), saved.bounds.size());
        QVERIFY(Laptop.first().workArea.contains(w.here.bounds));
        QCOMPARE(*w.home.place(), saved);
        w.screens(Two);
        QCOMPARE(w.here.bounds, saved.bounds);
    }

    void hiddenMeanwhile()
    {
        Window w = opened({ 2600, 100, 1400, 1100 }, Two);
        w.movable = false;                                  // In the tray or minimised.
        w.screens(Laptop);
        w.screens(Two);
        QCOMPARE(w.moves, 0);
        w.screens(Laptop);
        w.movable = true;                                   // Opened again.
        w.screens(Laptop);
        QCOMPARE(w.here.bounds, QRect(520, 52, 1400, 1100));
    }

    void maximisedMeanwhile()
    {
        Window w = opened({ 2600, 100, 1400, 1100 }, Two);
        w.here.maximized = true;
        QVERIFY(w.home.rested(w.here, Two));
        w.movable = false;
        w.screens(Laptop);                                  // The system gives it its new size.
        QCOMPARE(w.moves, 0);
        w.here.maximized = false;                           // Restored: not beside the only screen.
        w.movable = true;
        w.screens(Laptop);
        QVERIFY(Laptop.first().workArea.contains(w.here.bounds));
        QCOMPARE(*w.home.place(), (WindowPlacement { { 2600, 100, 1400, 1100 }, false })); // Not maximised at the next start.
    }

    void maximisedByTheUserWhileAway()
    {
        Window w = opened({ 1700, 300, 850, 1000 }, Desk);
        w.screens(Game);
        w.here.maximized = true;
        QVERIFY(w.home.rested(w.here, Game));
        QCOMPARE(*w.home.place(), (WindowPlacement { { 1700, 300, 850, 1000 }, true }));
    }

    void turnedScreen()
    {
        const QList<ScreenArea> turned { monitor({ 0, 0, 1440, 2560 }) };
        Window w = opened({ 1000, 200, 1500, 900 }, Desk);
        w.screens(turned);
        QCOMPARE(w.here.bounds, QRect(0, 200, 1440, 900));
        w.screens(Desk);
        QCOMPARE(w.here.bounds, QRect(1000, 200, 1500, 900));
    }

    void sizeAndScaleChangeTogether()
    {
        // 4K at 200 % becomes 1080p at 100 %. The window keeps its real pixels, so it is somewhere else on the logical screen.
        const QList<ScreenArea> sharp { monitor({ 0, 0, 1920, 1080 }, 2.0) };
        Window w = opened({ 900, 80, 900, 800 }, sharp);
        w.screens(Game, { 1800, 160, 900, 800 });
        QCOMPARE(w.here.bounds, QRect(900, 80, 900, 800));
        w.screens(sharp, { 450, 40, 900, 800 });
        QCOMPARE(w.here.bounds, QRect(900, 80, 900, 800));
    }

    void taskbarMoves()
    {
        QList<ScreenArea> top = Desk;
        top.first().workArea = top.first().area.adjusted(0, 48, 0, 0);
        Window w = opened({ 100, 100, 1200, 1000 }, Desk);
        w.screens(top);
        QCOMPARE(w.moves, 0);
    }

    void halfOutsideOnPurpose()
    {
        Window w = opened({ -200, 400, 1200, 900 }, Two);
        QList<ScreenArea> three = Two;
        three.append(monitor({ 4480, 0, 1920, 1080 }));
        w.screens(three);
        w.screens(Two);
        QCOMPARE(w.moves, 0);
    }

    void smallerThanTheMinimum()
    {
        // A remote desktop of 640 x 480: the title bar stays in sight, and nothing is lost.
        Window w = opened({ 1700, 300, 850, 1000 }, Desk);
        w.screens({ monitor({ 0, 0, 640, 480 }) });
        QCOMPARE(w.here.bounds, QRect(QPoint(0, 0), Minimum));
        w.screens(Desk);
        QCOMPARE(w.here.bounds, QRect(1700, 300, 850, 1000));
    }

    void sizeComesBackBeforeTheScreen()
    {
        Window w = opened({ 2600, 100, 1400, 1100 }, Two);
        w.screens({ monitor({ 0, 0, 1024, 768 }) });
        QCOMPARE(w.here.bounds.size(), QSize(1024, 720));
        w.screens(Laptop);
        QCOMPARE(w.here.bounds.size(), QSize(1400, 1100));
    }

    void managerCorrectsTheMove()
    {
        // A window manager may do something else than asked. That is not the user's wish, and what comes after it is.
        Home home(Minimum, 0);
        QVERIFY(home.rested({ { 2600, 100, 1400, 1100 }, false }, Two));
        QVERIFY(home.screensRested({ { 2600, 100, 1400, 1100 }, false }, true, Laptop));
        QVERIFY(!home.rested({ { 519, 75, 1400, 1100 }, false }, Laptop));
        QCOMPARE(home.place()->bounds, QRect(2600, 100, 1400, 1100));
        QVERIFY(home.rested({ { 5, 5, 900, 700 }, false }, Laptop));
        QCOMPARE(home.place()->bounds, QRect(5, 5, 900, 700));
    }

    /** Xfce does, silently. What the user does next is still the user's. */
    void managerRefusesTheMove()
    {
        const WindowPlacement here { { 100, 700, 1400, 700 }, false };
        for (const bool late : { false, true })
        {
            Home home(Minimum, 0, here);
            const std::optional<QRect> to = home.screensRested(here, true, Laptop);
            QVERIFY(to && *to != here.bounds);
            QVERIFY(!home.rested(here, Laptop));
            if (late) { QVERIFY(!home.rested({ *to, false }, Laptop)); } // Only slow, not refused.
            QVERIFY(home.rested({ { 5, 5, 1400, 700 }, false }, Laptop));
            QCOMPARE(home.place()->bounds, QRect(5, 5, 1400, 700));
        }
    }

    /** On Wayland every window says that it is at 0, 0, and a tiling desktop gives it another size than it had asked for. */
    void theDesktopAlonePlaces()
    {
        constexpr int TitleBar = 32;
        Home home({ 420, 320 }, TitleBar, WindowPlacement { { 0, 0, 420, 320 }, false }, false);
        QVERIFY(!home.screensRested({ { 0, 0, 420, 320 }, false }, true, Two));
        QVERIFY(!home.screensRested({ { 0, 0, 1916, 1076 }, false }, true, Two));
        QVERIFY(!home.screensRested({ { 0, 0, 1916, 1076 }, false }, true, Laptop));
        QVERIFY(home.rested({ { 0, 0, 2500, 1300 }, false }, Two)); // The size alone is worth remembering.
        QVERIFY(!home.screensRested({ { 0, 0, 2500, 1300 }, false }, true, Two));
        const std::optional<QRect> small = home.screensRested({ { 0, 0, 2500, 1300 }, false }, true, Laptop);
        QVERIFY(small && Laptop.first().area.contains(*small));
        const std::optional<QRect> large = home.screensRested({ { 0, 0, small->width(), small->height() }, false }, true, Two);
        QCOMPARE(large ? large->size() : QSize(), QSize(2500, 1300));
    }

    void noScreens()
    {
        Window w = opened({ 2600, 100, 1400, 1100 }, Two);
        w.screens({}, { 5, 5, 1400, 1100 });
        QCOMPARE(w.moves, 0);
        w.screens(Two);
        QCOMPARE(w.here.bounds, QRect(2600, 100, 1400, 1100));
    }

    void newWindowOutOfSight()
    {
        Window w;
        w.here.bounds = { 5000, 100, 900, 700 };
        w.screens(Desk);
        QVERIFY(Desk.first().workArea.contains(w.here.bounds));
        QVERIFY(!w.home.place());                           // A place nobody can see is nobody's wish.
    }

    void belowATitleBar()
    {
        Home home(Minimum, 31);
        home.rested({ { 1700, 300, 850, 1000 }, false }, Desk);
        const auto to = home.screensRested({ { 1700, 300, 850, 1000 }, false }, true, Game);
        QVERIFY(to);
        QCOMPARE(*to, QRect(1070, 32, 850, 1000));
        const auto top = home.screensRested({ *to, false }, true, { monitor({ 0, 0, 1920, 1030 }) });
        QVERIFY(top);
        QCOMPARE(top->top(), 31);
    }

    void anyOrderEndsAtHome()
    {
        // Monitors wake up one by one, in any order, and pass through sizes nobody chose. In the end all is as it was.
        const QList<QList<ScreenArea>> stages { Desk, Game, Laptop, { monitor({ 0, 0, 1024, 768 }) },
                                                { monitor({ 0, 0, 2560, 1440 }), monitor({ -1920, 0, 1920, 1200 }) }, {} };
        quint32 seed = 12345;
        const auto next = [&seed](quint32 below) { seed = seed * 1664525u + 1013904223u; return (seed >> 16) % below; };
        for (int run = 0; run < 20000; ++run)
        {
            const QRect bounds(1920 + int(next(1600)), -120 + int(next(400)), 800 + int(next(800)), 560 + int(next(600)));
            Window w = opened(bounds, Two);                 // On the second monitor, which none of the stages has.
            for (quint32 step = 1 + next(12); step > 0; --step)
            {
                const QList<ScreenArea>& screens = stages.at(next(quint32(stages.size())));
                if (next(3) == 0) { w.here.bounds.moveTo(int(next(3000)), int(next(900))); } // By the system.
                w.movable = next(4) != 0;
                w.screens(screens);
                QCOMPARE(w.home.place()->bounds, bounds);
                if (w.movable && !screens.isEmpty() && screens.first().area.width() > 1024)
                {
                    QVERIFY(std::ranges::any_of(screens, [&](const ScreenArea& s) { return s.workArea.adjusted(-8, 0, 8, 8).contains(w.here.bounds); }));
                }
            }
            w.movable = true;
            w.screens(Two);
            QCOMPARE(w.here.bounds, bounds);
            QCOMPARE(w.saved, 1);
        }
    }
};

QTEST_GUILESS_MAIN(TestHome)
#include "tst_core_home.moc"
