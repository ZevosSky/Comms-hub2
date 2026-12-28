/**
 * @file Screens.h
 * @brief Screens on the offscreen platform that come, go and change while a test runs. Qt tells the program about them as it
 *        does about real ones.
 */
#pragma once

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QLibrary>
#include <QList>
#include <QRect>
#include <QScreen>
#include <QString>
#include <QWindow>

#if __has_include(<qpa/qplatformnativeinterface.h>)
#include <qpa/qplatformnativeinterface.h>
#include <qpa/qwindowsysteminterface.h>
#define COMMSHUB_TEST_SCREENS
#endif

#include <algorithm>
#include <cstdlib>
#include <memory>

namespace screens
{

struct Screen
{
    QString name;                                           ///< One that stays the same is the same screen.
    QRect area;
    int dpi = 96;                                           ///< 144: a scale of 150 %, and the program sees a smaller area.
};

/** These screens and no others. The first new one of an empty desk is the primary one. False: not possible here, skip the test. */
inline bool set([[maybe_unused]] const QList<Screen>& wanted)
{
#ifdef COMMSHUB_TEST_SCREENS
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) { return false; }
    QPlatformNativeInterface* const platform = QGuiApplication::platformNativeInterface();
    using SetConfiguration = void (*)(const QJsonObject&, QPlatformNativeInterface*);
    const auto setConfiguration = reinterpret_cast<SetConfiguration>(platform ? platform->nativeResourceForIntegration("setConfiguration") : nullptr);
    if (!setConfiguration) { return false; }
    QJsonArray list;
    for (const Screen& screen : wanted)
    {
        list.append(QJsonObject { { QStringLiteral("name"), screen.name }, { QStringLiteral("x"), screen.area.x() }, { QStringLiteral("y"), screen.area.y() },
                                  { QStringLiteral("width"), screen.area.width() }, { QStringLiteral("height"), screen.area.height() },
                                  { QStringLiteral("logicalDpi"), screen.dpi } });
    }
    setConfiguration({ { QStringLiteral("screens"), list } }, platform);
    return true;
#else
    return false;
#endif
}

/** The desktop gives the keyboard to this window. */
inline void keyboardTo([[maybe_unused]] QWindow* window)
{
#ifdef COMMSHUB_TEST_SCREENS
    QWindowSystemInterface::handleFocusWindowChanged<QWindowSystemInterface::SynchronousDelivery>(window);
#endif
}

/** The user goes to another program. */
inline void keyboardElsewhere() { keyboardTo(nullptr); }

/** The mouse comes to this window, or the window to the mouse. */
inline void mouseOver([[maybe_unused]] QWindow& window)
{
#ifdef COMMSHUB_TEST_SCREENS
    QWindowSystemInterface::handleEnterEvent<QWindowSystemInterface::SynchronousDelivery>(&window, { 5, 5 }, window.mapToGlobal(QPoint(5, 5)));
#endif
}

/** The desktop, or Qt's own part for it, says that the window is somewhere else. */
inline void movedTo([[maybe_unused]] QWindow& window, [[maybe_unused]] const QPoint& corner)
{
#ifdef COMMSHUB_TEST_SCREENS
    QWindowSystemInterface::handleGeometryChange<QWindowSystemInterface::SynchronousDelivery>(&window, QRect(corner, window.size()));
#endif
}

/** The desktop takes the full screen away from it and gives it this place. */
inline void ordinary([[maybe_unused]] QWindow& window, [[maybe_unused]] const QRect& place)
{
#ifdef COMMSHUB_TEST_SCREENS
    QWindowSystemInterface::handleGeometryChange<QWindowSystemInterface::SynchronousDelivery>(&window, place);
    QWindowSystemInterface::handleWindowStateChanged<QWindowSystemInterface::SynchronousDelivery>(&window, Qt::WindowNoState);
#endif
}

/** It is maximised, but not because the program has asked for it. */
inline void maximisedByTheDesktop([[maybe_unused]] QWindow& window)
{
#ifdef COMMSHUB_TEST_SCREENS
    QWindowSystemInterface::handleWindowStateChanged<QWindowSystemInterface::SynchronousDelivery>(&window, Qt::WindowMaximized);
#endif
}

inline QScreen* named(const QString& name)
{
    const QList<QScreen*> all = QGuiApplication::screens();
    const auto found = std::ranges::find(all, name, &QScreen::name);
    return found == all.end() ? nullptr : *found;
}

/** Goes to another virtual desktop as a pager does: one message to the window manager. False: there is no way to ask. */
inline bool goToDesktop([[maybe_unused]] quint32 number)
{
#ifdef Q_OS_WIN
    return false;
#else
    const auto* const x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!x11 || !x11->connection()) { return false; }
    struct Cookie { unsigned int sequence; };
    struct Screens { const quint32* first; int more; int index; }; // A screen begins with its root window.
    struct Atom { quint8 type, pad; quint16 sequence; quint32 length, atom; };
    struct Message { quint8 type, format; quint16 sequence; quint32 window, atom, data[5]; };
    QLibrary xcb(QStringLiteral("xcb"), 1);                 // Loaded already, by Qt.
    const auto intern = reinterpret_cast<Cookie (*)(xcb_connection_t*, quint8, quint16, const char*)>(xcb.resolve("xcb_intern_atom"));
    const auto internReply = reinterpret_cast<Atom* (*)(xcb_connection_t*, Cookie, void*)>(xcb.resolve("xcb_intern_atom_reply"));
    const auto setup = reinterpret_cast<const void* (*)(xcb_connection_t*)>(xcb.resolve("xcb_get_setup"));
    const auto roots = reinterpret_cast<Screens (*)(const void*)>(xcb.resolve("xcb_setup_roots_iterator"));
    const auto send = reinterpret_cast<Cookie (*)(xcb_connection_t*, quint8, quint32, quint32, const char*)>(xcb.resolve("xcb_send_event"));
    const auto flush = reinterpret_cast<int (*)(xcb_connection_t*)>(xcb.resolve("xcb_flush"));
    if (!intern || !internReply || !setup || !roots || !send || !flush) { return false; }
    constexpr QByteArrayView name("_NET_CURRENT_DESKTOP");
    const std::unique_ptr<Atom, decltype(&std::free)> atom(internReply(x11->connection(), intern(x11->connection(), 1, quint16(name.size()), name.data()), nullptr), &std::free);
    if (!atom || !atom->atom) { return false; }
    const quint32 root = *roots(setup(x11->connection())).first;
    const Message message { 33, 32, 0, root, atom->atom, { number, 0, 0, 0, 0 } };
    constexpr quint32 toTheManager = 0x180000;              // SubstructureNotify and SubstructureRedirect.
    send(x11->connection(), 0, root, toTheManager, reinterpret_cast<const char*>(&message));
    flush(x11->connection());
    return true;
#endif
}

} // namespace screens
