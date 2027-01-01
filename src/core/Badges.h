/**
 * @file Badges.h
 * @brief Unread counts read from page titles. A wrong number is worse than none: what no rule knows says nothing.
 */
#pragma once

#include "core/Types.h"

#include <optional>

namespace hub::badges
{

/** The unread count in a title, or nullopt when the title says nothing either way (keep the previous count). */
std::optional<int> parseTitle(const QString& title, const Service& service);

/** Whether any title of this app is read for a count. Without one its icon shows how many alerts are new. */
bool isCounted(const Service& service);

QString format(int count); ///< "7", "99+"

} // namespace hub::badges
