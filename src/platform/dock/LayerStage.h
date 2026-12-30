/**
 * @file LayerStage.h
 * @brief Getting the module for Wayland, and what the dock's stage does with it: the parts of createLayerStage(), for the tests.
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

/** See layer::AskStartToken. False, too, when there is no module. */
bool askStartToken(const QWindow* ours, std::function<void(const QString&)> answer);

std::unique_ptr<DockStage> makeLayerStage(ScreenWatch& screens, std::unique_ptr<layer::Shell> shell);

} // namespace hub
