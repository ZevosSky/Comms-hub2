/**
 * @file UserHere.h
 * @brief Whether the user is working in this program right now.
 */
#pragma once

namespace hub
{

/** One of the program's windows has the keyboard. A click counts for a page a few seconds longer than the user stays: what
 *  covers the screen or takes the keyboard needs this as well. */
bool isUserHere();

} // namespace hub
