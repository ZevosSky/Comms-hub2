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

WindowPlacement mainPlace(const std::optional<WindowPlacement>& saved, const QList<QRect>& workAreas, int titleBar)
{
    if (saved)
    {
        const QRect& bounds = saved->bounds;
        const qint64 width = wideWidth(bounds);
        const qint64 height = wideHeight(bounds);
        const auto near = [](int value) { return std::abs(qint64(value)) <= MaxCoordinate; };
        if (width > 0 && height > 0 && width <= MaxCoordinate && height <= MaxCoordinate && near(bounds.x()) && near(bounds.y()))
        {
            return { { bounds.topLeft(), QSize(int(width), int(height)).expandedTo(MainMinimum) }, saved->maximized };
        }
    }
    const bool maximized = saved && saved->maximized;
    const auto found = std::ranges::find_if(workAreas, [](const QRect& area) { return !area.isEmpty(); });
    if (found == workAreas.end()) { return { { QPoint(0, 0), MainDefault }, maximized }; }
    const QRect area = found->adjusted(0, titleBar, 0, 0);
    // KDE takes one that is as large as the free area for one that has been maximised, and later makes it smaller than it was.
    const QSize room = titleBar > 0 ? area.size() : area.size() - QSize(1, 1);
    const QSize size = MainDefault.boundedTo(room).expandedTo(MainMinimum);
    return { { area.x() + std::max(0, area.width() - size.width()) / 2,
               area.y() + std::max(0, area.height() - size.height()) / 2, size.width(), size.height() }, maximized };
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

QMargins hiddenPart(const QSize& window, const QSize& pixels, double scale)
{
    if (!pixels.isValid() || scale <= 0) { return {}; }
    // Rounded down: a line of the window's own colour is better than an edge of the page that nobody can see.
    const auto units = [scale](int size) { return int(std::floor(size / scale + 0.001)); };
    return { 0, 0, window.width() - units(pixels.width()), window.height() - units(pixels.height()) };
}

QRect beside(const QRect& workArea, const QRect& taken)
{
    if (!workArea.intersects(taken)) { return workArea; }
    const int left = std::max(0, taken.x() - workArea.x());
    const int right = std::max(0, workArea.x() + workArea.width() - taken.x() - taken.width());
    return left > right ? QRect(workArea.x(), workArea.y(), left, workArea.height())
                        : QRect(workArea.x() + workArea.width() - right, workArea.y(), right, workArea.height());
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

QRect wholePixels(const QRect& room, double scale)
{
    constexpr int MostStep = 4;                             // Enough for every scale that Windows offers.
    int step = 1;
    while (step <= MostStep && std::abs(step * scale - std::round(step * scale)) > 0.001) { ++step; }
    if (step > MostStep) { return room; }
    const auto up = [step](int edge) { return int(std::ceil(double(edge) / step)) * step; };
    const auto down = [step](int edge) { return int(std::floor(double(edge) / step)) * step; };
    const QPoint corner(up(room.x()), up(room.y()));
    return { corner, QSize(std::max(0, down(room.x() + room.width()) - corner.x()), std::max(0, down(room.y() + room.height()) - corner.y())) };
}

QMargins overhang(const QRect& window, const QRect& seen, double scale, const QSize& size)
{
    const QRect inside = window.intersected(seen).translated(-window.topLeft());
    if (inside.isEmpty()) { return {}; }
    const auto before = [scale](int pixels) { return int(std::floor(pixels / scale)); };
    // From the front as well: Qt has rounded the window's size, so there is no telling from the far edge.
    const auto behind = [scale](int pixels, int all) { return std::max(0, all - int(std::ceil(pixels / scale))); };
    return { before(inside.x()), before(inside.y()), behind(inside.x() + inside.width(), size.width()), behind(inside.y() + inside.height(), size.height()) };
}

DockCorners dockCorners(const QRect& strip, const QRect& bubble, DockCorner corner, int radius)
{
    // Free by less than its radius, a round corner would leave a gap between the two.
    const bool stripAbove = strip.top() + radius <= bubble.top();
    const bool stripBelow = strip.bottom() - radius >= bubble.bottom();
    const bool bubbleAbove = bubble.top() + radius <= strip.top();
    const bool bubbleBelow = bubble.bottom() - radius >= strip.bottom();
    const int from = std::max(strip.y(), bubble.y());
    const int to = std::max(from, std::min(strip.y() + strip.height(), bubble.y() + bubble.height()));
    const Stretch stripJoint { from - strip.y(), to - strip.y() };
    const Stretch bubbleJoint { from - bubble.y(), to - bubble.y() };
    if (onRight(corner)) { return { { stripAbove, false, stripBelow, false }, { true, bubbleAbove, true, bubbleBelow }, stripJoint, bubbleJoint }; }
    return { { false, stripAbove, false, stripBelow }, { bubbleAbove, true, bubbleBelow, true }, stripJoint, bubbleJoint };
}

QRegion roundRegion(const QSize& size, int radius, const RoundCorners& corners, bool partly)
{
    if (size.isEmpty()) { return {}; }                      // On its way to a size, a window can have less than nothing.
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

bool isLargePart(const QSize& part, const QSize& whole)
{
    return part.width() >= whole.width() / 2 && part.height() >= whole.height() / 2;
}

} // namespace hub::geometry
