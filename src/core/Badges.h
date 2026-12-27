/**
 * @file Badges.h
 * @brief Unread counts read from page titles. Port of electron/badges.js.
 */
#pragma once

#include "core/Types.h"

#include <optional>

namespace hub::badges
{

/** The unread count in a title, or nullopt when the title says nothing either way (keep the previous count). */
std::optional<int> parseTitle(const QString& title, const Service& service);

QString format(int count); ///< "7", "99+"

} // namespace hub::badges
