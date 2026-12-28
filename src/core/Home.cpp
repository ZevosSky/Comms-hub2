/**
 * @file Home.cpp
 * @brief See Home.h.
 */
#include "core/Home.h"

#include "core/Geometry.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace hub
{

namespace
{

constexpr int Slack = 8;                                    // A snapped window reaches over the edge by its invisible border.

/** A window manager may count its title bar differently when it gives a window its old place back. */
bool isAbout(const QRect& a, const QRect& b)
{
    const auto isNear = [](int one, int other) { return std::abs(one - other) <= geometry::TitleBar; };
    return isNear(a.x(), b.x()) && isNear(a.y(), b.y()) && isNear(a.width(), b.width()) && isNear(a.height(), b.height());
}

const ScreenArea* below(const QRect& window, const QList<ScreenArea>& screens)
{
    const ScreenArea* best = nullptr;
    qint64 most = 0;
    for (const ScreenArea& screen : screens)
    {
        const QRect both = window & screen.area;
        const qint64 shared = both.isEmpty() ? 0 : qint64(both.width()) * both.height();
        if (shared > most) { best = &screen; most = shared; }
    }
    return best;
}

bool isRoomFor(QSize size, const QList<ScreenArea>& screens)
{
    return std::ranges::any_of(screens, [size](const ScreenArea& screen) { return size.boundedTo(screen.area.size()) == size; });
}

} // namespace

Home::Home(QSize minimum, int titleBar, std::optional<WindowPlacement> saved, bool knowsPlace)
    : m_minimum(minimum), m_titleBar(titleBar), m_knowsPlace(knowsPlace), m_place(std::move(saved))
{
}

bool Home::rested(const WindowPlacement& now, const QList<ScreenArea>& screens)
{
    const bool moving = std::exchange(m_moving, false);
    const WindowPlacement before = std::exchange(m_seen, now);
    if (before == now) { return false; }
    if (std::exchange(m_asked, {}) == now.bounds || moving) { return false; }
    if (m_place && before.bounds == now.bounds)             // Only maximised or no longer: where it belongs otherwise stays as it was.
    {
        m_place->maximized = now.maximized;
        return true;
    }
    m_place = now;
    m_away = false;
    const ScreenArea* const screen = below(now.bounds, screens);
    m_screen = screen ? std::optional(*screen) : std::nullopt;
    return true;
}

bool Home::isTakenOff(const WindowPlacement& now, const QList<ScreenArea>& screens) const
{
    // Where there is no room for its old place, the window manager has to find it another one. On Wayland it chooses the size, too.
    return m_knowsPlace && m_seen.maximized && !now.maximized && !isAbout(now.bounds, m_seen.bounds) && isInside(m_seen.bounds, screens);
}

void Home::screensChange(const QList<ScreenArea>& screens)
{
    // A saved place that has not been on a screen at rest yet was never reached, whatever is there now.
    const bool isKnown = m_screen || !m_knowsPlace;
    if (m_place && !(isKnown && isThere(screens))) { m_away = true; }
}

std::optional<QRect> Home::screensRested(const WindowPlacement& now, bool movable, const QList<ScreenArea>& screens)
{
    if (screens.isEmpty()) { m_away = m_place.has_value(); return {}; }
    m_seen = now;                                           // Whatever moved it together with the screens was not the user.
    m_moving = false;
    m_asked = {};
    if (m_place) { m_place->maximized = now.maximized; }    // No screen does that: it was the user, before or after.
    // Without its screen, a saved place would seem to be there wherever it happens to fit, and drift with every change.
    if (m_place && !m_screen && isInside(m_place->bounds, screens)) { m_screen = *below(m_place->bounds, screens); }
    const bool there = m_place && isThere(screens);
    if (!there) { m_away = m_place.has_value(); }
    if (!movable) { return {}; }
    if (!m_knowsPlace && now.bounds.size() != m_shrunk && isRoomFor(now.bounds.size(), screens)) { return {}; }

    QRect target = now.bounds;
    if (there && std::exchange(m_away, false)) { target = m_place->bounds; }
    else if (!m_place) { if (!isInside(now.bounds, screens)) { target = fitted(now.bounds, screens); } }
    // A good place that the system has found is left alone. One made smaller for a small screen gets its size back.
    else if (!isInside(now.bounds, screens)) { target = there ? m_place->bounds : fitted(now.bounds, screens); }
    else if (!there && now.bounds.size() != m_place->bounds.size())
    {
        target = fitted(now.bounds, screens);
        // A new scale only rounds the size. That is put right on the spot.
        const QRect whole(now.bounds.topLeft(), m_place->bounds.size());
        const QSize off = whole.size() - now.bounds.size();
        const bool isRounded = std::abs(off.width()) <= Slack && std::abs(off.height()) <= Slack;
        if (isRounded && target.size() == whole.size() && isInside(whole, screens)) { target = whole; }
    }
    if (target == now.bounds) { return {}; }
    m_moving = true;
    m_asked = target;
    m_shrunk = target.size();
    return target;
}

bool Home::isThere(const QList<ScreenArea>& screens) const
{
    if (!m_knowsPlace) { return isRoomFor(m_place->bounds.size(), screens); }
    if (!m_screen) { return isInside(m_place->bounds, screens); }
    return std::ranges::any_of(screens, [this](const ScreenArea& screen) { return screen.isSame(*m_screen); });
}

bool Home::isInside(const QRect& bounds, const QList<ScreenArea>& screens) const
{
    const QRect whole = bounds.adjusted(0, -m_titleBar, 0, 0);
    return std::ranges::any_of(screens, [&](const ScreenArea& screen) { return screen.workArea.adjusted(-Slack, 0, Slack, Slack).contains(whole); });
}

/** The user's size and, as far as it goes, place, on the screen where the window is now. */
QRect Home::fitted(const QRect& near, const QList<ScreenArea>& screens) const
{
    const QRect wanted = m_place ? m_place->bounds : near;
    const ScreenArea* screen = below(near, screens);
    if (!screen) { screen = below(wanted, screens); }
    if (!screen) { screen = &screens.first(); }             // The main one.
    const QRect room = screen->workArea.adjusted(0, m_titleBar, 0, 0);
    const QSize size = wanted.size().boundedTo(room.size()).expandedTo(m_minimum);
    // The title bar wins where the window is larger than the screen: it is what one can move it by.
    return { QPoint(std::max(room.x(), std::min(wanted.x(), room.x() + room.width() - size.width())),
                    std::max(room.y(), std::min(wanted.y(), room.y() + room.height() - size.height()))), size };
}

} // namespace hub
