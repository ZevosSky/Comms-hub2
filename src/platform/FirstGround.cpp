/**
 * @file FirstGround.cpp
 * @brief See FirstGround.h.
 */
#include "platform/FirstGround.h"

#include <QEvent>
#include <QGuiApplication>
#include <QWidget>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <utility>

namespace hub
{

#ifdef Q_OS_WIN
namespace
{

void fill(HDC to, const RECT& place, const QColor& colour)
{
    const HBRUSH ground = CreateSolidBrush(RGB(colour.red(), colour.green(), colour.blue()));
    FillRect(to, &place, ground);
    DeleteObject(ground);
}

/** Below the windows in it as well, which a window of Qt is never asked to paint. */
void fillWhole(HWND window, const RECT& place, const QColor& colour)
{
    const HDC all = GetDCEx(window, nullptr, DCX_CACHE);
    if (!all) { return; }
    fill(all, place, colour);
    ReleaseDC(window, all);
}

} // namespace
#endif

FirstGround::FirstGround(QWidget* window, std::function<QColor()> colour) : QObject(window), m_window(window), m_colour(std::move(colour))
{
    window->installEventFilter(this);
}

bool FirstGround::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_window) { return false; }
    if (event->type() == QEvent::Paint) { m_isDrawn = true; }
    // Windows forgets what was in a window that is hidden, as the dock's is each time it is folded. Not in one that is minimised.
    else if (event->type() == QEvent::Hide && !event->spontaneous()) { m_isLaid = m_isDrawn = false; }
    return false;
}

bool FirstGround::nativeEvent([[maybe_unused]] void* message, [[maybe_unused]] qintptr* result)
{
#ifdef Q_OS_WIN
    const auto* const msg = static_cast<const MSG*>(message);
    if (m_isDrawn || msg->hwnd != reinterpret_cast<HWND>(m_window->internalWinId())) { return false; }
    const bool isAsked = msg->message == WM_ERASEBKGND;
    // Windows makes the window the active one before it asks, and what follows from that can take three frames, with the window on the screen.
    const bool isNew = !m_isLaid && IsWindowVisible(msg->hwnd);
    if (!isAsked && !isNew) { return false; }
    RECT all {};
    GetClientRect(msg->hwnd, &all);
    if (isNew && !IsRectEmpty(&all))                        // Minimised it has no room.
    {
        m_isLaid = true;
        fillWhole(msg->hwnd, all, m_colour());
    }
    if (!isAsked) { return false; }
    fill(reinterpret_cast<HDC>(msg->wParam), all, m_colour());
    *result = 1;                                            // It is done.
    return true;
#else
    return false;
#endif
}

void layGround([[maybe_unused]] const QWidget& place, [[maybe_unused]] const QColor& colour)
{
#ifdef Q_OS_WIN
    // The platform of most tests only counts its windows, and Windows takes a small number for the window of somebody else.
    if (QGuiApplication::platformName() != QLatin1String("windows")) { return; }
    const QWidget* const window = place.window();
    const HWND handle = reinterpret_cast<HWND>(window->internalWinId());
    if (!handle || !IsWindowVisible(handle)) { return; }
    const double scale = window->devicePixelRatioF();
    const QRectF part(QRect(place.mapTo(window, QPoint()), place.size()));
    fillWhole(handle, { qRound(part.left() * scale), qRound(part.top() * scale), qRound(part.right() * scale), qRound(part.bottom() * scale) }, colour);
#endif
}

} // namespace hub
