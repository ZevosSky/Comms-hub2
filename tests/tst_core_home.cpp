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

/** A monitor in real pixels, and what Qt makes of it: its corner stays, its size is divided by the scale. */
struct Monitor
{
    QRect pixels;
    double scale;
    ScreenArea area() const
    {
        const QRect all(pixels.topLeft(), (QSizeF(pixels.size()) / scale).toSize());
        return { all, all.adjusted(0, 0, 0, -48), scale };
    }
    QRect toPixels(const QRect& r) const { return { pixels.topLeft() + ((r.topLeft() - pixels.topLeft()).toPointF() * scale).toPoint(), (QSizeF(r.size()) * scale).toSize() }; }
    QRect fromPixels(const QRect& r) const { return { pixels.topLeft() + ((r.topLeft() - pixels.topLeft()).toPointF() / scale).toPoint(), (QSizeF(r.size()) / scale).toSize() }; }
    bool operator==(const Monitor&) const = default;
};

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

    void takenOffByTheUser()
    {
        const WindowPlacement large { { 2600, 100, 1400, 1100 }, true };
        Home home(Minimum, 0, large);
        const WindowPlacement half { { 0, 0, 960, 1152 }, false }, back { { 2600, 131, 1400, 1100 }, false };
        QVERIFY(!home.wasMaximized() && !home.isTakenOff(half, Two)); // Nobody has seen it yet.
        QVERIFY(!home.screensRested(large, false, Two));
        QVERIFY(home.wasMaximized() && home.isTakenOff(half, Two));
        QVERIFY(!home.isTakenOff(back, Two));               // The window manager counts its title bar.
        QVERIFY(!home.isTakenOff({ half.bounds, true }, Two)); // And this is only what lies below the maximised one.
        QVERIFY(!home.isTakenOff({ { 520, 52, 1400, 1100 }, false }, Laptop)); // Its old place is gone, so the system had to find one.
        QVERIFY(home.rested(half, Two));
        QCOMPARE(*home.place(), half);
        QVERIFY(!home.isTakenOff(back, Two));               // From here on it is a window as any other.

        Home wayland(Minimum, 0, large, false);
        QVERIFY(!wayland.screensRested(large, false, Two));
        QVERIFY(!wayland.isTakenOff(half, Two));            // There this is the desktop's word.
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

    /** The places are those that a run on Windows has shown: it moves a window in proportion to the screen, and rounds. */
    void manyModesOneAfterTheOther()
    {
        const auto screen = [](int width, int height) { return QList<ScreenArea> { monitor({ 0, 0, width, height }) }; };
        const WindowPlacement saved { { 60, 40, 900, 620 }, false };
        Window w { Home(Minimum, 0, saved), saved };
        w.screens(screen(1920, 1080));                      // The place is not new. That is no reason to know less about it.
        w.screens(screen(1024, 768), { 39, 27, 900, 620 });
        w.screens(screen(1680, 1050), { 63, 36, 900, 620 });
        w.screens(screen(1366, 768), { 52, 27, 900, 620 });
        QCOMPARE(w.moves, 0);                               // Good places, and nobody jumps.
        w.screens(screen(1920, 1080), { 72, 37, 900, 620 });
        QCOMPARE(w.here.bounds, saved.bounds);
    }

    /** A pop-out of 500 x 400 as it came through the scales on Windows, which rounds the size and the frame at every step. */
    void manyScalesOneAfterTheOther()
    {
        const auto scaled = [](double scale) { return QList<ScreenArea> { Monitor { { 0, 0, 1920, 1080 }, scale }.area() }; };
        const WindowPlacement placed { { 260, 150, 500, 400 }, false };
        Window w { Home({ 360, 320 }, 31, placed), placed };
        w.screens(scaled(1.0));
        w.screens(scaled(1.25), { 208, 126, 503, 402 });
        QCOMPARE(w.here.bounds, QRect(208, 126, 500, 400)); // Where the system has left it, and no larger.
        w.screens(scaled(1.5), { 174, 109, 504, 402 });
        QCOMPARE(w.here.bounds, QRect(174, 109, 500, 400));
        w.screens(scaled(1.75), { 150, 98, 506, 403 });
        QCOMPARE(w.here.bounds, QRect(150, 98, 500, 400));
        w.screens(scaled(1.0), { 260, 150, 498, 399 });
        QCOMPARE(w.here.bounds, placed.bounds);
    }

    /** The program starts with the user, and the screen gets its real size a moment later. */
    void theScreenIsStillComing()
    {
        const WindowPlacement saved { { 60, 40, 900, 620 }, false };
        Window w { Home(Minimum, 0, saved), saved };
        const QList<ScreenArea> now { monitor({ 0, 0, 1920, 1080 }) };
        w.home.screensChange(now);
        w.screens(now, { 112, 56, 900, 620 });              // Moved with the change, before it was at rest anywhere.
        QCOMPARE(w.here.bounds, saved.bounds);
    }

    /** A monitor that is off for a second: nothing comes to rest in between, but the system has moved the window twice. */
    void goneForAMoment()
    {
        Window w = opened({ 1700, 300, 850, 1000 }, Desk);
        w.home.screensChange(Game);
        w.screens(Desk, { 1693, 296, 850, 1000 });
        QCOMPARE(w.here.bounds, QRect(1700, 300, 850, 1000));
        w.home.screensChange(Desk);
        w.screens(Desk, { 5, 5, 850, 1000 });               // It was there all the time, so this is somebody else's good reason.
        QCOMPARE(w.here.bounds, QRect(5, 5, 850, 1000));
    }

    /** Resolutions, scales and a second monitor in any order, and a system that moves and rounds as it likes. */
    void nothingAddsUp()
    {
        const QList<QSize> sizes { { 640, 480 }, { 1024, 768 }, { 1280, 1024 }, { 1366, 768 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 } };
        const QList<double> scales { 1.0, 1.25, 1.5, 1.75, 2.0, 2.25 };
        quint32 seed = 20261228;
        const auto next = [&seed](int below) { seed = seed * 1664525u + 1013904223u; return int((seed >> 16) % quint32(below)); };
        const auto any = [&](QPoint corner) { return Monitor { { corner, sizes.at(next(int(sizes.size()))) }, scales.at(next(int(scales.size()))) }; };
        const auto hasRoom = [](const Monitor& one) { return Minimum.boundedTo(one.area().workArea.size()) == Minimum; };
        const auto arrangement = [&]
        {
            QList<Monitor> all { any({ 0, 0 }) };
            // One alone may be too small for the window.
            if (const Monitor other = any({ all.first().pixels.width(), next(200) - 100 }); hasRoom(all.first()) && hasRoom(other)) { all.append(other); }
            return all;
        };
        const auto areas = [](const QList<Monitor>& monitors) { QList<ScreenArea> all; for (const Monitor& one : monitors) { all.append(one.area()); } return all; };
        const auto below = [](const QRect& window, const QList<Monitor>& monitors)
        {
            const auto shared = [&](const Monitor& one) { const QRect both = one.area().area & window; return both.isEmpty() ? 0 : both.width() * both.height(); };
            return std::ranges::max(monitors, {}, shared);
        };

        for (const int titleBar : { 0, 31 })
        {
            QList<Monitor> monitors { { { 0, 0, 1920, 1080 }, 1.0 } };
            const WindowPlacement saved { { 60, 40, 900, 620 }, false };
            Window w { Home(Minimum, titleBar, saved), saved };
            w.screens(areas(monitors));
            QRect home = saved.bounds;
            Monitor homeScreen = monitors.first();
            int backs = 0;
            for (int step = 0; step < 2000; ++step)
            {
                if (next(20) == 0 && w.movable)             // The user puts it somewhere else, on the screens that are there now.
                {
                    const QRect room = areas(monitors).at(next(int(monitors.size()))).workArea.adjusted(0, titleBar, 0, 0);
                    const QSize size = QSize(800 + next(700), 560 + next(500)).boundedTo(room.size()).expandedTo(Minimum);
                    const QRect there(QPoint(room.x() + next(std::max(1, room.width() - size.width())), room.y() + next(std::max(1, room.height() - size.height()))), size);
                    if (there != w.here.bounds)
                    {
                        home = there;
                        w.user(home, areas(monitors));
                        homeScreen = below(home, monitors);
                    }
                }
                for (int changes = next(4) ? 1 : 3; changes > 0; --changes)
                {
                    const Monitor before = below(w.here.bounds, monitors);
                    monitors = next(3) ? arrangement() : QList<Monitor> { homeScreen };
                    w.home.screensChange(areas(monitors));
                    if (monitors.contains(before)) { continue; }
                    // In real pixels, and off by a few of them each time.
                    const Monitor now = next(3) ? monitors.first() : monitors.last();
                    QRect window = before.toPixels(w.here.bounds);
                    const double ratio = double(now.pixels.width()) / before.pixels.width();
                    window.moveTo(now.pixels.topLeft() + ((window.topLeft() - before.pixels.topLeft()).toPointF() * ratio).toPoint() + QPoint(next(3), next(3)));
                    window.setSize((QSizeF(window.size()) * now.scale / before.scale).toSize() + QSize(next(5), next(3)));
                    if (next(3) == 0) { window.setSize(window.size().boundedTo(now.pixels.size())); }
                    w.here.bounds = now.fromPixels(window);
                }
                w.movable = next(6) != 0;
                w.screens(areas(monitors));
                QCOMPARE(w.home.place()->bounds, home);
                if (!w.movable) { continue; }
                if (monitors.contains(homeScreen))
                {
                    QCOMPARE(w.here.bounds, home);
                    ++backs;
                    continue;
                }
                const QRect whole = w.here.bounds.adjusted(0, -titleBar, 0, 0);
                QVERIFY(std::ranges::any_of(areas(monitors), [&](const ScreenArea& s)
                {
                    const QRect room = s.workArea.adjusted(-8, 0, 8, 8);
                    // Only one that is as small as it can be may stick out, and never with its title bar.
                    const bool wide = whole.width() <= room.width(), high = whole.height() <= room.height();
                    return room.contains(whole.topLeft()) && (wide ? whole.right() <= room.right() : whole.width() == Minimum.width())
                        && (high ? whole.bottom() <= room.bottom() : w.here.bounds.height() == Minimum.height());
                }));
            }
            QVERIFY(backs > 500);
        }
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
