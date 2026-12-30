/**
 * @file FirstGround.cpp
 * @brief See FirstGround.h.
 */
#include "platform/FirstGround.h"

#include <QEvent>
#include <QWidget>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <utility>

namespace hub
{

FirstGround::FirstGround(QWidget* window, std::function<QColor()> colour) : QObject(window), m_window(window), m_colour(std::move(colour))
{
    window->installEventFilter(this);
}

bool FirstGround::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_window || event->type() != QEvent::Paint) { return false; }
    m_isDrawn = true;
    m_window->removeEventFilter(this);
    return false;
}

bool FirstGround::nativeEvent([[maybe_unused]] void* message, [[maybe_unused]] qintptr* result)
{
#ifdef Q_OS_WIN
    const auto* const msg = static_cast<const MSG*>(message);
    if (m_isDrawn || msg->message != WM_ERASEBKGND || msg->hwnd != reinterpret_cast<HWND>(m_window->internalWinId())) { return false; }
    RECT all {};
    GetClientRect(msg->hwnd, &all);
    const QColor colour = m_colour();
    const HBRUSH ground = CreateSolidBrush(RGB(colour.red(), colour.green(), colour.blue()));
    FillRect(reinterpret_cast<HDC>(msg->wParam), &all, ground);
    DeleteObject(ground);
    *result = 1;                                            // It is done.
    return true;
#else
    return false;
#endif
}

} // namespace hub
