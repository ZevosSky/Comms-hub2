/**
 * @file VirtualDesktop.cpp
 * @brief See VirtualDesktop.h. The properties are those of the Extended Window Manager Hints.
 */
#include "platform/VirtualDesktop.h"

#include <QGuiApplication>
#include <QWidget>

#ifndef Q_OS_WIN

#include <xcb/xcb.h>

#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>

namespace hub::desktops
{

namespace
{

constexpr quint32 AllDesktops = 0xFFFFFFFF;
constexpr std::string_view Current = "_NET_CURRENT_DESKTOP";
constexpr std::string_view Place = "_NET_WM_DESKTOP";

struct Free { void operator()(void* reply) const { std::free(reply); } };
template <typename T> using Reply = std::unique_ptr<T, Free>;

xcb_connection_t* server()
{
    const auto* const x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    return x11 ? x11->connection() : nullptr;
}

xcb_window_t root(xcb_connection_t* x) { return xcb_setup_roots_iterator(xcb_get_setup(x)).data->root; }

xcb_atom_t atom(xcb_connection_t* x, std::string_view name)
{
    const Reply<xcb_intern_atom_reply_t> reply(xcb_intern_atom_reply(x, xcb_intern_atom(x, false, quint16(name.size()), name.data()), nullptr));
    return reply ? reply->atom : 0;
}

std::optional<quint32> number(xcb_connection_t* x, xcb_window_t window, std::string_view name)
{
    const Reply<xcb_get_property_reply_t> reply(
        xcb_get_property_reply(x, xcb_get_property(x, false, window, atom(x, name), XCB_ATOM_CARDINAL, 0, 1), nullptr));
    if (!reply || reply->format != 32 || xcb_get_property_value_length(reply.get()) != 4) { return std::nullopt; }
    return *static_cast<const quint32*>(xcb_get_property_value(reply.get()));
}

} // namespace

bool isElsewhere(const QWidget& window)
{
    xcb_connection_t* const x = server();
    if (!x || !window.windowHandle()) { return false; }
    const std::optional<quint32> here = number(x, root(x), Current);
    const std::optional<quint32> there = number(x, xcb_window_t(window.internalWinId()), Place);
    return here && there && *there != AllDesktops && *there != *here;
}

void bringHere(QWidget& window)
{
    if (!isElsewhere(window)) { return; }
    if (const std::optional<quint32> here = number(server(), root(server()), Current)) { send(window, *here); }
}

void send(QWidget& window, quint32 desktop)
{
    xcb_connection_t* const x = server();
    if (!x || !window.windowHandle()) { return; }
    const xcb_window_t id = xcb_window_t(window.internalWinId());
    if (!window.isVisible())
    {
        // Nobody looks after a hidden window, but some window managers read this when it is shown.
        xcb_change_property(x, XCB_PROP_MODE_REPLACE, id, atom(x, Place), XCB_ATOM_CARDINAL, 32, 1, &desktop);
    }
    else
    {
        xcb_client_message_event_t message {};
        message.response_type = XCB_CLIENT_MESSAGE;
        message.format = 32;
        message.window = id;
        message.type = atom(x, Place);
        message.data.data32[0] = desktop;
        message.data.data32[1] = 1;                         // From a program, not from a pager.
        xcb_send_event(x, false, root(x), XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT,
                       reinterpret_cast<const char*>(&message));
    }
    xcb_flush(x);
}

} // namespace hub::desktops

#else

namespace hub::desktops
{

bool isElsewhere(const QWidget&) { return false; }
void bringHere(QWidget&) {}
void send(QWidget&, quint32) {}

} // namespace hub::desktops

#endif
