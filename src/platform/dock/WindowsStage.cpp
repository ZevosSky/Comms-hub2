/**
 * @file WindowsStage.cpp
 * @brief The dock on Windows.
 */
#include "platform/dock/Stages.h"

namespace hub
{

std::unique_ptr<DockStage> createWindowsStage(ScreenWatch&, QString& problem)
{
    problem = desktopHasNoWay();                            // Not built yet.
    return nullptr;
}

} // namespace hub
