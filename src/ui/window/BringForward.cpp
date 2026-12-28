/**
 * @file BringForward.cpp
 * @brief See BringForward.h.
 */
#include "ui/window/BringForward.h"

#include "platform/VirtualDesktop.h"

#include <QWidget>

namespace hub
{

void bringForward(QWidget& window)
{
    desktops::bringHere(window);                            // While it still is where it was, minimised or not.
    if (window.isMinimized()) { window.setWindowState(window.windowState() & ~Qt::WindowMinimized); }
    window.show();
    window.raise();
    window.activateWindow();
}

} // namespace hub
