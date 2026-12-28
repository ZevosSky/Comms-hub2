/**
 * @file Pace.cpp
 * @brief See Pace.h.
 */
#include "core/Pace.h"

namespace hub
{

Pace paceOf(const PageSituation& page)
{
    if (!page.selected) { return Pace::Hidden; }            // Whatever it does: it may be asleep a moment later.
    if (page.fullScreen) { return Pace::Full; }
    if (!page.windowOpen) { return Pace::Hidden; }
    if (page.loading || page.audible || page.word != PageSituation::Word::Rests) { return Pace::Full; }
    if (page.unseenMs >= UnseenGraceMs) { return Pace::Hidden; }
    return page.maySlow && !page.windowActive && page.restMs >= UseGraceMs ? Pace::Slow : Pace::Full;
}

} // namespace hub
