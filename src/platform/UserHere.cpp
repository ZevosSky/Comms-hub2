/**
 * @file UserHere.cpp
 * @brief See UserHere.h.
 */
#include "platform/UserHere.h"

#include <QtGlobal>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <QGuiApplication>
#endif

namespace hub
{

bool isUserHere()
{
#ifdef Q_OS_WIN
    // Qt does not know while the keyboard is inside a page of Edge.
    DWORD process = 0;
    const HWND front = GetForegroundWindow();
    return front && GetWindowThreadProcessId(front, &process) && process == GetCurrentProcessId();
#else
    return QGuiApplication::focusWindow();
#endif
}

} // namespace hub
