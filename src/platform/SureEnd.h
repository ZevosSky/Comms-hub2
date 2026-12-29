/**
 * @file SureEnd.h
 * @brief The end of a program that has nothing left to do.
 */
#pragma once

#include <chrono>
#include <functional>

namespace hub
{

/** Ends the program without a farewell to the libraries it has loaded. Each of them is asked otherwise, those that others have
 *  put into the process as well, and one that waits for a thread that is already gone waits for ever. Not [[noreturn]]: Visual
 *  C++ would warn about what that makes unreachable, destructors included. */
void endNow(int code);

/** The very last thing that endNow() does, once: a new copy of the program must not find this one in its place. Set it before
 *  endSurelyWithin(), whose thread may be the one that does it. */
void setLastAct(std::function<void()> act);

/** From now on the program has this long to come to its end by itself. Then it ends as with endNow(), whatever it hangs in: a
 *  call into the browser's process or into the desktop's shell may never return. Only for when everything has been saved. Said again,
 *  it counts from then on. */
void endSurelyWithin(std::chrono::milliseconds patience);

} // namespace hub
