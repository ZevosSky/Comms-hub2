/**
 * @file Stages.h
 * @brief The ways there are to place a window, each in a file of its own. Only DockStage.cpp calls them.
 *
 * Every one gives null and a reason to show when it does not work here.
 */
#pragma once

#include "platform/dock/DockStage.h"

namespace hub
{

std::unique_ptr<DockStage> createLayerStage(ScreenWatch& screens, QString& problem);
std::unique_ptr<DockStage> createX11Stage(ScreenWatch& screens, QString& problem);
std::unique_ptr<DockStage> createWindowsStage(ScreenWatch& screens, QString& problem);

QString desktopHasNoWay();                                  ///< The reason where the desktop itself is the problem.

} // namespace hub
