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
/** For a window that the user has called. Most window managers would only make it blink on its own desktop. */
void bringHere(QWidget& window);
/** `desktop`: counted from 0, as window managers do. */
void send(QWidget& window, quint32 desktop);

} // namespace hub::desktops
