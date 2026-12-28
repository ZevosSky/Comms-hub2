/**
 * @file LayerStage.h
 * @brief The parts of createLayerStage(), for the tests: getting the module, and what the stage does with it.
 */
#pragma once

#include "platform/dock/DockStage.h"
#include "platform/dock/layer/LayerShell.h"

namespace hub
{

/** From this file and no other. Null if it is missing, is not the module, or was made for another version of Qt or of the program. */
std::unique_ptr<layer::Shell> loadLayerShell(const QString& file, const char* qtVersion = qVersion());

/** The reason to show when that gave nothing. On a desktop without a layer shell the module would not help either. */
QString moduleIsMissing();

std::unique_ptr<DockStage> makeLayerStage(ScreenWatch& screens, std::unique_ptr<layer::Shell> shell);

} // namespace hub
