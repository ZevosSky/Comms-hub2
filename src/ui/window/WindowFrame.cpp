/**
 * @file WindowFrame.cpp
 * @brief See WindowFrame.h.
 */
#include "ui/window/WindowFrame.h"

#include <QApplication>
#include <QMouseEvent>
#include <QWidget>
#include <QWindow>

#include <cmath>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#endif

namespace hub
{

namespace
{

constexpr int GripWidth = 5;                                // Less than the page's inset, so no page lies below one.
constexpr int GripCorner = 14;

#ifdef Q_OS_WIN
constexpr UINT FrameChanged = SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE;

bool hasHiddenTaskbar(UINT edge, const RECT& monitor)
{
    APPBARDATA bar {};
    bar.cbSize = sizeof(bar);
    bar.uEdge = edge;
    bar.rc = monitor;
    return SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &bar) != 0;
}

MONITORINFO infoOf(HMONITOR monitor)
{
    MONITORINFO info {};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    return info;
}

/**
 * Where a maximised window belongs: beside the taskbar, not over it. A taskbar that hides leaves the whole screen, but a
 * window as large as the screen counts as a full-screen one and the bar would not come out again, so it stays two pixels short.
 */
RECT maximizedArea(const MONITORINFO& monitor)
{
    RECT area = monitor.rcWork;
    if (hasHiddenTaskbar(ABE_TOP, monitor.rcMonitor)) { area.top += 2; }
    else if (hasHiddenTaskbar(ABE_LEFT, monitor.rcMonitor)) { area.left += 2; }
    else if (hasHiddenTaskbar(ABE_RIGHT, monitor.rcMonitor)) { area.right -= 2; }
    else if (hasHiddenTaskbar(ABE_BOTTOM, monitor.rcMonitor)) { area.bottom -= 2; }
    return area;
}
#endif

} // namespace

/** A strip along an edge, or a corner. It paints nothing. */
class WindowFrame::Grip : public QWidget
{
public:
    Grip(WindowFrame& frame, Qt::Edges edges, QWidget* parent) : QWidget(parent), m_frame(frame), m_edges(edges)
    {
        const bool vertical = edges & (Qt::LeftEdge | Qt::RightEdge);
        const bool horizontal = edges & (Qt::TopEdge | Qt::BottomEdge);
        const bool falling = edges == (Qt::TopEdge | Qt::LeftEdge) || edges == (Qt::BottomEdge | Qt::RightEdge);
        setCursor(vertical && horizontal ? (falling ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor) : vertical ? Qt::SizeHorCursor : Qt::SizeVerCursor);
    }

    void place(QSize window)
    {
        const bool corner = (m_edges & (Qt::LeftEdge | Qt::RightEdge)) && (m_edges & (Qt::TopEdge | Qt::BottomEdge));
        QRect area(GripCorner, GripCorner, window.width() - 2 * GripCorner, window.height() - 2 * GripCorner);
        // A corner is as thin as an edge, but takes the end of the longer one: nothing inside the window is covered.
        if (corner) { area.setWidth(GripCorner); area.setHeight(GripWidth); }
        if (m_edges & Qt::LeftEdge) { area.setLeft(0); if (!corner) { area.setWidth(GripWidth); } else { area.setWidth(GripCorner); } }
        if (m_edges & Qt::RightEdge) { const int w = corner ? GripCorner : GripWidth; area.setLeft(window.width() - w); area.setWidth(w); }
        if (m_edges & Qt::TopEdge) { area.setTop(0); area.setHeight(GripWidth); }
        if (m_edges & Qt::BottomEdge) { area.setTop(window.height() - GripWidth); area.setHeight(GripWidth); }
        setGeometry(area);
        raise();
    }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) { return; }
        QWindow* handle = window()->windowHandle();
        if (!handle || !handle->startSystemResize(m_edges)) { emit m_frame.unavailable(); }
    }

private:
    WindowFrame& m_frame;                                   ///< Owned by the same window.
    Qt::Edges m_edges;
};

WindowFrame::WindowFrame(QWidget* window, Buttons buttons) : QObject(window), m_window(window), m_buttons(std::move(buttons)) {}

bool WindowFrame::isPossible()
{
    const QString platform = QGuiApplication::platformName();
    return platform == QLatin1String("windows") || platform == QLatin1String("xcb") || platform.startsWith(QLatin1String("wayland"))
        || platform == QLatin1String("offscreen");           // For tests: there is no window manager to miss.
}

void WindowFrame::setOwn(bool own)
{
    own = own && isPossible();
    if (m_own == own) { return; }
    m_own = own;
    // Not QWidget::setWindowFlags(): it would hide the window and make it and every native page in it again. The
    // platforms change the frame of a living window themselves.
    m_window->overrideWindowFlags(m_window->windowFlags().setFlag(Qt::FramelessWindowHint, own));
    if (QWindow* handle = m_window->windowHandle()) { handle->setFlags(m_window->windowFlags()); }
#ifdef Q_OS_WIN
    // Nobody else tells Windows to ask once more how much of the window is ours, and the system's title bar would have no room.
    if (const HWND window = reinterpret_cast<HWND>(m_window->internalWinId()); window && !own) { SetWindowPos(window, nullptr, 0, 0, 0, 0, FrameChanged); }
#endif
    place();
}

void WindowFrame::place()
{
    prepare();
#ifndef Q_OS_WIN
    const bool wanted = m_own && !m_window->isMaximized() && !m_window->isFullScreen();
    if (wanted && m_grips.isEmpty())
    {
        for (const Qt::Edges edges : { Qt::Edges(Qt::LeftEdge), Qt::Edges(Qt::RightEdge), Qt::Edges(Qt::TopEdge), Qt::Edges(Qt::BottomEdge),
                                       Qt::TopEdge | Qt::LeftEdge, Qt::TopEdge | Qt::RightEdge, Qt::BottomEdge | Qt::LeftEdge, Qt::BottomEdge | Qt::RightEdge })
        {
            m_grips.append(new Grip(*this, edges, m_window));
        }
    }
    for (Grip* grip : std::as_const(m_grips))
    {
        grip->setVisible(wanted);
        if (wanted) { grip->place(m_window->size()); }
    }
#endif
}

void WindowFrame::prepare()
{
#ifdef Q_OS_WIN
    const HWND window = reinterpret_cast<HWND>(m_window->internalWinId());
    if (!m_own || !window) { return; }
    // Qt makes a window without a frame a bare one. With these, snapping, the shadow and the animations are there again;
    // what they would draw is taken away in WM_NCCALCSIZE.
    const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    const LONG_PTR wanted = style | WS_THICKFRAME | WS_CAPTION | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU;
    if (style == wanted || m_window->isFullScreen()) { return; }
    SetWindowLongPtrW(window, GWL_STYLE, wanted);
    const MARGINS shadow { 0, 0, 1, 0 };
    DwmExtendFrameIntoClientArea(window, &shadow);
    SetWindowPos(window, nullptr, 0, 0, 0, 0, FrameChanged);
#endif
}

bool WindowFrame::toggleMaximized()
{
#ifdef Q_OS_WIN
    // Before 6.11.2, Qt maximises a window without a frame by moving it, and Windows does not know that it is maximised.
    const HWND window = reinterpret_cast<HWND>(m_window->internalWinId());
    if (!m_own || !IsWindow(window)) { return false; }
    ShowWindow(window, IsZoomed(window) ? SW_RESTORE : SW_MAXIMIZE);
    return true;
#else
    return false;
#endif
}

// ------------------------------------------------------------------------------------- moving, where Qt asks for it

bool WindowFrame::pressed(QMouseEvent* event)
{
    m_pressed = m_own && event->button() == Qt::LeftButton && m_buttons.hit(event->position().toPoint()) == Hit::Handle;
    m_pressedAt = event->position().toPoint();
    if (m_pressed) { m_pressedWhen = event->timestamp(); }
    return m_pressed;
}

bool WindowFrame::moved(QMouseEvent* event)
{
    if (!m_pressed || !(event->buttons() & Qt::LeftButton)) { return false; }
    if ((event->position().toPoint() - m_pressedAt).manhattanLength() < QApplication::startDragDistance()) { return true; }
    m_pressed = false;
    QWindow* handle = m_window->windowHandle();
    if (!handle || !handle->startSystemMove()) { emit unavailable(); }
    return true;
}

bool WindowFrame::doubleClicked(QMouseEvent* event)
{
    // The first of the two may have hit a button that is gone since then, as "Dismiss" is.
    if (event->timestamp() - m_pressedWhen > quint64(QApplication::doubleClickInterval())) { return pressed(event); }
    if (!m_own || event->button() != Qt::LeftButton || m_buttons.hit(event->position().toPoint()) != Hit::Handle) { return false; }
    m_pressed = false;
    m_buttons.toggleMaximized();
    return true;
}

// ------------------------------------------------------------------------------------------------------------ Windows

bool WindowFrame::nativeEvent(void* message, qintptr* result)
{
#ifdef Q_OS_WIN
    const auto* msg = static_cast<const MSG*>(message);
    const HWND window = msg->hwnd;
    if (!m_own || window != reinterpret_cast<HWND>(m_window->internalWinId())) { return false; }
    const double ratio = GetDpiForWindow(window) / 96.0;    // Qt's is still the old one while the scale changes.
    switch (msg->message)
    {
    case WM_NCCALCSIZE:
        if (!msg->wParam) { return false; }
        *result = 0;                                        // All of the window is ours.
        return true;
    case WM_GETMINMAXINFO:
    {
        auto* limits = reinterpret_cast<MINMAXINFO*>(msg->lParam);
        const MONITORINFO monitor = infoOf(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST));
        const RECT area = maximizedArea(monitor);
        limits->ptMaxPosition = { area.left - monitor.rcMonitor.left, area.top - monitor.rcMonitor.top };
        limits->ptMaxSize = { area.right - area.left, area.bottom - area.top };
        limits->ptMinTrackSize = { LONG(std::ceil(m_window->minimumWidth() * ratio)), LONG(std::ceil(m_window->minimumHeight() * ratio)) };
        *result = 0;
        return true;
    }
    case WM_WINDOWPOSCHANGING:
    {
        // The numbers above are for the first screen: for another one Windows changes them, and Qt corrects the result
        // without knowing of hidden taskbars. What counts is decided here.
        auto* place = reinterpret_cast<WINDOWPOS*>(msg->lParam);
        if (!IsZoomed(window) || IsIconic(window) || m_window->isFullScreen() || (place->flags & (SWP_NOSIZE | SWP_NOMOVE))) { return false; }
        const RECT wanted { place->x, place->y, place->x + place->cx, place->y + place->cy };
        const RECT area = maximizedArea(infoOf(MonitorFromRect(&wanted, MONITOR_DEFAULTTONEAREST)));
        place->x = area.left;
        place->y = area.top;
        place->cx = area.right - area.left;
        place->cy = area.bottom - area.top;
        return false;
    }
    case WM_NCACTIVATE:
        *result = DefWindowProcW(window, WM_NCACTIVATE, msg->wParam, -1); // -1: change the shadow, draw no caption.
        return true;
    case WM_NCHITTEST:
    {
        POINT at { GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam) };
        ScreenToClient(window, &at);
        RECT client {};
        GetClientRect(window, &client);
        if (!IsZoomed(window) && !m_window->isFullScreen())
        {
            const int grip = int(std::lround(GripWidth * ratio));
            const int corner = int(std::lround(GripCorner * ratio));
            const bool left = at.x < grip, right = at.x >= client.right - grip, top = at.y < grip, bottom = at.y >= client.bottom - grip;
            const bool nearLeft = at.x < corner, nearRight = at.x >= client.right - corner, nearTop = at.y < corner, nearBottom = at.y >= client.bottom - corner;
            const LRESULT edge = (top && nearLeft) || (left && nearTop) ? HTTOPLEFT : (top && nearRight) || (right && nearTop) ? HTTOPRIGHT
                : (bottom && nearLeft) || (left && nearBottom) ? HTBOTTOMLEFT : (bottom && nearRight) || (right && nearBottom) ? HTBOTTOMRIGHT
                : top ? HTTOP : bottom ? HTBOTTOM : left ? HTLEFT : right ? HTRIGHT : HTNOWHERE;
            if (edge != HTNOWHERE) { *result = edge; return true; }
        }
        const Hit hit = m_buttons.hit(QPoint(int(at.x / ratio), int(at.y / ratio)));
        *result = hit == Hit::Handle ? HTCAPTION : hit == Hit::MaximizeButton ? HTMAXBUTTON : HTCLIENT;
        return true;
    }
    // Windows shows its snap menu over a button it knows, and in return keeps the mouse there to itself.
    case WM_NCMOUSEMOVE:
        m_buttons.paintMaximize(msg->wParam == HTMAXBUTTON, m_maximizeDown);
        if (!m_tracking)
        {
            TRACKMOUSEEVENT track { sizeof(track), TME_LEAVE | TME_NONCLIENT, window, 0 };
            m_tracking = TrackMouseEvent(&track);
        }
        return false;
    case WM_NCMOUSELEAVE:
        m_tracking = m_maximizeDown = false;
        m_buttons.paintMaximize(false, false);
        return false;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (msg->wParam == HTCAPTION)
        {
            // As in doubleClicked(): Windows does not know either that the first click was for a button.
            const bool alone = msg->message == WM_NCLBUTTONDBLCLK && msg->time - DWORD(m_pressedWhen) > GetDoubleClickTime();
            m_pressedWhen = msg->time;
            if (alone) { *result = 0; }
            return alone;
        }
        if (msg->wParam != HTMAXBUTTON) { return false; }
        m_maximizeDown = true;
        m_buttons.paintMaximize(true, true);
        *result = 0;
        return true;
    case WM_NCLBUTTONUP:
    {
        if (msg->wParam != HTMAXBUTTON) { m_maximizeDown = false; return false; }
        const bool pressed = std::exchange(m_maximizeDown, false);
        m_buttons.paintMaximize(true, false);
        if (pressed) { m_buttons.toggleMaximized(); }
        *result = 0;
        return true;
    }
    default: return false;
    }
#else
    Q_UNUSED(message);
    Q_UNUSED(result);
    return false;
#endif
}

} // namespace hub
