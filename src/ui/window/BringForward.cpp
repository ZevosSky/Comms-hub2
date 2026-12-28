/**
 * @file BringForward.cpp
 * @brief See BringForward.h.
 */
#include "ui/window/BringForward.h"

#include <QGuiApplication>
#include <QWidget>

#if defined(Q_OS_LINUX) && __has_include(<xcb/xcb.h>)
#include <dlfcn.h>
#include <xcb/xcb.h>

#include <cstdlib>
#include <memory>
#define HUB_ASKS_X11
#endif

namespace hub
{

#ifdef HUB_ASKS_X11
namespace
{

/** The few functions of X11's client library that are needed here, from the copy that Qt is using: this loads nothing. */
struct Xcb
{
    Xcb()
    {
        isComplete = library && find(setup, "xcb_get_setup") && find(roots, "xcb_setup_roots_iterator") && find(intern, "xcb_intern_atom")
            && find(internReply, "xcb_intern_atom_reply") && find(get, "xcb_get_property") && find(getReply, "xcb_get_property_reply")
            && find(valueOf, "xcb_get_property_value") && find(send, "xcb_send_event") && find(flush, "xcb_flush");
    }
    template <typename Function>
    bool find(Function*& function, const char* name)
    {
        function = reinterpret_cast<Function*>(dlsym(library.get(), name));
        return function != nullptr;
    }

    struct Close { void operator()(void* open) const { dlclose(open); } };
    std::unique_ptr<void, Close> library { dlopen("libxcb.so.1", RTLD_LAZY | RTLD_NOLOAD) };
    decltype(xcb_get_setup)* setup = nullptr;
    decltype(xcb_setup_roots_iterator)* roots = nullptr;
    decltype(xcb_intern_atom)* intern = nullptr;
    decltype(xcb_intern_atom_reply)* internReply = nullptr;
    decltype(xcb_get_property)* get = nullptr;
    decltype(xcb_get_property_reply)* getReply = nullptr;
    decltype(xcb_get_property_value)* valueOf = nullptr;
    decltype(xcb_send_event)* send = nullptr;
    decltype(xcb_flush)* flush = nullptr;
    bool isComplete = false;
};

struct Free { void operator()(void* reply) const { std::free(reply); } };

/**
 * Asks for the window on the virtual desktop in use. Left to themselves, Xfce, MATE and openbox leave it on its own, whoever
 * wants it in front, and KWin takes the user there. Hiding it and showing it anew would do as well, but then MATE lets it
 * wander by the height of its title bar and forgets that it was maximised.
 */
void comeToThisDesktop(const QWidget& window)
{
    const auto* const x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    xcb_connection_t* const x = x11 ? x11->connection() : nullptr;
    if (!x) { return; }
    const Xcb xcb;
    if (!xcb.isComplete) { return; }

    const auto atom = [&](const char* name)
    {
        const std::unique_ptr<xcb_intern_atom_reply_t, Free> reply(xcb.internReply(x, xcb.intern(x, false, quint16(qstrlen(name)), name), nullptr));
        return reply ? reply->atom : xcb_atom_t(XCB_ATOM_NONE);
    };
    constexpr quint32 none = 0xFFFFFFFF;                    // As a desktop, the same number means all of them: nothing to do either.
    const auto desktopIn = [&](xcb_window_t of, xcb_atom_t property)
    {
        const std::unique_ptr<xcb_get_property_reply_t, Free> reply(xcb.getReply(x, xcb.get(x, false, of, property, XCB_ATOM_CARDINAL, 0, 1), nullptr));
        return reply && reply->format == 32 && reply->value_len == 1 ? *static_cast<const quint32*>(xcb.valueOf(reply.get())) : none;
    };
    const xcb_window_t root = xcb.roots(xcb.setup(x)).data->root;
    const auto id = xcb_window_t(window.internalWinId());
    const xcb_atom_t property = atom("_NET_WM_DESKTOP");
    const quint32 its = desktopIn(id, property);
    const quint32 inUse = desktopIn(root, atom("_NET_CURRENT_DESKTOP"));
    if (its == none || inUse == none || its == inUse) { return; }

    xcb_client_message_event_t message {};
    message.response_type = XCB_CLIENT_MESSAGE;
    message.format = 32;
    message.window = id;
    message.type = property;
    message.data.data32[0] = inUse;
    message.data.data32[1] = 1;                             // An ordinary program asks.
    xcb.send(x, false, root, XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT, reinterpret_cast<const char*>(&message));
    xcb.flush(x);
}

} // namespace
#endif

void bringForward(QWidget& window)
{
#ifdef HUB_ASKS_X11
    if (window.isVisible() && window.internalWinId()) { comeToThisDesktop(window); }
#endif
    if (window.isMinimized()) { window.setWindowState(window.windowState() & ~Qt::WindowMinimized); }
    window.show();
    window.raise();
    window.activateWindow();
}

} // namespace hub
