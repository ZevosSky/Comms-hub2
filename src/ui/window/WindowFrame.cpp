/**
 * @file WindowFrame.cpp
 * @brief See WindowFrame.h.
 */
#include "ui/window/WindowFrame.h"

#include "core/Geometry.h"

#include <QApplication>
#include <QLoggingCategory>
#include <QMouseEvent>
#include <QWidget>
#include <QWindow>

#include <cmath>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <windowsx.h>
#endif

namespace hub
{

namespace
{

constexpr int GripWidth = 5;                                // Less than the page's inset, so no page lies below one.
constexpr int GripCorner = 14;

#ifdef Q_OS_WIN
Q_LOGGING_CATEGORY(lcFrame, "commshub.frame", QtWarningMsg)

constexpr UINT FrameChanged = SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE;

/** None in tests: their platform only counts its windows, and Windows takes a small number for the window of somebody else. */
HWND handleOf(const QWidget& window)
{
    return QGuiApplication::platformName() == QLatin1String("windows") ? reinterpret_cast<HWND>(window.internalWinId()) : nullptr;
}

MONITORINFO infoOf(HMONITOR monitor)
{
    MONITORINFO info {};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    return info;
}

QRect rectOf(const RECT& r) { return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top); }

/** The part inside the frame, on the screen. */
QRect clientOf(HWND window)
{
    RECT client {};
    GetClientRect(window, &client);
    POINT corner {};
    ClientToScreen(window, &corner);
    return QRect(corner.x, corner.y, client.right, client.bottom);
}

/**
 * Whether the system's title bar is a dark one. Qt says so when it makes a window and when the palette changes, but not of a window
 * without a frame, and not when that one gets the frame later (6.12.1, QWindowsWindow::setDarkBorder and setWindowFlags).
 */
void setTitleBarColour(HWND window, const QPalette& palette)
{
    constexpr DWORD DarkMode = 20;                          // DWMWA_USE_IMMERSIVE_DARK_MODE, which not every header knows.
    const BOOL dark = palette.color(QPalette::WindowText).lightness() > palette.color(QPalette::Window).lightness();
    DwmSetWindowAttribute(window, DarkMode, &dark, sizeof dark);
}

/** Who moves the window and where to, for whoever has to find out on a computer of somebody else. */
void tell(const MSG& msg)
{
    if (!lcFrame().isDebugEnabled()) { return; }
    const char* const state = IsIconic(msg.hwnd) ? "minimised" : IsZoomed(msg.hwnd) ? "maximised" : "normal";
    switch (msg.message)
    {
    case WM_GETMINMAXINFO:
    {
        const auto& limits = *reinterpret_cast<const MINMAXINFO*>(msg.lParam);
        qCDebug(lcFrame) << state << "WM_GETMINMAXINFO: Windows offers for the maximised window"
                         << QRect(limits.ptMaxPosition.x, limits.ptMaxPosition.y, limits.ptMaxSize.x, limits.ptMaxSize.y);
        break;
    }
    case WM_WINDOWPOSCHANGING:
    case WM_WINDOWPOSCHANGED:
    {
        const auto& place = *reinterpret_cast<const WINDOWPOS*>(msg.lParam);
        qCDebug(lcFrame) << state << (msg.message == WM_WINDOWPOSCHANGING ? "WM_WINDOWPOSCHANGING: asked for" : "WM_WINDOWPOSCHANGED: is at")
                         << QRect(place.x, place.y, place.cx, place.cy) << "flags" << Qt::hex << place.flags;
        break;
    }
    case WM_DPICHANGED:
        qCDebug(lcFrame) << state << "WM_DPICHANGED:" << HIWORD(msg.wParam) << "Windows suggests" << rectOf(*reinterpret_cast<const RECT*>(msg.lParam));
        break;
    default: break;
    }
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
#ifdef Q_OS_WIN
    // Qt gives the window a style that does not say "maximised" (6.11.2, WindowCreationData::applyWindowFlags). It would stay as
    // large as it is, over the edges of the screen, and take that for its normal size.
    const HWND window = handleOf(*m_window);
    WINDOWPLACEMENT before {};
    before.length = sizeof before;
    const bool isKept = window && IsWindowVisible(window) && GetWindowPlacement(window, &before) && before.showCmd != SW_SHOWNORMAL;
#endif
    m_own = own;
    // Not QWidget::setWindowFlags(): it would hide the window and make it and every native page in it again. The
    // platforms change the frame of a living window themselves.
    m_window->overrideWindowFlags(m_window->windowFlags().setFlag(Qt::FramelessWindowHint, own));
    if (QWindow* handle = m_window->windowHandle()) { handle->setFlags(m_window->windowFlags()); }
#ifdef Q_OS_WIN
    // Nobody else tells Windows to ask once more how much of the window is ours, and the system's title bar would have no room.
    if (window && !own)
    {
        setTitleBarColour(window, m_window->palette());
        SetWindowPos(window, nullptr, 0, 0, 0, 0, FrameChanged);
    }
#endif
    place();
#ifdef Q_OS_WIN
    if (isKept) { SetWindowPlacement(window, &before); }
#endif
}

void WindowFrame::place()
{
    prepare();
#ifdef Q_OS_WIN
    const HWND window = handleOf(*m_window);
    if (!window || IsIconic(window)) { return; }
    // A maximised window lies over the edges of the screen by the width of the frame that it would have there. All of it is
    // ours, so what is in it has to keep away from the edges.
    QMargins hidden;
    if (m_own && IsZoomed(window) && !m_window->isFullScreen())
    {
        const QRect client = clientOf(window);
        const QRect work = rectOf(infoOf(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST)).rcWork);
        const double ratio = m_window->devicePixelRatioF();
        hidden = geometry::overhang(client, work, ratio, m_window->size());
        qCDebug(lcFrame) << "maximised: ours is" << client << "of the work area" << work << "at" << ratio << "and" << GetDpiForWindow(window) << "dpi, Qt says" << m_window->size()
                         << "kept free:" << hidden;
    }
    m_window->setContentsMargins(hidden);
#else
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
    const HWND window = handleOf(*m_window);
    if (!m_own || !window) { return; }
    // Qt makes a window without a frame a bare one. With these, snapping, the shadow and the animations are there again;
    // what they would draw is taken away in WM_NCCALCSIZE.
    const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    const LONG_PTR wanted = style | WS_THICKFRAME | WS_CAPTION | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU;
    if (style == wanted || m_window->isFullScreen()) { return; }
    SetWindowLongPtrW(window, GWL_STYLE, wanted);
    // As large as the screen and without a caption, it would count as a film when maximised, and a taskbar that hides would
    // not come out over it.
    SetPropW(window, L"NonRudeHWND", reinterpret_cast<HANDLE>(INT_PTR(1)));
    const MARGINS shadow { 0, 0, 1, 0 };
    DwmExtendFrameIntoClientArea(window, &shadow);
    SetWindowPos(window, nullptr, 0, 0, 0, 0, FrameChanged);
#endif
}

bool WindowFrame::toggleMaximized()
{
#ifdef Q_OS_WIN
    // Before 6.11.2, Qt maximises a window without a frame by moving it, and Windows does not know that it is maximised.
    const HWND window = handleOf(*m_window);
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
    const UINT dpi = GetDpiForWindow(window);
    const double ratio = dpi / 96.0;                        // Qt's is still the old one while the scale changes.
    tell(*msg);
    switch (msg->message)
    {
    case WM_NCCALCSIZE:
        if (!msg->wParam) { return false; }
        *result = 0;                                        // All of the window is ours.
        return true;
    case WM_GETMINMAXINFO:
    {
        auto* limits = reinterpret_cast<MINMAXINFO*>(msg->lParam);
        limits->ptMinTrackSize = { LONG(std::ceil(m_window->minimumWidth() * ratio)), LONG(std::ceil(m_window->minimumHeight() * ratio)) };
        *result = 0;
        return true;
    }
    case WM_WINDOWPOSCHANGING:
    {
        // Windows gives every maximised window the work area and its frame around it, and does not let itself be talked out
        // of that. Qt tries, and scales the old size when the scale changes. So Windows' own answer is given to all of them.
        auto* place = reinterpret_cast<WINDOWPOS*>(msg->lParam);
        constexpr UINT Nowhere = SWP_NOSIZE | SWP_NOMOVE;
        if (!IsZoomed(window) || IsIconic(window) || m_window->isFullScreen() || (place->flags & Nowhere) == Nowhere) { return false; }
        RECT wanted {};                                     // On which screen? Some ask only for a place, Qt for one.
        GetWindowRect(window, &wanted);
        if (!(place->flags & SWP_NOMOVE)) { OffsetRect(&wanted, place->x - wanted.left, place->y - wanted.top); }
        if (!(place->flags & SWP_NOSIZE)) { wanted.right = wanted.left + place->cx; wanted.bottom = wanted.top + place->cy; }
        place->flags &= ~Nowhere;
        const int frame = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        RECT area = infoOf(MonitorFromRect(&wanted, MONITOR_DEFAULTTONEAREST)).rcWork;
        InflateRect(&area, frame, frame);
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
