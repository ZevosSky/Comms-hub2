/**
 * @file Geometry.h
 * @brief Where windows go. Pure functions in logical pixels. Port of electron/windowGeometry.js.
 */
#pragma once

#include "core/Types.h"

#include <QList>
#include <QRect>
#include <QSize>

namespace hub::geometry
{

inline constexpr QSize MainMinimum { 800, 560 };
inline constexpr QSize MainDefault { 1440, 960 };
/** Kept free above the main window's page area. Windows needs 31 at every scale, and other title bars are about as high. */
inline constexpr int TitleBar = 31;
inline constexpr QSize PopupMinimum { 360, 320 };
inline constexpr QSize PopupDefault { 1000, 760 };
inline constexpr int DockWidth = 72;

QSize clampBubble(QSize wanted, const QRect& workArea);
QRect dockBounds(const QRect& workArea, DockCorner corner, int height);
QRect bubbleBounds(const QRect& workArea, const QRect& dock, DockCorner corner, QSize wanted);
/** The 18 x 112 handle shown while the dock is collapsed, centred on where a dock of `dockHeight` stands. */
QRect triggerBounds(const QRect& workArea, DockCorner corner, int dockHeight);
/** Saved bounds if they mostly lie on a current screen, fitted inside it; else the default, centred on `primary`.
 *  Bounds are those of the page area, as QWidget::setGeometry() takes them. The title bar above it fits on the screen too. */
QRect restoreMain(const std::optional<WindowPlacement>& saved, const QList<QRect>& workAreas, const QRect& primary);
/** (0, 0) means the page asked for a size but no place: the window is centred. A side of 0 or less was not asked for. */
QRect clampPopup(const std::optional<QRect>& wanted, const QRect& workArea);

} // namespace hub::geometry
