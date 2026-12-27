/**
 * @file X11Stage.cpp
 * @brief The dock on an X server: a real one, or XWayland on a Wayland desktop without a layer shell.
 */
#include "platform/dock/Stages.h"

namespace hub
{

std::unique_ptr<DockStage> createX11Stage(ScreenWatch&, QString& problem)
{
    problem = desktopHasNoWay();                            // Not built yet.
    return nullptr;
}

} // namespace hub
