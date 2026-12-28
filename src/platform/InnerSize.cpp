/**
 * @file InnerSize.cpp
 * @brief See InnerSize.h.
 */
#include "platform/InnerSize.h"

#include <QWidget>

#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <cmath>
#endif

namespace hub::inner
{

#ifdef Q_OS_WIN

QSize pixels(const QWidget& window)
{
    RECT inside {};
    const HWND handle = reinterpret_cast<HWND>(window.internalWinId());
    if (!handle || !GetClientRect(handle, &inside)) { return {}; }
    return { int(inside.right), int(inside.bottom) };
}

void setSize(QWidget& window, const QSize& size)
{
    const HWND handle = reinterpret_cast<HWND>(window.internalWinId());
    const double scale = window.devicePixelRatioF();
    const QSize now = pixels(window), wanted = (QSizeF(size) * scale).toSize();
    RECT outside {};
    if (!now.isValid() || now == wanted || std::abs(GetDpiForWindow(handle) / 96.0 - scale) > 0.01 || !GetWindowRect(handle, &outside)) { return; }
    SetWindowPos(handle, nullptr, 0, 0, int(outside.right - outside.left) + wanted.width() - now.width(),
                 int(outside.bottom - outside.top) + wanted.height() - now.height(), SWP_NOMOVE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
}

#else

QSize pixels(const QWidget&) { return {}; }
void setSize(QWidget&, const QSize&) {}

#endif

} // namespace hub::inner
