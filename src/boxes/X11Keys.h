/**
 * @file X11Keys.h
 * @brief Tells an X11 window manager whether a window may have the keyboard. Window managers hand it on by themselves, so a page
 *        could get at what somebody types into another program.
 */
#pragma once

#include <QByteArray>
#include <QList>

struct xcb_connection_t;

namespace hub::x11
{

xcb_connection_t* connection();                             ///< Qt's. Null when the program does not run on an X server.
quint32 atom(xcb_connection_t* x, const char* name);
QList<quint32> property(xcb_connection_t* x, quint32 window, quint32 atom);

/** What the window manager calls itself. */
QByteArray managerName(xcb_connection_t* x);
constexpr const char* I3 = "i3";

/** Window managers pass over a window that says no. `manager` is the name from above. */
void acceptKeys(xcb_connection_t* x, quint32 window, bool accept, const QByteArray& manager);

} // namespace hub::x11
