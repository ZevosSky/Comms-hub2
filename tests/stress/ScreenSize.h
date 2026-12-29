/**
 * @file ScreenSize.h
 * @brief Another resolution, as after a cable was pulled or a remote desktop was made smaller. Only for a screen that is the
 *        driver's own: "offscreen", Xvfb, or a test machine with Windows.
 */
#pragma once

#include <QSize>

namespace stress
{

/** Asks for it. The answer comes as QScreen's own signals, a moment later or never. False: not possible here. */
bool setScreenSize(QSize size);
/** The same, and from now on this is the size to come back to. */
bool startWithScreenSize(QSize size);
/** As it was at the start. */
void restoreScreenSize();

} // namespace stress
