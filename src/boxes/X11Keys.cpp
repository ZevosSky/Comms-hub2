/**
 * @file X11Keys.cpp
 * @brief See X11Keys.h.
 */
#include "boxes/X11Keys.h"

#include <QGuiApplication>

#include <xcb/xcb.h>

#include <cstdlib>
#include <memory>

namespace hub::x11
{

namespace
{

constexpr quint32 MaxWords = 4096;                          // Of a property. Any program can write to one.

struct Free { void operator()(void* reply) const { std::free(reply); } };
template <typename T> using Reply = std::unique_ptr<T, Free>;

} // namespace

xcb_connection_t* connection()
{
    const auto* const x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    return x11 ? x11->connection() : nullptr;
}

quint32 atom(xcb_connection_t* x, const char* name)
{
    const Reply<xcb_intern_atom_reply_t> reply(xcb_intern_atom_reply(x, xcb_intern_atom(x, false, quint16(qstrlen(name)), name), nullptr));
    return reply ? reply->atom : 0;
}

QList<quint32> property(xcb_connection_t* x, quint32 window, quint32 atom)
{
    const Reply<xcb_get_property_reply_t> reply(
        xcb_get_property_reply(x, xcb_get_property(x, false, window, atom, XCB_ATOM_ANY, 0, MaxWords), nullptr));
    if (!reply || reply->format != 32) { return {}; }
    const auto* const first = static_cast<const quint32*>(xcb_get_property_value(reply.get()));
    return QList<quint32>(first, first + reply->value_len);
}

QByteArray managerName(xcb_connection_t* x)
{
    const quint32 root = xcb_setup_roots_iterator(xcb_get_setup(x)).data->root;
    const quint32 manager = property(x, root, atom(x, "_NET_SUPPORTING_WM_CHECK")).value(0);
    if (!manager) { return {}; }
    const Reply<xcb_get_property_reply_t> reply(
        xcb_get_property_reply(x, xcb_get_property(x, false, manager, atom(x, "_NET_WM_NAME"), XCB_ATOM_ANY, 0, 16), nullptr));
    if (!reply || reply->format != 8) { return {}; }
    return { static_cast<const char*>(xcb_get_property_value(reply.get())), xcb_get_property_value_length(reply.get()) };
}

void acceptKeys(xcb_connection_t* x, quint32 window, bool accept, const QByteArray& manager)
{
    // ICCCM 4.1.2.4: flags, input, initial_state, icon_pixmap, icon_window, icon_x, icon_y, icon_mask, window_group.
    QList<quint32> hints = property(x, window, XCB_ATOM_WM_HINTS);
    hints.resize(9);
    constexpr quint32 inputHint = 1;
    if (!(hints[0] & inputHint) || (hints[1] != 0) != accept)
    {
        hints[0] |= inputHint;
        hints[1] = accept ? 1 : 0;
        xcb_change_property(x, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_HINTS, XCB_ATOM_WM_HINTS, 32, 9, hints.constData());
    }
    // Qt also offers to take the keyboard by itself (WM_TAKE_FOCUS), and hands it on to an open dialog when it is asked, but does
    // nothing for a window that said no: with the offer, a window manager chooses such a window and nobody gets the keys.
    // i3 is the exception: it gives them to every window it chooses, unless the offer is there.
    const bool offer = accept || manager == I3;
    static const quint32 protocolsAtom = atom(x, "WM_PROTOCOLS");
    static const quint32 takeFocus = atom(x, "WM_TAKE_FOCUS");
    QList<quint32> protocols = property(x, window, protocolsAtom);
    if (protocols.contains(takeFocus) != offer)
    {
        if (offer) { protocols.append(takeFocus); }
        else { protocols.removeAll(takeFocus); }
        xcb_change_property(x, XCB_PROP_MODE_REPLACE, window, protocolsAtom, XCB_ATOM_ATOM, 32, quint32(protocols.size()), protocols.constData());
    }
    xcb_flush(x);
}

} // namespace hub::x11
