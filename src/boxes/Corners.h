/**
 * @file Corners.h
 * @brief Round corners of windows that paint them themselves.
 */
#pragma once

#include "core/Geometry.h"

class QWidget;

namespace hub
{

/**
 * Whether the pixels of a window that are half see-through show what lies behind it. X11 alone can't promise that: there it
 * takes a compositor, and without one they are half black.
 */
bool blendsWithScreen();

/** Leaves away what lies outside of the round corners, where blendsWithScreen() can be no. `away`: how far it is moved right. */
void cutCorners(QWidget& window, int radius, const geometry::RoundCorners& corners = {}, int away = 0);
/** Gives `window` this shape, also when it comes to a screen of another scale. */
void setShape(QWidget& window, const QRegion& shape);

} // namespace hub
