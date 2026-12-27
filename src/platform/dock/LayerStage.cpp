/**
 * @file LayerStage.cpp
 * @brief The dock on a Wayland desktop with wlr-layer-shell: KDE Plasma, Sway, labwc, Wayfire and their kind.
 */
#include "platform/dock/Stages.h"

namespace hub
{

std::unique_ptr<DockStage> createLayerStage(ScreenWatch&, QString& problem)
{
    problem = desktopHasNoWay();                            // Not built yet.
    return nullptr;
}

} // namespace hub
