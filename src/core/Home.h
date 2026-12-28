/**
 * @file Home.h
 * @brief Where a window belongs while screens come, go and change. Pure decisions in logical pixels: no window and no
 *        screen of the system in here.
 *
 * Only the user gives a window its place. What the system or this program does to it because the screens changed is never
 * learned, so nothing has to be put away before a game starts and nothing is lost when it crashes. Nor does anything add up:
 * whatever screens and scales come in between, every place is worked out from the user's own.
 *
 * Two limits. On another screen than the place's own, a good place that the system has found is left alone, so there the window
 * may wander a little with every change. And a saved place does not say which screen was its own: it is the first that has room
 * for it when everything is at rest after the start.
 */
#pragma once

#include "core/Types.h"

#include <QList>
#include <QRect>
#include <QSize>

#include <optional>

namespace hub
{

struct ScreenArea
{
    QRect area;
    QRect workArea;                                         ///< Without taskbars and panels.
    double scale = 1.0;                                     ///< 4K at 200 % and 1080p at 100 % have the same `area`.
    bool isSame(const ScreenArea& other) const { return area == other.area && scale == other.scale; } ///< A moved taskbar is no other screen.
};

class Home
{
public:
    /**
     * `titleBar` is what the system draws above the window's bounds, 0 for a window that draws its own. `knowsPlace` is false on
     * Wayland: where such a window is stays the desktop's secret, and its size is the desktop's word. It is touched only when it
     * is larger than every screen, and once more when there is room again.
     */
    Home(QSize minimum, int titleBar, std::optional<WindowPlacement> saved = {}, bool knowsPlace = true);

    /** The window has come to rest while the screens stayed as they are. True: the user gave it this place, save it. */
    bool rested(const WindowPlacement& now, const QList<ScreenArea>& screens);

    /** The last time it was seen, it was maximised. */
    bool wasMaximized() const { return m_seen.maximized; }

    /**
     * It is maximised no longer, and not where that alone would have brought it either: the user has pulled it off or snapped it.
     * Only for systems that leave the place below a maximised window alone when the screens change. Windows does not.
     */
    bool isTakenOff(const WindowPlacement& now, const QList<ScreenArea>& screens) const;

    /** The screens are changing, and may be the old ones again before they come to rest: the system has moved the window all the same. */
    void screensChange(const QList<ScreenArea>& screens);

    /**
     * The screens have changed and come to rest, or a window that missed that is seen again. `movable` is false for a
     * window that is hidden, minimised or maximised: the system places those. Returns where to put the window, if anywhere;
     * rested() has to be called once after that move, also when the system has refused it.
     */
    std::optional<QRect> screensRested(const WindowPlacement& now, bool movable, const QList<ScreenArea>& screens);

    const std::optional<WindowPlacement>& place() const { return m_place; }
    void setTitleBar(int titleBar) { m_titleBar = titleBar; } ///< The user can change who draws it.

private:
    bool isThere(const QList<ScreenArea>& screens) const;
    bool isInside(const QRect& bounds, const QList<ScreenArea>& screens) const;
    QRect fitted(const QRect& near, const QList<ScreenArea>& screens) const;

    QSize m_minimum;
    int m_titleBar;
    bool m_knowsPlace;
    std::optional<WindowPlacement> m_place;                 ///< The user's.
    std::optional<ScreenArea> m_screen;                     ///< The one that was below it then. For a saved place the first that has room for it.
    QSize m_shrunk;                                         ///< What it was given last, where only the size is known.
    WindowPlacement m_seen;                                 ///< At the last call.
    bool m_away = false;                                    ///< Its screen was gone at some time since the user placed it.
    bool m_moving = false;                                  ///< The next thing that is seen is our own move, whatever became of it.
    QRect m_asked;                                          ///< Seen there later, it is still that move. Null once it has moved.
};

} // namespace hub
