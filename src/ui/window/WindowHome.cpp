/**
 * @file WindowHome.cpp
 * @brief See WindowHome.h.
 */
#include "ui/window/WindowHome.h"

#include "platform/InnerSize.h"
#include "platform/ScreenWatch.h"

#include <QEvent>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QWidget>
#include <QWindow>

#include <utility>

namespace hub
{

namespace
{

constexpr int RestMs = 400;

Q_LOGGING_CATEGORY(lcPlaces, "commshub.places", QtWarningMsg)

bool knowsPlace() { return !QGuiApplication::platformName().startsWith(QLatin1String("wayland")); }

} // namespace

WindowHome::WindowHome(QWidget& window, ScreenWatch& screens, const std::optional<WindowPlacement>& place, int titleBar)
    : QObject(&window), m_window(window), m_screens(&screens), m_home(window.minimumSize(), titleBar, place, knowsPlace())
{
    if (place)
    {
        // Only asked: which screen is the window's own is decided when everything is at rest. After signing in it often is not yet.
        window.setGeometry(Home(m_home).screensRested(*place, true, ScreenWatch::screens()).value_or(place->bounds));
        m_normal = window.geometry();
        if (place->maximized) { window.setWindowState(Qt::WindowMaximized); }
    }
    m_rest.setSingleShot(true);
    m_rest.setInterval(RestMs);
    connect(&m_rest, &QTimer::timeout, this, &WindowHome::rest);
    connect(&screens, &ScreenWatch::changed, this, [this] { m_home.screensChange(ScreenWatch::screens()); });
    connect(&screens, &ScreenWatch::settled, this, [this] { m_due = true; check(); });
    window.installEventFilter(this);
}

void WindowHome::takeNow()
{
    if (!m_rest.isActive()) { return; }
    m_rest.stop();
    rest();
}

bool WindowHome::eventFilter(QObject* watched, QEvent* event)
{
    // Made with a wrong idea of its frame, it is smaller than its place, and would be saved like that each time. Later, because
    // Qt is still about to give it the size once more.
    if (event->type() == QEvent::Show && !std::exchange(m_wasShown, true) && m_normal.isValid())
    {
        QMetaObject::invokeMethod(this, [this, size = m_normal.size()] { if (isSeen() && !isFilling()) { inner::setSize(m_window, size); } }, Qt::QueuedConnection);
    }
    switch (event->type())
    {
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::WindowStateChange:
    case QEvent::Show: m_rest.start(); break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

void WindowHome::rest()
{
    if (!m_screens || !m_screens->isSettled()) { return; }  // check() comes then.
    if (m_due) { check(); return; }
    if (isSeen() && m_home.rested(now(), ScreenWatch::screens())) { emit moved(*m_home.place()); }
}

void WindowHome::check()
{
    const bool movable = isSeen() && !isFilling();
    const WindowPlacement here = now();
    m_home.setTitleBar(titleBar());
    if (movable && !m_home.place()) { m_home = Home(m_window.minimumSize(), titleBar(), here, knowsPlace()); }
    const std::optional<WindowPlacement> before = m_home.place();
    if (const auto to = m_home.screensRested(here, movable, ScreenWatch::screens()))
    {
        m_window.windowHandle()->setGeometry(*to);
        inner::setSize(m_window, to->size());
        qCDebug(lcPlaces) << m_window.metaObject()->className() << "is at" << here.bounds << "and belongs at" << *to << "in pixels" << inner::pixels(m_window);
        m_rest.start();                                     // A window manager may refuse without a word: rest() finds out.
    }
    if (movable) { m_due = false; }
    if (m_home.place() && m_home.place() != before) { emit moved(*m_home.place()); }
}

bool WindowHome::isSeen() const
{
    return m_window.isVisible() && !m_window.isMinimized() && m_window.windowHandle();
}

bool WindowHome::isFilling() const
{
    return m_window.windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen);
}

int WindowHome::titleBar() const
{
    return m_window.windowFlags() & Qt::FramelessWindowHint ? 0 : geometry::TitleBar;
}

/** The window's own answer, because the widget only knows the last event: it is out of date when a window was moved without one. */
WindowPlacement WindowHome::now()
{
    const QWindow* const handle = m_window.windowHandle();
    QRect normal = isFilling() || !handle ? m_window.normalGeometry() : handle->geometry();
    if (const QSize inside = inner::pixels(m_window); inside.isValid() && isSeen() && !isFilling())
    {
        normal.setSize((QSizeF(inside) / m_window.devicePixelRatioF()).toSize());
    }
    // A window manager may give the size first and say a moment later that it is the maximised one. Qt takes it for the normal one.
    if (handle && isFilling() && normal == handle->geometry() && m_normal.isValid()) { normal = m_normal; }
    if (isSeen()) { m_normal = normal; }
    return { normal, m_window.isMaximized() };
}

} // namespace hub
