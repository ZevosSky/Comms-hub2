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

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace hub
{

namespace
{

constexpr int RestMs = 400;

Q_LOGGING_CATEGORY(lcPlaces, "commshub.places", QtWarningMsg)

bool knowsPlace() { return !QGuiApplication::platformName().startsWith(QLatin1String("wayland")); }

#ifdef Q_OS_WIN
/** In a half or a quarter of the screen. Since Windows 10 1903; no import library has it. */
bool isSnapped(const QWidget& window)
{
    using Function = BOOL(WINAPI*)(HWND);
    static const auto isArranged = reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "IsWindowArranged")));
    return isArranged && isArranged(reinterpret_cast<HWND>(window.internalWinId()));
}
#endif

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
    connect(&screens, &ScreenWatch::changed, this, [this] { m_isDragged = false; m_home.screensChange(ScreenWatch::screens()); });
    connect(&screens, &ScreenWatch::settled, this, [this] { m_due = true; decide(); });
    window.installEventFilter(this);
#ifdef Q_OS_WIN
    qApp->installNativeEventFilter(this);
#endif
}

WindowHome::~WindowHome()
{
#ifdef Q_OS_WIN
    if (qApp) { qApp->removeNativeEventFilter(this); }
#endif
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

bool WindowHome::nativeEventFilter([[maybe_unused]] const QByteArray& type, [[maybe_unused]] void* message, qintptr*)
{
#ifdef Q_OS_WIN
    const auto* const msg = static_cast<const MSG*>(message);
    if ((msg->message != WM_ENTERSIZEMOVE && msg->message != WM_EXITSIZEMOVE) || msg->hwnd != reinterpret_cast<HWND>(m_window.internalWinId())) { return false; }
    const QRect here = m_window.windowHandle()->geometry();
    if (msg->message == WM_ENTERSIZEMOVE) { m_heldAt = here; }
    else if (const std::optional<QRect> before = std::exchange(m_heldAt, {}))
    {
        m_isDragged = m_isDragged || *before != here;
        m_rest.start();
    }
#endif
    return false;
}

void WindowHome::rest()
{
    if (m_screens && m_screens->isSettled()) { decide(); }  // Otherwise settled() comes.
}

void WindowHome::decide()
{
    if (m_heldAt) { return; }                               // Nobody pulls it out of the user's hand. This comes again when it is dropped.
    if (m_due && !isPlacedByUser()) { check(); return; }
    m_due = m_isDragged = false;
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

bool WindowHome::isPlacedByUser()
{
    if (!isSeen() || isFilling()) { return false; }
    if (m_isDragged) { return true; }
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == QLatin1String("windows")) { return m_home.wasMaximized() && isSnapped(m_window); }
#endif
    return m_home.isTakenOff(now(), ScreenWatch::screens());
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
