/**
 * @file Geometry.cpp
 * @brief Window placement arithmetic. See Geometry.h.
 */
#include "core/Geometry.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace hub::geometry
{

namespace
{

constexpr QSize BubbleDefault { 980, 820 };
constexpr QSize BubbleMinimum { 560, 520 };
constexpr QSize BubbleMaximum { 3840, 2160 };
constexpr QSize TriggerSize { 18, 112 };
constexpr int DockDefaultHeight = 420;
constexpr int FreeSide = 8;                                 // Of the desktop, beyond the largest bubble.
constexpr int VerticalInset = 18;
constexpr int MaxCoordinate = 100000;

// QRect::width() is int arithmetic and overflows on the rectangles a hostile page or damaged file can produce.
qint64 wideWidth(const QRect& rect) { return qint64(rect.right()) - rect.left() + 1; }
qint64 wideHeight(const QRect& rect) { return qint64(rect.bottom()) - rect.top() + 1; }

qint64 overlapArea(const QRect& a, const QRect& b)
{
    const qint64 width = std::min(qint64(a.x()) + a.width(), qint64(b.x()) + b.width()) - std::max(a.x(), b.x());
    const qint64 height = std::min(qint64(a.y()) + a.height(), qint64(b.y()) + b.height()) - std::max(a.y(), b.y());
    return width > 0 && height > 0 ? width * height : 0;
}

qint64 areaOf(const QRect& rect)
{
    return qint64(rect.width()) * rect.height();
}

/** Shrinks to the area, never below the main window's minimum, and moves the result inside it. */
QRect fitInside(const QRect& bounds, const QRect& area)
{
    const int width = std::max(MainMinimum.width(), std::min(bounds.width(), area.width()));
    const int height = std::max(MainMinimum.height(), std::min(bounds.height(), area.height()));
    const int x = std::max(area.x(), std::min(bounds.x(), area.x() + area.width() - width));
    const int y = std::max(area.y(), std::min(bounds.y(), area.y() + area.height() - height));
    return { x, y, width, height };
}

/** Where the inside of a window may be, so that the title bar above it is on the screen too. */
QRect belowTitleBar(const QRect& area, int titleBar)
{
    return area.isEmpty() ? area : area.adjusted(0, titleBar, 0, 0);
}

/** The saved rectangle with at least the minimum size, or an empty one when no screen could ever hold it. */
QRect usableSaved(const std::optional<WindowPlacement>& saved)
{
    if (!saved) { return {}; }
    const QRect& bounds = saved->bounds;
    const qint64 width = wideWidth(bounds);
    const qint64 height = wideHeight(bounds);
    if (width <= 0 || height <= 0 || width > MaxCoordinate || height > MaxCoordinate) { return {}; }
    if (std::abs(qint64(bounds.x())) > MaxCoordinate || std::abs(qint64(bounds.y())) > MaxCoordinate) { return {}; }
    return { bounds.topLeft(), QSize(int(width), int(height)).expandedTo(MainMinimum) };
}

QSize clampBubbleBeside(QSize wanted, const QRect& workArea, int dockWidth)
{
    const QSize preferred = (wanted.isValid() ? wanted : BubbleDefault).expandedTo(BubbleMinimum).boundedTo(BubbleMaximum);
    const QSize room(std::max(1, workArea.width() - dockWidth - FreeSide), std::max(1, workArea.height() - VerticalInset * 2));
    return preferred.boundedTo(room);
}

} // namespace

bool onRight(DockCorner corner)
{
    return corner == DockCorner::TopRight || corner == DockCorner::BottomRight;
}

bool onTop(DockCorner corner)
{
    return corner == DockCorner::TopLeft || corner == DockCorner::TopRight;
}

DockCorner cornerAt(const QPoint& point, const QRect& screen)
{
    const QPoint middle = screen.center();
    if (point.y() > middle.y()) { return point.x() > middle.x() ? DockCorner::BottomRight : DockCorner::BottomLeft; }
    return point.x() > middle.x() ? DockCorner::TopRight : DockCorner::TopLeft;
}

int findScreen(const ScreenId& wanted, const QList<ScreenId>& screens)
{
    if (wanted.isEmpty()) { return -1; }
    if (const qsizetype same = screens.indexOf(wanted); same >= 0) { return int(same); }
    if (wanted.monitor.isEmpty()) { return -1; }
    const auto moved = std::ranges::find(screens, wanted.monitor, &ScreenId::monitor);
    return moved == screens.end() ? -1 : int(moved - screens.begin());
}

QSize clampBubble(QSize wanted, const QRect& workArea, int dockWidth)
{
    return clampBubbleBeside(wanted, workArea, dockWidth);
}

QRect dockBounds(const QRect& workArea, DockCorner corner, int height, int width)
{
    const int dockHeight = std::min(std::max(1, workArea.height() - VerticalInset * 2), std::max(1, height));
    const int dockWidth = std::min(width, std::max(1, workArea.width()));
    const int x = onRight(corner) ? workArea.x() + workArea.width() - dockWidth : workArea.x();
    const int y = onTop(corner) ? workArea.y() + VerticalInset : workArea.y() + workArea.height() - dockHeight - VerticalInset;
    return { x, y, dockWidth, dockHeight };
}

QRect bubbleBounds(const QRect& workArea, const QRect& dock, DockCorner corner, QSize wanted)
{
    const QSize size = clampBubbleBeside(wanted, workArea, dock.width());
    const int x = onRight(corner) ? dock.x() - size.width() : dock.x() + dock.width();
    const int y = onTop(corner) ? workArea.y() + VerticalInset : workArea.y() + workArea.height() - size.height() - VerticalInset;
    return { QPoint(x, y), size };
}

QRect triggerBounds(const QRect& workArea, DockCorner corner, int dockHeight)
{
    const QRect dock = dockBounds(workArea, corner, dockHeight);
    const int width = std::min(TriggerSize.width(), std::max(1, workArea.width()));
    const int height = std::min(TriggerSize.height(), dock.height());
    const int x = onRight(corner) ? workArea.x() + workArea.width() - width : workArea.x();
    return { x, dock.y() + (dock.height() - height) / 2, width, height };
}

QRect restoreMain(const std::optional<WindowPlacement>& saved, const QList<QRect>& workAreas, const QRect& primary, int titleBar)
{
    const QRect wanted = usableSaved(saved);
    if (!wanted.isEmpty())
    {
        QRect best;
        qint64 bestOverlap = 0;
        for (const QRect& area : workAreas)
        {
            const qint64 overlap = area.isEmpty() ? 0 : overlapArea(wanted, area);
            if (overlap > bestOverlap)
            {
                best = area;
                bestOverlap = overlap;
            }
        }
        // Half of the smaller of the two, so a window larger than the screen can still qualify.
        if (bestOverlap > 0 && bestOverlap * 2 >= std::min(areaOf(wanted), areaOf(best))) { return fitInside(wanted, belowTitleBar(best, titleBar)); }
    }

    QRect home = primary;
    for (const QRect& area : workAreas)
    {
        if (!home.isEmpty()) { break; }
        home = area;
    }
    if (home.isEmpty()) { return { QPoint(0, 0), MainDefault }; }
    home = belowTitleBar(home, titleBar);
    const QSize size = fitInside({ home.topLeft(), MainDefault }, home).size();
    return { home.x() + std::max(0, home.width() - size.width()) / 2,
             home.y() + std::max(0, home.height() - size.height()) / 2, size.width(), size.height() };
}

QRect clampPopup(const std::optional<QRect>& wanted, const QRect& workArea)
{
    const QRect area = workArea.isEmpty() ? QRect(QPoint(0, 0), PopupDefault) : workArea;
    const qint64 askedWidth = wanted ? wideWidth(*wanted) : 0;
    const qint64 askedHeight = wanted ? wideHeight(*wanted) : 0;
    const auto fit = [](qint64 asked, int fallback, int minimum, int room)
    {
        return int(std::min(std::max(asked > 0 ? asked : qint64(fallback), qint64(minimum)), qint64(room)));
    };
    const int width = fit(askedWidth, PopupDefault.width(), PopupMinimum.width(), area.width());
    const int height = fit(askedHeight, PopupDefault.height(), PopupMinimum.height(), area.height());

    // Engines report (0, 0) when a page gave a size but no position, so that means "anywhere": centre it.
    if (!wanted || wanted->topLeft().isNull() || (askedWidth <= 0 && askedHeight <= 0))
    {
        return { area.x() + (area.width() - width) / 2, area.y() + (area.height() - height) / 2, width, height };
    }
    return { std::clamp(wanted->x(), area.x(), area.x() + area.width() - width),
             std::clamp(wanted->y(), area.y(), area.y() + area.height() - height), width, height };
}

QPoint sheetPosition(const QSize& size, const QRect& over, const QRect& workArea)
{
    constexpr int fromTop = 88;                             // Below the title bar and the first lines of the page.
    const int x = over.x() + (over.width() - size.width()) / 2;
    const int y = over.y() + std::clamp(over.height() - size.height(), 0, fromTop);
    if (workArea.isEmpty()) { return { x, y }; }
    // The upper left corner wins: without it there is no way to grip the window.
    return { std::max(workArea.x(), std::min(x, workArea.x() + workArea.width() - size.width())),
             std::max(workArea.y(), std::min(y, workArea.y() + workArea.height() - size.height())) };
}

DockCorners dockCorners(const QRect& strip, const QRect& bubble, DockCorner corner, int radius)
{
    // Free by less than its radius, a round corner would leave a gap between the two.
    const bool stripAbove = strip.top() + radius <= bubble.top();
    const bool stripBelow = strip.bottom() - radius >= bubble.bottom();
    const bool bubbleAbove = bubble.top() + radius <= strip.top();
    const bool bubbleBelow = bubble.bottom() - radius >= strip.bottom();
    if (onRight(corner)) { return { { stripAbove, false, stripBelow, false }, { true, bubbleAbove, true, bubbleBelow } }; }
    return { { false, stripAbove, false, stripBelow }, { bubbleAbove, true, bubbleBelow, true } };
}

QRegion roundRegion(const QSize& size, int radius, const RoundCorners& corners, bool partly)
{
    const int round = std::clamp(radius, 0, std::min(size.width(), size.height()) / 2);
    QRegion region(0, round, size.width(), size.height() - 2 * round);
    for (int row = 0; row < round; ++row)
    {
        const double rise = round - row - (partly ? 1.0 : 0.0);
        const double gone = round - std::sqrt(round * round - rise * rise);
        const int cut = int(partly ? std::floor(gone) : std::ceil(gone));
        const auto line = [&](int y, bool left, bool right)
        {
            region += QRect(left ? cut : 0, y, size.width() - (left ? cut : 0) - (right ? cut : 0), 1);
        };
        line(row, corners.topLeft, corners.topRight);
        line(size.height() - 1 - row, corners.bottomLeft, corners.bottomRight);
    }
    return region;
}

} // namespace hub::geometry
