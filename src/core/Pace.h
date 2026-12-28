/**
 * @file Pace.h
 * @brief How fast a page may draw: the one place that decides it.
 *
 * Only pictures are slowed. Scripts, timers, connections, sound and downloads of a page go on at every pace, because a page
 * that waits for messages must not notice. The first line that fits decides:
 *
 *     another app is open                                                              Hidden
 *     the page is in full screen, in a window of its own                               Full
 *     its window is closed, minimised or put away; the dock is folded, or away
 *     behind another program's full screen                                             Hidden
 *     it loads, plays sound, has a call, stream, film or typed text, or doesn't answer Full
 *     the desktop has shown nothing of its window for a second                         Hidden
 *     the keyboard is in another window, nobody has touched the page for 3 s, and
 *     no news has just come to it: a window or the dock's bubble beside other work, on
 *     this screen or another one                                                       Slow
 *     everything else                                                                  Full
 */
#pragma once

#include <QtTypes>

namespace hub
{

enum class Pace
{
    Full,
    Slow,                      ///< Five pictures a second. An engine that can't do that stays at full speed.
    Hidden,                    ///< None, and the page knows that nobody sees it.
};

/** All that the decision depends on. The defaults are those of a page somebody is using. */
struct PageSituation
{
    enum class Word { Unknown, Rests, Busy }; ///< The page's own. One that does not answer is busy.

    bool selected = true;      ///< The open app, or a pop-out.
    bool fullScreen = false;
    bool windowOpen = true;    ///< Its window is shown and not minimised.
    bool loading = false;
    bool audible = false;
    Word word = Word::Unknown;
    qint64 unseenMs = 0;       ///< For how long the desktop has said that nothing of the window can be seen. 0: something can.
    bool windowActive = true;  ///< The keyboard is in its window.
    qint64 restMs = 0;         ///< Since somebody pointed, scrolled or typed in it, or it came into view. News makes it shorter.
    bool maySlow = true;       ///< The user's switch.
};

constexpr qint64 UnseenGraceMs = 1000; ///< A window that only goes to another screen must not flicker.
constexpr qint64 UseGraceMs = 3000;    ///< Reading goes on after the last movement.

/** With Word::Unknown the answer is never slower than today's. Who wants to know more asks the page. */
Pace paceOf(const PageSituation& page);

} // namespace hub
