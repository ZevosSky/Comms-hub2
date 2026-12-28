/**
 * @file Corners.cpp
 * @brief A mask under X11, with half covered pixels only where a compositor blends them.
 */
#include "boxes/Corners.h"

#include <QEvent>
#include <QGuiApplication>
#include <QWidget>

#if QT_CONFIG(xcb)
#include <QLibrary>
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
    const auto* x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!x11 || !x11->display()) { return true; }
    // From the library that Qt has loaded already: the program itself needs nothing else of X11.
    using Intern = unsigned long (*)(Display*, const char*, int);
    using Owner = unsigned long (*)(Display*, unsigned long);
    using Number = int (*)(Display*);
    static QLibrary xlib(QStringLiteral("X11"), 6);
    static const auto intern = reinterpret_cast<Intern>(xlib.resolve("XInternAtom"));
    static const auto owner = reinterpret_cast<Owner>(xlib.resolve("XGetSelectionOwner"));
    static const auto number = reinterpret_cast<Number>(xlib.resolve("XDefaultScreen"));
    if (!intern || !owner || !number) { return true; }
    // A compositor holds this for as long as it runs.
    static const unsigned long running = intern(x11->display(), QByteArray("_NET_WM_CM_S" + QByteArray::number(number(x11->display()))).constData(), 0);
    return owner(x11->display(), running) != 0;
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

void cutCorners(QWidget& window, int radius, const geometry::RoundCorners& corners, int away)
{
    if (QGuiApplication::platformName() != QLatin1String("xcb")) { return; }
    setShape(window, geometry::roundRegion(window.size(), radius, corners, blendsWithScreen()).translated(away, 0));
}

} // namespace hub
