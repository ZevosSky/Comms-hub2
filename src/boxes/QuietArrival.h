/**
 * @file QuietArrival.h
 * @brief A page's question does not take the keyboard from another program.
 */
#pragma once

class QWidget;

namespace hub
{

/**
 * Called right before the question is shown. A page asks at a moment of its own choosing, and what somebody types into another
 * program at that moment must not go to it. So when no window of ours has the keyboard it comes without, until the user turns
 * to it. Windows sees to this itself.
 */
void arriveQuietly(QWidget& question);

} // namespace hub
