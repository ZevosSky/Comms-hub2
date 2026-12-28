/**
 * @file BringForward.h
 * @brief Puts a window in front of a user who asked for it, wherever he is.
 */
#pragma once

class QWidget;

namespace hub
{

/** Shown, not minimised, above the others, with the keyboard, and on the virtual desktop in use. */
void bringForward(QWidget& window);

} // namespace hub
