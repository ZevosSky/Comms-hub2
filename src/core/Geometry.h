/**
 * @file Geometry.h
 * @brief Where windows go. Pure functions in logical pixels. Port of electron/windowGeometry.js.
 */
#pragma once

#include "core/Types.h"

#include <QList>
#include <QMargins>
#include <QPoint>
#include <QRect>
#include <QRegion>
#include <QSize>

namespace hub::geometry
{

/** Inside the frame. With the system's frame around it this fits into half of a screen that is 1280 wide, or into a quarter of
 *  1280 x 720: a small laptop, or 1920 x 1080 at 150 %. A window that is larger than that cannot be snapped there. */
inline constexpr QSize MainMinimum { 600, 300 };
inline constexpr QSize MainDefault { 1440, 960 };
/** Room for a title bar of the system above the main window. Windows needs 31 at every scale, others are about as high. */
inline constexpr int TitleBar = 31;
inline constexpr QSize PopupMinimum { 360, 320 };
inline constexpr QSize PopupDefault { 1000, 760 };
/** The usual width of the strip of apps. The theme's own is passed in where it matters. */
inline constexpr int DockWidth = 56;

bool onRight(DockCorner corner);
bool onTop(DockCorner corner);
/** The corner that is nearest to a point: where a dragged dock would land. */
DockCorner cornerAt(const QPoint& point, const QRect& screen);
/** Which of the screens is meant, or -1. The same monitor at another connector is still the same screen, another monitor at
 *  the same connector is not. Of two equal monitors it is the one at the same connector. */
int findScreen(const ScreenId& wanted, const QList<ScreenId>& screens);

QSize clampBubble(QSize wanted, const QRect& workArea, int dockWidth = DockWidth);
QRect dockBounds(const QRect& workArea, DockCorner corner, int height, int width = DockWidth);
QRect bubbleBounds(const QRect& workArea, const QRect& dock, DockCorner corner, QSize wanted);
/** The 18 x 112 handle shown while the dock is collapsed, centred on where a dock of `dockHeight` stands. */
QRect triggerBounds(const QRect& workArea, DockCorner corner, int dockHeight);
/** Where the main window belongs: the saved place if a window can have it at all, else the usual size in the middle of the first
 *  screen. The saved one may lie on a screen that is not there: Home sees to that. Bounds are those of the area inside the
 *  frame. `titleBar` is what the system draws above that, 0 when the window draws its own. */
WindowPlacement mainPlace(const std::optional<WindowPlacement>& saved, const QList<QRect>& workAreas, int titleBar = TitleBar);
/** (0, 0) means the page asked for a size but no place: the window is centred. A side of 0 or less was not asked for. */
QRect clampPopup(const std::optional<QRect>& wanted, const QRect& workArea);
/** What lies between a window's own idea of its size and the real pixels inside its frame, to the right and below. Less than nothing
 *  where the window is larger than it believes. What is laid out without this margin would be cut off, or leave a gap. */
QMargins hiddenPart(const QSize& window, const QSize& pixels, double scale);
/** What is free of a work area on the wider side of something that stands at its edge, or all of it when that is elsewhere. */
QRect beside(const QRect& workArea, const QRect& taken);
/** Where a window of its own above `over` stands: in the middle, a little below the top, and wholly on the screen if it fits. */
QPoint sheetPosition(const QSize& size, const QRect& over, const QRect& workArea);

/** The largest part of `room` with all four edges on whole pixels of the screen. An engine counts a page in whole pixels of
 *  its own and rounds up: at 125 % one that is 1043 pixels wide is laid out for 1044, and its last column is cut off. All of
 *  `room` at a scale where more than three would be lost, 110 % for one. */
QRect wholePixels(const QRect& room, double scale);
/** Windows lays a maximised window over the edges of its screen. How much of `window`, on each side, is outside of `seen`, both
 *  in pixels of the screen; the answer is in the window's own, of which it has `size`. No pixel in sight is ever left out: a
 *  button in the corner has to get the click there. */
QMargins overhang(const QRect& window, const QRect& seen, double scale, const QSize& size);

struct RoundCorners
{
    bool topLeft = true;
    bool topRight = true;
    bool bottomLeft = true;
    bool bottomRight = true;
};

/** A stretch of a side, from the upper end of that side. */
struct Stretch
{
    int from = 0;
    int to = 0;
    bool operator==(const Stretch&) const = default;
};

/** The open dock and its bubble are two windows and look like one: a corner is round only where it stands free, and the line
 *  around both leaves out the stretch where they touch. */
struct DockCorners
{
    RoundCorners strip;
    RoundCorners bubble;
    Stretch stripJoint;                                     ///< The same stretch, seen from each of the two.
    Stretch bubbleJoint;
};
DockCorners dockCorners(const QRect& strip, const QRect& bubble, DockCorner corner, int radius);

/** A window's mask with round corners. `partly`: with the pixels that are covered only in part, for a window that draws
 *  them half see-through itself. */
QRegion roundRegion(const QSize& size, int radius, const RoundCorners& corners = {}, bool partly = false);

/** At least half as wide and half as high. What a desktop or a panel says about free areas is wrong now and then: nothing that
 *  leaves less of a screen is believed. */
bool isLargePart(const QSize& part, const QSize& whole);

} // namespace hub::geometry
