/**
 * @file GuestAnswer.h
 * @brief The question to guest.js in one frame, and its answer. The answer is untrusted text from the page.
 */
#pragma once

#include "engine/WebView.h"

#include <QString>

#include <optional>

namespace hub
{

constexpr int MaxGuestCaptures = 1000;

/** An expression whose value is the answer as a string, "" when there is one that makes no sense, or null without guest.js. */
QString guestQuestion(bool askUnload);

/** Empty when that is no answer. */
std::optional<GuestState> readGuestAnswer(const QString& text, bool askUnload);

/** One frame more. All of them together are what the page says. */
void addGuestAnswer(GuestState& all, const GuestState& frame);

} // namespace hub
