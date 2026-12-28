/**
 * @file Corners.cpp
 * @brief A mask under X11, with half covered pixels only where a compositor blends them.
 */
#include "boxes/Corners.h"

#include <QEvent>
#include <QGuiApplication>
#include <QWidget>

#if QT_CONFIG(xcb)
#include <cstdlib>
#include <memory>
#include <string_view>
#include <xcb/xcb.h>
#endif

namespace hub
{

namespace
{

/** Qt keeps a mask in the pixels of the screen the window was on when it got it, and a menu gets its own before its place. */
class Reshaper final : public QObject
{
public:
    explicit Reshaper(QWidget& window) : QObject(&window) { window.installEventFilter(this); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::DevicePixelRatioChange && watched == parent())
        {
            auto& window = static_cast<QWidget&>(*watched);
            const QRegion shape = window.mask();
            window.clearMask();                             // The same again would change nothing.
            window.setMask(shape);
        }
        return false;
    }
};

} // namespace

bool blendsWithScreen()
{
#if QT_CONFIG(xcb)
    const auto* const x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    xcb_connection_t* const server = x11 ? x11->connection() : nullptr;
    if (!server) { return true; }
    // A compositor holds this for as long as it runs. The number counts what X11 calls screens, and today there is only one.
    constexpr std::string_view Name = "_NET_WM_CM_S0";
    struct Free { void operator()(void* reply) const { std::free(reply); } };
    static const std::unique_ptr<xcb_intern_atom_reply_t, Free> running(
        xcb_intern_atom_reply(server, xcb_intern_atom(server, false, uint16_t(Name.size()), Name.data()), nullptr));
    if (!running) { return true; }
    const std::unique_ptr<xcb_get_selection_owner_reply_t, Free> answer(
        xcb_get_selection_owner_reply(server, xcb_get_selection_owner(server, running->atom), nullptr));
    return !answer || answer->owner != XCB_NONE;
#else
    return true;
#endif
}

void setShape(QWidget& window, const QRegion& shape)
{
    static const QString name = QStringLiteral("reshaper");
    if (!window.findChild<QObject*>(name, Qt::FindDirectChildrenOnly)) { (new Reshaper(window))->setObjectName(name); } // Its child.
    window.setMask(shape);
}

void cutCorners(QWidget& window, int radius, const geometry::RoundCorners& corners, const QRect& area)
{
    if (QGuiApplication::platformName() != QLatin1String("xcb")) { return; }
    const QRect drawn = area.isNull() ? window.rect() : area;
    setShape(window, geometry::roundRegion(drawn.size(), radius, corners, blendsWithScreen()).translated(drawn.topLeft()));
}

} // namespace hub
