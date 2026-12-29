/**
 * @file WayHome.h
 * @brief How a user gets back to the normal state from wherever the program is: the full window with the first app, no panel,
 *        no search, no question. Only with presses anybody would think of.
 */
#pragma once

#include "State.h"
#include "Step.h"

#include <optional>

namespace hub
{
class HubApp;
}

namespace stress
{

class Input;

/** The next press on that way. Nothing: this is home. `input` knows what other programs have on the screen. */
std::optional<Step> nextStepHome(const hub::HubApp& hub, const State& state, const Input& input);
/** A click on this control, or nothing when it is not on the screen or another window lies over it, also one of another program. */
std::optional<Step> pressOn(const QString& control, const Input& input);

} // namespace stress
