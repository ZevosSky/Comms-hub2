/**
 * @file tst_core_geometry.cpp
 * @brief Window placement: ports the geometry cases of tests/window-behavior, app-lifecycle and guest-ux.
 */
#include "core/Geometry.h"
#include "core/Home.h"

#include <QTest>

#include <cmath>
#include <limits>
#include <tuple>

using namespace hub;

namespace
{

constexpr double Scales[] = { 1, 1.25, 1.5, 1.75, 2, 2.25, 2.5, 3, 3.5, 4 }; ///< That Windows offers.

/** How many pixels a page of Edge is laid out for in a window that has `pixels`. */
int laidOut(int pixels, double scale) { return int(std::ceil(std::ceil(pixels / scale) * scale)); }

constexpr DockCorner Corners[] = { DockCorner::TopLeft, DockCorner::TopRight, DockCorner::BottomLeft, DockCorner::BottomRight };

/** Where the main window opens. `areas` begin with those of the main screen. */
QRect restore(const std::optional<WindowPlacement>& saved, const QList<QRect>& areas, int titleBar = geometry::TitleBar)
{
    const WindowPlacement place = geometry::mainPlace(saved, areas, titleBar);
    QList<ScreenArea> screens;
    for (const QRect& area : areas) { if (!area.isEmpty()) { screens.append({ area, area }); } }
    return Home(geometry::MainMinimum, titleBar, place).screensRested(place, true, screens).value_or(place.bounds);
}

} // namespace

class TestGeometry : public QObject
{
    Q_OBJECT

private slots:
    /** The sizes are those of a pop-out on Windows whose scale has changed since the program started. */
    void whatTheFrameHides()
    {
        using geometry::hiddenPart;
        QCOMPARE(hiddenPart({ 500, 400 }, { 625, 500 }, 1.25), QMargins());
        QCOMPARE(hiddenPart({ 500, 400 }, {}, 1.25), QMargins());           // Not on this system.
        QCOMPARE(hiddenPart({ 503, 402 }, { 627, 502 }, 1.25), QMargins(0, 0, 2, 1));
        QCOMPARE(hiddenPart({ 507, 402 }, { 755, 603 }, 1.5), QMargins(0, 0, 4, 0));
        QCOMPARE(hiddenPart({ 513, 403 }, { 890, 706 }, 1.75), QMargins(0, 0, 5, 0));
        QCOMPARE(hiddenPart({ 494, 400 }, { 500, 400 }, 1.0), QMargins(0, 0, -6, 0));
        for (const double scale : { 1.0, 1.25, 1.5, 1.75, 2.0, 2.25, 3.0 })
        {
            for (int pixels = 200; pixels < 3000; ++pixels)
            {
                // What Qt makes of the rest in real pixels fits, and what is left over is no more than a line.
                const int units = 9999 - hiddenPart({ 9999, 9999 }, { pixels, pixels }, scale).right();
                const int covered = qRound(units * scale);
                QVERIFY(covered <= pixels && pixels - covered < std::ceil(scale));
            }
        }
    }

    void dockSitsInItsCorner()
    {
        const QRect area(0, 0, 1280, 900);
        QCOMPARE(geometry::dockBounds(area, DockCorner::BottomLeft, 420), QRect(0, 462, 56, 420));
        QCOMPARE(geometry::dockBounds(area, DockCorner::TopLeft, 420), QRect(0, 18, 56, 420));
        QCOMPARE(geometry::dockBounds(area, DockCorner::TopRight, 420), QRect(1224, 18, 56, 420));
        QCOMPARE(geometry::dockBounds(area, DockCorner::BottomRight, 420), QRect(1224, 462, 56, 420));
        QCOMPARE(geometry::dockBounds(area, DockCorner::BottomRight, 420, 60), QRect(1220, 462, 60, 420)); // Another theme, or larger text.
        QCOMPARE(geometry::dockBounds(QRect(-1920, 40, 1920, 300), DockCorner::BottomRight, 720), QRect(-56, 58, 56, 264));
    }

    void bubbleOpensBesideTheDock()
    {
        const QRect area(0, 0, 1280, 900);
        const QRect dock = geometry::dockBounds(area, DockCorner::BottomLeft, 420);
        QCOMPARE(geometry::bubbleBounds(area, dock, DockCorner::BottomLeft, QSize(980, 820)), QRect(56, 62, 980, 820));

        for (const QRect& screen : { area, QRect(-1280, 25, 1280, 700), QRect(1920, -200, 3840, 2100) })
        {
            for (const DockCorner corner : Corners)
            {
                const QRect strip = geometry::dockBounds(screen, corner, 420);
                const QRect bubble = geometry::bubbleBounds(screen, strip, corner, QSize(980, 820));
                QVERIFY(screen.contains(strip));
                QVERIFY(screen.contains(bubble));
                QVERIFY(!strip.intersects(bubble));
            }
        }
    }

    void aPointHasANearestCorner()
    {
        const QRect screen(-1920, 40, 1920, 1080);
        QCOMPARE(geometry::cornerAt({ -1920, 40 }, screen), DockCorner::TopLeft);
        QCOMPARE(geometry::cornerAt({ -1, 40 }, screen), DockCorner::TopRight);
        QCOMPARE(geometry::cornerAt({ -1920, 1119 }, screen), DockCorner::BottomLeft);
        QCOMPARE(geometry::cornerAt({ -1, 1119 }, screen), DockCorner::BottomRight);
        QCOMPARE(geometry::cornerAt({ -959, 579 }, screen), DockCorner::TopRight); // Just beyond the middle, just above it.
        QCOMPARE(geometry::cornerAt({ 5000, -5000 }, screen), DockCorner::TopRight); // Beside the screen.
        for (const DockCorner corner : Corners)
        {
            QCOMPARE(geometry::cornerAt(geometry::dockBounds(screen, corner, 420).center(), screen), corner);
        }
    }

    void aScreenIsRecognised()
    {
        const ScreenId laptop { QStringLiteral("eDP-1"), QStringLiteral("BOE/0x0BCA/") };
        const ScreenId office { QStringLiteral("DP-1"), QStringLiteral("Dell Inc./DELL U2720Q/ABC123") };
        const ScreenId home { QStringLiteral("DP-1"), QStringLiteral("LG Electronics/27GL850/7") };
        const ScreenId silent { QStringLiteral("DP-2"), QString() };
        QCOMPARE(geometry::findScreen(office, { laptop, office }), 1);
        QCOMPARE(geometry::findScreen(office, { laptop, { QStringLiteral("HDMI-A-1"), office.monitor } }), 1); // Another connector.
        QCOMPARE(geometry::findScreen(office, { laptop, home }), -1);   // Another monitor at the same connector.
        QCOMPARE(geometry::findScreen(office, { laptop, { office.name, QString() } }), -1);
        QCOMPARE(geometry::findScreen({}, { laptop, office }), -1);     // Nothing chosen,
        QCOMPARE(geometry::findScreen(office, {}), -1);                 // nothing there.
        QCOMPARE(geometry::findScreen(silent, { laptop, silent }), 1);
        QCOMPARE(geometry::findScreen(silent, { { QStringLiteral("DP-3"), QString() } }), -1); // Two that say nothing are not the same.
        // Two equal monitors without a serial number: the connector decides, and any of them is better than none.
        const ScreenId one { QStringLiteral("DP-1"), QStringLiteral("Dell Inc./DELL U2720Q/") };
        const ScreenId two { QStringLiteral("DP-2"), one.monitor };
        QCOMPARE(geometry::findScreen(two, { one, two }), 1);
        QCOMPARE(geometry::findScreen(two, { laptop, one }), 1);
    }

    void bubbleSizeHasLimits()
    {
        QCOMPARE(geometry::clampBubble(QSize(980, 820), QRect(0, 0, 300, 250)), QSize(236, 214));
        QCOMPARE(geometry::clampBubble(QSize(980, 820), QRect(0, 0, 300, 250), 72), QSize(220, 214));
        const QRect huge(0, 0, 100000, 100000);
        QCOMPARE(geometry::clampBubble(QSize(1, 1), huge), QSize(560, 520));
        QCOMPARE(geometry::clampBubble(QSize(99999, 99999), huge), QSize(3840, 2160));
        QCOMPARE(geometry::clampBubble(QSize(), huge), QSize(980, 820));
        QVERIFY(!geometry::clampBubble(QSize(980, 820), QRect()).isEmpty());
    }

    void triggerIsCentredOnTheDock()
    {
        const QRect area(0, 0, 1280, 900);
        QCOMPARE(geometry::triggerBounds(area, DockCorner::BottomLeft, 420), QRect(0, 616, 18, 112));
        QCOMPARE(geometry::triggerBounds(area, DockCorner::TopRight, 420), QRect(1262, 172, 18, 112));
        QCOMPARE(geometry::triggerBounds(area, DockCorner::BottomLeft, 700), QRect(0, 476, 18, 112));
        for (const DockCorner corner : Corners)
        {
            const QRect low(0, 0, 200, 90);
            const QRect trigger = geometry::triggerBounds(low, corner, 420);
            QVERIFY(low.contains(trigger));
            QCOMPARE(trigger.height(), 54);
        }
    }

    void theDockLooksLikeOneShape()
    {
        const auto corners = [](const geometry::RoundCorners& c) { return QList<bool> { c.topLeft, c.topRight, c.bottomLeft, c.bottomRight }; };
        const auto of = [](const QRect& strip, const QRect& bubble, DockCorner corner) { return geometry::dockCorners(strip, bubble, corner, 12); };
        const QRect strip(0, 300, 56, 500);
        // As usual: the bubble is higher than the strip and stands on the same line.
        geometry::DockCorners shape = of(strip, QRect(56, 100, 900, 700), DockCorner::BottomLeft);
        QCOMPARE(corners(shape.strip), (QList<bool> { false, false, false, false }));
        QCOMPARE(corners(shape.bubble), (QList<bool> { true, true, false, true }));
        // A low bubble leaves the strip's corner free.
        shape = of(strip, QRect(56, 500, 900, 300), DockCorner::BottomLeft);
        QCOMPARE(corners(shape.strip), (QList<bool> { false, true, false, false }));
        QCOMPARE(corners(shape.bubble), (QList<bool> { false, true, false, true }));
        // Less than the radius would leave a hole between the two.
        shape = of(strip, QRect(56, 295, 900, 505), DockCorner::BottomLeft);
        QCOMPARE(corners(shape.strip), (QList<bool> { false, false, false, false }));
        QCOMPARE(corners(shape.bubble), (QList<bool> { false, true, false, true }));
        // The other two sides, hanging from the top.
        shape = of(QRect(1224, 18, 56, 420), QRect(244, 18, 980, 820), DockCorner::TopRight);
        QCOMPARE(corners(shape.strip), (QList<bool> { false, false, false, false }));
        QCOMPARE(corners(shape.bubble), (QList<bool> { true, false, true, true }));
        shape = of(QRect(1224, 18, 56, 420), QRect(244, 18, 980, 200), DockCorner::TopRight);
        QCOMPARE(corners(shape.strip), (QList<bool> { false, false, true, false }));
    }

    /** There the line around the dock is interrupted. */
    void theDocksPiecesTouch()
    {
        using geometry::Stretch;
        const auto of = [](const QRect& strip, const QRect& bubble) { return geometry::dockCorners(strip, bubble, DockCorner::BottomLeft, 12); };
        const QRect strip(0, 300, 56, 500);
        const geometry::DockCorners higher = of(strip, QRect(56, 100, 900, 700));
        QCOMPARE(higher.stripJoint, (Stretch { 0, 500 }));
        QCOMPARE(higher.bubbleJoint, (Stretch { 200, 700 }));
        const geometry::DockCorners lower = of(strip, QRect(56, 500, 900, 300));
        QCOMPARE(lower.stripJoint, (Stretch { 200, 500 }));
        QCOMPARE(lower.bubbleJoint, (Stretch { 0, 300 }));
        const geometry::DockCorners apart = of(strip, QRect(56, 0, 900, 200));
        QCOMPARE(apart.stripJoint.from, apart.stripJoint.to);
        QCOMPARE(apart.bubbleJoint.from, apart.bubbleJoint.to);
    }

    void cornersAreCutFromAWindow()
    {
        const QSize size(60, 40);
        const QRegion all = geometry::roundRegion(size, 12);
        QCOMPARE(all.boundingRect(), QRect(QPoint(0, 0), size));
        for (const QPoint& corner : { QPoint(0, 0), QPoint(59, 0), QPoint(0, 39), QPoint(59, 39) }) { QVERIFY(!all.contains(corner)); }
        QVERIFY(all.contains(QPoint(30, 0)) && all.contains(QPoint(0, 20)) && all.contains(QPoint(59, 20)) && all.contains(QPoint(4, 4)));
        const QRegion one = geometry::roundRegion(size, 12, { .topLeft = false, .topRight = true, .bottomLeft = false, .bottomRight = false });
        QVERIFY(one.contains(QPoint(0, 0)) && one.contains(QPoint(0, 39)) && one.contains(QPoint(59, 39)));
        QVERIFY(!one.contains(QPoint(59, 0)));
        QVERIFY(geometry::roundRegion(size, 12, {}, true).contains(QPoint(3, 3))); // A pixel that is drawn half see-through.
        QCOMPARE(geometry::roundRegion(size, 0), QRegion(QRect(QPoint(0, 0), size)));
        QVERIFY(!geometry::roundRegion({ 10, 4 }, 12).isEmpty());
        QVERIFY(geometry::roundRegion({}, 12).isEmpty());
        // A window that has less room than its border.
        QVERIFY(geometry::roundRegion({ -4, 200 }, 12).isEmpty());
        QVERIFY(geometry::roundRegion({ 200, -30 }, 12, { .topLeft = true, .topRight = false, .bottomLeft = true, .bottomRight = false }, true).isEmpty());
    }

    void dialogsStandAboveTheirWindow()
    {
        const QRect screen(0, 0, 1920, 1040);
        QCOMPARE(geometry::sheetPosition({ 520, 350 }, QRect(100, 50, 1440, 900), screen), QPoint(560, 138));
        // As much lower than the window's top as there is room for, at last none.
        QCOMPARE(geometry::sheetPosition({ 520, 460 }, QRect(100, 50, 800, 500), screen), QPoint(240, 90));
        QCOMPARE(geometry::sheetPosition({ 520, 700 }, QRect(100, 50, 800, 500), screen), QPoint(240, 50));
        // The whole of it stays on the screen, and of one that is too large the upper left corner.
        QCOMPARE(geometry::sheetPosition({ 520, 350 }, QRect(-600, 900, 800, 600), screen), QPoint(0, 690));
        QCOMPARE(geometry::sheetPosition({ 520, 350 }, QRect(1800, -300, 800, 600), screen), QPoint(1400, 0));
        QCOMPARE(geometry::sheetPosition({ 2000, 1200 }, QRect(100, 50, 800, 600), screen), QPoint(0, 0));
        QCOMPARE(geometry::sheetPosition({ 520, 350 }, QRect(100, 50, 1440, 900), QRect()), QPoint(560, 138));
    }

    void aPageFillsItsWindowAtEveryScale()
    {
        // As a page has said it on Windows Server 2025 with Edge, and the window that it had.
        struct { double scale; int window, page; } const Seen[] = { { 1.25, 1043, 1044 }, { 1.25, 718, 719 }, { 1.25, 1218, 1219 }, { 1.5, 1252, 1253 }, { 1.5, 862, 863 },
            { 1.5, 603, 603 }, { 1.5, 1292, 1293 }, { 1.75, 1460, 1462 }, { 1.75, 915, 916 }, { 1.75, 1185, 1187 }, { 1.75, 940, 942 }, { 1.75, 1705, 1707 }, { 1.75, 852, 853 } };
        for (const auto& seen : Seen) { QCOMPARE(laidOut(seen.window, seen.scale), seen.page); }

        const auto fills = [](int from, int length, double scale)
        {
            const double begin = from * scale, all = length * scale;
            return begin == std::floor(begin) && all == std::floor(all) && laidOut(int(all), scale) == int(all);
        };
        for (const double scale : Scales)
        {
            for (int from = 0; from < 8; ++from)
            {
                for (int length = 8; length <= 4000; ++length)
                {
                    const QRect room(from, 2 * from, length, 4008 - length);
                    const QRect page = geometry::wholePixels(room, scale);
                    const QMargins left(page.x() - room.x(), page.y() - room.y(), room.right() - page.right(), room.bottom() - page.bottom());
                    const bool isGood = fills(page.x(), page.width(), scale) && fills(page.y(), page.height(), scale)
                        && std::min({ left.left(), left.top(), left.right(), left.bottom() }) >= 0 && std::max({ left.left(), left.top(), left.right(), left.bottom() }) <= 3;
                    if (!isGood) { QFAIL(qPrintable(QStringLiteral("%1,%2 %3x%4 at %5").arg(room.x()).arg(room.y()).arg(room.width()).arg(room.height()).arg(scale))); }
                    if (scale == std::floor(scale)) { QCOMPARE(page, room); }
                }
            }
        }
        QCOMPARE(geometry::wholePixels({ 60, 40, 834, 574 }, 1.25), QRect(60, 40, 832, 572));
        QCOMPARE(geometry::wholePixels({ 60, 40, 834, 574 }, 1.1), QRect(60, 40, 834, 574)); // Ten would be too much to lose.
        QCOMPARE(geometry::wholePixels({ 6, 41, 3, 0 }, 1.75).size(), QSize(0, 0));
    }

    void aMaximisedWindowKeepsAwayFromTheEdges()
    {
        // As on Windows Server 2025 at 100 and at 150 %, with a taskbar below.
        QCOMPARE(geometry::overhang({ -8, -8, 1936, 1048 }, { 0, 0, 1920, 1032 }, 1, { 1936, 1048 }), QMargins(8, 8, 8, 8));
        QCOMPARE(geometry::overhang({ -11, -11, 1942, 1030 }, { 0, 0, 1920, 1008 }, 1.5, { 1295, 687 }), QMargins(7, 7, 7, 7));
        // One that has the work area and no more, and one of which nothing is seen.
        QCOMPARE(geometry::overhang({ 0, 0, 1920, 1020 }, { 0, 0, 1920, 1020 }, 1.25, { 1536, 816 }), QMargins());
        QCOMPARE(geometry::overhang({ 0, 0, 1920, 1020 }, { 1920, 0, 1920, 1020 }, 1.25, { 1536, 816 }), QMargins());

        for (const double scale : Scales)
        {
            for (int frame = int(std::ceil(scale)); frame <= 40; ++frame) // Windows' own is 8 wide at 100 % and 12 at 175 %.
            {
                for (int width = 1000; width < 1100; ++width)
                {
                    const QRect work(-width, 48, width, width + 100);
                    const QRect window = work.adjusted(-frame, -frame, frame, frame);
                    const QSize size(qRound(window.width() / scale), qRound(window.height() / scale)); // Qt's rounding.
                    const QMargins hidden = geometry::overhang(window, work, scale, size);
                    // The first and the last pixel in sight belong to what is in the window, so a click there arrives, and less
                    // than one of the window's own pixels is lost.
                    const auto isGood = [&](int before, int behind, int all, int pixels)
                    {
                        const int first = int(frame / scale), last = int((frame + pixels - 1) / scale), end = all - behind;
                        return before <= first && last < end && (before + 1) * scale > frame && (behind == 0 || (end - 1) * scale < frame + pixels);
                    };
                    QVERIFY(isGood(hidden.left(), hidden.right(), size.width(), work.width()));
                    QVERIFY(isGood(hidden.top(), hidden.bottom(), size.height(), work.height()));
                }
            }
        }
    }

    void savedBoundsStayOnACurrentScreen()
    {
        const QRect primary(0, 0, 1920, 1040);
        const QRect right(1920, 0, 2560, 1400);
        const QList<QRect> both { primary, right };
        QCOMPARE(restore(std::nullopt, both), QRect(240, 55, 1440, 960)); // In the middle, with its title bar above it.
        const WindowPlacement onRight { QRect(2100, 100, 1200, 800), true };
        QCOMPARE(restore(onRight, both), onRight.bounds);
        QVERIFY(geometry::mainPlace(onRight, both).maximized);
        // Without that screen it comes as near as it can and keeps its size, and the place it goes back to is not forgotten.
        QCOMPARE(restore(onRight, { primary }), QRect(720, 100, 1200, 800));
        QCOMPARE(geometry::mainPlace(onRight, { primary }), onRight);
        QCOMPARE(restore(WindowPlacement { QRect(-300, 100, 1000, 700), false }, both), QRect(0, 100, 1000, 700));
        QCOMPARE(restore(WindowPlacement { QRect(-5000, -5000, 1000, 700), false }, both), QRect(0, 31, 1000, 700));
        QCOMPARE(restore(WindowPlacement { QRect(100, 50, 3000, 2000), false }, both), QRect(0, 31, 1920, 1009));
        // A strip of 100 pixels is not "on screen".
        QCOMPARE(restore(WindowPlacement { QRect(-900, 100, 1000, 700), false }, both), QRect(0, 100, 1000, 700));
    }

    void defaultFitsSmallScreens()
    {
        const QRect laptop(0, 0, 1280, 688);
        QCOMPARE(restore(std::nullopt, { laptop }), QRect(0, 31, 1280, 657));
        const QRect tiny(10, 20, 700, 500);
        QCOMPARE(restore(std::nullopt, { tiny }), QRect(10, 51, 700, 469));
        QCOMPARE(restore(std::nullopt, { QRect(10, 20, 500, 300) }), QRect(QPoint(10, 51), geometry::MainMinimum)); // Never smaller.
        QCOMPARE(restore(std::nullopt, {}), QRect(QPoint(0, 0), geometry::MainDefault));
        QCOMPARE(restore(std::nullopt, { QRect(), laptop }), QRect(0, 31, 1280, 657));
    }

    /** Where Windows puts it with Win and the arrows. */
    void theMainWindowCanBeSnapped()
    {
        constexpr int Taskbar = 48;
        constexpr QSize Frame { 2, geometry::TitleBar + 1 }; // The system's, where there is one: a line at the sides and below.
        // 1920 x 1080 at 125 and 150 %, 1920 x 1200 at 125 %, 1280 x 800, and 1920 x 1080 at 100 % in three columns.
        for (const auto& [screen, columns, rows] : { std::tuple(QSize(1536, 864), 2, 2), std::tuple(QSize(1280, 720), 2, 2), std::tuple(QSize(1536, 960), 2, 2),
                                                     std::tuple(QSize(1280, 800), 2, 2), std::tuple(QSize(1920, 1080), 3, 1) })
        {
            const QSize part(screen.width() / columns, (screen.height() - Taskbar) / rows);
            const QSize least = geometry::MainMinimum + Frame;
            QVERIFY2(least.width() <= part.width() && least.height() <= part.height(), qPrintable(QStringLiteral("%1 x %2").arg(part.width()).arg(part.height())));
        }
    }

    void theTitleBarStaysOnTheScreen()
    {
        // 1920 x 1080 at 125 %, a small laptop, and one with a panel along the top.
        for (const QRect& area : { QRect(0, 0, 1536, 864), QRect(0, 0, 1366, 768), QRect(0, 27, 1366, 741) })
        {
            // The second is what a version without this rule has saved.
            for (const std::optional<WindowPlacement>& saved : { std::optional<WindowPlacement>(), std::optional(WindowPlacement { area, false }) })
            {
                const QRect page = restore(saved, { area });
                QCOMPARE(page.top(), area.top() + geometry::TitleBar);
                QVERIFY(area.contains(page));
                QCOMPARE(restore(WindowPlacement { page, false }, { area }), page); // It does not wander.
            }
        }
        // A window that has room for it stays exactly where it was.
        const QRect roomy(100, 31, 1000, 700);
        QCOMPARE(restore(WindowPlacement { roomy, false }, { QRect(0, 0, 1366, 768) }), roomy);
    }

    void aWindowWithItsOwnTitleBarMayTouchTheTop()
    {
        const QRect area(0, 0, 1920, 1040);
        const WindowPlacement atTheTop { QRect(100, 0, 1000, 700), false };
        QCOMPARE(restore(atTheTop, { area }, 0), atTheTop.bounds); // At each start again: it does not wander.
        QCOMPARE(restore(std::nullopt, { area }, 0), QRect(240, 40, 1440, 960));
        QCOMPARE(restore(std::nullopt, { QRect(0, 0, 1600, 868) }, 0), QRect(80, 0, 1440, 867)); // Not as high as if it were maximised.
        QCOMPARE(restore(atTheTop, { area }), QRect(100, 31, 1000, 700));
    }

    void damagedBoundsFallBack()
    {
        const QRect primary(0, 0, 1920, 1040);
        const QRect centred(240, 55, 1440, 960);
        constexpr int Max = std::numeric_limits<int>::max();
        constexpr int Min = std::numeric_limits<int>::min();
        QRect everything;
        everything.setCoords(Min, Min, Max, Max);
        QRect farAway;
        farAway.setCoords(Max - 900, Max - 700, Max, Max);
        for (const QRect& bounds : { QRect(), QRect(0, 0, 0, 600), everything, farAway })
        {
            QCOMPARE(restore(WindowPlacement { bounds, false }, { primary }), centred);
        }
        // Smaller than the minimum is still a position worth keeping.
        QCOMPARE(restore(WindowPlacement { QRect(200, 100, 300, 200), false }, { primary }), QRect(QPoint(200, 100), geometry::MainMinimum));
    }

    void aWindowOfTheDockStandsBesideIt()
    {
        const QRect area(0, 0, 1920, 1040);
        const QRect right(884, 202, 980, 820); // The page of a dock in the lower right corner; its strip is behind that.
        QCOMPARE(geometry::beside(area, right), QRect(0, 0, 884, 1040));
        QCOMPARE(geometry::beside(area, QRect(56, 18, 980, 820)), QRect(1036, 0, 884, 1040));
        QCOMPARE(geometry::beside(QRect(-1280, 40, 1280, 900), QRect(-1224, 58, 600, 800)), QRect(-624, 40, 624, 900));
        // On another screen, or nowhere.
        QCOMPARE(geometry::beside(QRect(1920, 0, 1920, 1040), right), QRect(1920, 0, 1920, 1040));
        QCOMPARE(geometry::beside(area, QRect()), area);
        // As wide as the screen: nothing is free.
        QCOMPARE(geometry::beside(area, QRect(-10, 0, 1940, 800)).width(), 0);
    }

    void popupsStayInsideTheWorkArea()
    {
        const QRect first(0, 0, 1920, 1040);
        const QRect second(-1280, 0, 1280, 984);
        QCOMPARE(geometry::clampPopup(std::nullopt, first), QRect(460, 140, 1000, 760));
        QCOMPARE(geometry::clampPopup(QRect(5000, 5000, 600, 500), second), QRect(-600, 484, 600, 500));
        QCOMPARE(geometry::clampPopup(QRect(-9000, -10, 10, 10), second), QRect(-1280, 0, 360, 320));
        QVERIFY(second.contains(geometry::clampPopup(QRect(3, 3, 4000, 4000), second)));
        QCOMPARE(geometry::clampPopup(QRect(0, 0, 1000, 1000), QRect(0, 0, 300, 200)), QRect(0, 0, 300, 200));
        QCOMPARE(geometry::clampPopup(QRect(10, 10, 500, 400), QRect()).size(), QSize(500, 400));
        // A size without a position is centred; so is a request that says nothing at all.
        QCOMPARE(geometry::clampPopup(QRect(0, 0, 600, 500), first), QRect(660, 270, 600, 500));
        QCOMPARE(geometry::clampPopup(QRect(0, 0, 0, 0), first), QRect(460, 140, 1000, 760));
        QCOMPARE(geometry::clampPopup(QRect(50, 60, 700, 0), first), QRect(50, 60, 700, 760));
    }

    void hostilePopupBoundsAreHarmless()
    {
        const QRect area(0, 0, 1920, 1040);
        constexpr int Max = std::numeric_limits<int>::max();
        constexpr int Min = std::numeric_limits<int>::min();
        for (const int left : { Min, -1, 1, Max })
        {
            for (const int right : { Min, 0, Max })
            {
                QRect wanted;
                wanted.setCoords(left, left, right, right);
                const QRect popup = geometry::clampPopup(wanted, area);
                QVERIFY(area.contains(popup));
                QVERIFY(popup.width() >= geometry::PopupMinimum.width() && popup.height() >= geometry::PopupMinimum.height());
            }
        }
    }
};

QTEST_APPLESS_MAIN(TestGeometry)
#include "tst_core_geometry.moc"
