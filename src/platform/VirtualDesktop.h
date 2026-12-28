/**
 * @file VirtualDesktop.h
 * @brief Windows that are on another virtual desktop than the user. Only on X11: elsewhere the system goes to a window that is
 *        called, or brings it, and nothing here does anything.
 */
#pragma once

#include <QtGlobal>

class QWidget;

namespace hub::desktops
{

bool isElsewhere(const QWidget& window);
/**
 * For a window that the user has called. Left to themselves, Xfce, MATE and openbox leave it on its own desktop and at most make
 * it blink, and KWin takes the user there. Hiding it and showing it anew would do as well, but then MATE lets it wander by the
 * height of its title bar and forgets that it was maximised.
 */
void bringHere(QWidget& window);
/** `desktop`: counted from 0, as window managers do. */
void send(QWidget& window, quint32 desktop);

} // namespace hub::desktops
