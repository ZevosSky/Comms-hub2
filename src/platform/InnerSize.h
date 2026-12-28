/**
 * @file InnerSize.h
 * @brief How large a window really is inside the system's frame, in real pixels.
 *
 * On Windows this is not always what Qt says. While there is only one screen, Qt takes the frame for as thick as it was when
 * the program started (6.11.2, qwindowswindow.cpp, QWindowsGeometryHint::frame). At another scale since then, the widget is a few
 * pixels larger or smaller than what is inside the frame, and every change of the scale makes the window grow.
 */
#pragma once

#include <QSize>

class QWidget;

namespace hub::inner
{

/** Not valid where the widget's own size is right: on every other system, and while there is no window. */
QSize pixels(const QWidget& window);
/** Makes it exactly as large as this in Qt's units. Its corner stays. Nothing happens while Windows and Qt go by different scales. */
void setSize(QWidget& window, const QSize& size);

} // namespace hub::inner
