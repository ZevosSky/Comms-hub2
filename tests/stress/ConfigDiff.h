/**
 * @file ConfigDiff.h
 * @brief Says in words how two sets of settings differ.
 */
#pragma once

#include "core/Types.h"

#include <QString>

namespace stress
{

/** "settings.theme should be "type" and is "soft"; ...". Empty: no difference. */
QString differences(const hub::HubConfig& wanted, const hub::HubConfig& found);

} // namespace stress
