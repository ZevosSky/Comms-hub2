/**
 * @file WebView2Host.cpp
 * @brief Native host window: Win32 facts in, signals out.
 */
#include "engine/webview2/WebView2Host.h"

#include <QApplication>
#include <QCloseEvent>
#include <QFocusEvent>
#include <QPlatformSurfaceEvent>
#include <QWindow>

namespace hub::webview2
{

constexpr int RestMs = 1000; ///< So long our window has to be left alone after somebody else has moved it.

Host::Host(Kind kind) : NativePage(nullptr), m_kind(kind)
{
    // A window of its own, without turning the whole widget tree above it into native windows.
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    if (kind == Kind::FullScreen)
    {
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
        setAttribute(Qt::WA_QuitOnClose, false);
    }
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) { onFocusChanged(now); });
    m_rest.setSingleShot(true);
    connect(&m_rest, &QTimer::timeout, this, &Host::lookAgain);
}

Host::~Host()
{
    // Still our own type here, and the handle is still valid: ~QWidget destroys it, and any child window, next.
    emit nativeWindowClosing();
}

HWND Host::nativeWindow() const
{
    const QWindow* const window = windowHandle();
    return window && window->handle() ? reinterpret_cast<HWND>(window->winId()) : nullptr;
}

QRect Host::physicalBounds() const
{
    RECT client {};
    const HWND window = nativeWindow();
    if (!window || !GetClientRect(window, &client)) { return {}; }
    return { 0, 0, static_cast<int>(client.right), static_cast<int>(client.bottom) };
}

bool Host::holdsKeyboard() const
{
    const HWND window = nativeWindow();
    const HWND focus = GetFocus();
    return window && focus && (focus == window || IsChild(window, focus));
}

void Host::leaveBy(bool forward)
{
    // Qt's focus alone is not enough: until Windows moves the keyboard to our window, typing still goes to the page.
    if (QWindow* const top = window()->windowHandle()) { top->requestActivate(); }
    // With nothing else to go to, the keyboard returns to the other end of the page.
    if (!focusNextPrevChild(forward) || hasFocus()) { emit keyboardEntered(forward ? Qt::TabFocusReason : Qt::BacktabFocusReason); }
}

bool Host::event(QEvent* event)
{
    switch (event->type())
    {
    case QEvent::WinIdChange:
        // Also sent with no window while Qt moves the widget to another parent; the handle itself survives that.
        if (nativeWindow())
        {
            watchWindows();
            emit nativeWindowChanged();
        }
        break;
    case QEvent::ParentChange:
        watchWindows();
        emit positionChanged();
        break;
    case QEvent::DevicePixelRatioChange:
        followParents();                                    // The same size in Qt's measure is another one in pixels.
        emit boundsChanged();
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

bool Host::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_watchedWindow && event->type() == QEvent::PlatformSurface)
    {
        const auto* const surface = static_cast<QPlatformSurfaceEvent*>(event);
        if (surface->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
        {
            emit nativeWindowClosing();
        }
        else { emit nativeWindowChanged(); }
    }
    else if (watched == m_watchedWindow && (event->type() == QEvent::Move || event->type() == QEvent::Resize) && !isWindow())
    {
        keepPlace();
        return true;                                        // Qt would give the widget the place that the window has now.
    }
    else if (watched == m_watchedTopLevel && event->type() == QEvent::Move) { emit positionChanged(); }
    else if (event->type() == QEvent::Move && watched->isWidgetType() && static_cast<QWidget*>(watched)->isAncestorOf(this)) { followParents(); }
    return QWidget::eventFilter(watched, event);
}

bool Host::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
    // Size and position straight from Windows: no rounding between logical and real pixels on fractional scales, and
    // moves caused by a parent widget (a splitter, a sidebar) are seen too.
    switch (static_cast<const MSG*>(message)->message)
    {
    case WM_SIZE:
        emit boundsChanged();
        break;
    case WM_MOVE:
        emit positionChanged();
        break;
    case WM_DPICHANGED_AFTERPARENT:
        // Qt would multiply the pixels that this window has now by the change of scale. That adds its rounding to the one from
        // before, 1252 where 1251 is right, and is wrong altogether when our parents have placed us for the new scale already.
        QMetaObject::invokeMethod(this, &Host::followParents, Qt::QueuedConnection);
        *result = 0;
        return true;
    default:
        break;
    }
    return QWidget::nativeEvent(eventType, message, result);
}

void Host::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    watchWindows();
    followParents();                                        // They may have moved while we were hidden.
    setShown(true);
}

void Host::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    // Also sent, spontaneously, when the window is minimised.
    setShown(false);
}

void Host::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    emit keyboardEntered(event->reason());
}

void Host::onFocusChanged(const QWidget* now)
{
    // Qt has no focus widget while the page has the keyboard, so there may be no focus-out event to rely on. When
    // another widget of this window takes Qt's focus (the find bar), Windows must be told to stop typing into the page.
    if (now && now != this && now->window() == window() && holdsKeyboard()) { giveKeyboardBack(); }
}

void Host::giveKeyboardBack()
{
    if (QWindow* const top = window()->windowHandle()) { top->requestActivate(); }
}

void Host::closeEvent(QCloseEvent* event)
{
    // The view decides: closing a full-screen page only leaves full screen, and the embedded one is not a window.
    event->ignore();
    if (m_kind == Kind::FullScreen) { emit closeRequested(); }
}

void Host::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() != QEvent::EnabledChange) { return; }
    // Clicks go to the page without Qt. Windows passes by a child that it knows as disabled, and gives them to what lies below. The
    // keyboard it leaves where it is.
    if (const HWND window = nativeWindow()) { EnableWindow(window, isEnabled()); }
    if (!isEnabled() && holdsKeyboard()) { giveKeyboardBack(); }
    emit enabledChanged();
}

void Host::watchWindows()
{
    if (QWindow* const own = windowHandle(); own && own != m_watchedWindow)
    {
        if (m_watchedWindow) { m_watchedWindow->removeEventFilter(this); }
        own->installEventFilter(this);
        m_watchedWindow = own;
    }
    QWidget* const top = window();
    if (top != m_watchedTopLevel)
    {
        if (m_watchedTopLevel) { m_watchedTopLevel->removeEventFilter(this); }
        m_watchedTopLevel = top == this ? nullptr : top;
        if (m_watchedTopLevel) { m_watchedTopLevel->installEventFilter(this); }
    }
    // Installing it twice does no harm, and one that is no longer above us is ignored.
    for (QWidget* above = parentWidget(); above && !above->isWindow(); above = above->parentWidget()) { above->installEventFilter(this); }
}

void Host::followParents()
{
    // Qt moves a native window with its own widget, but not when a widget above it, which has no window, moves
    // without a change of size (seen with Qt 6.11.2 and 6.12.1), nor when only the scale changes. The page would stay as it was.
    if (const std::optional<QRect> place = missedPlace()) { windowHandle()->setGeometry(*place); }
}

std::optional<QRect> Host::missedPlace() const
{
    const QWindow* const own = windowHandle();
    const QWidget* const owner = nativeParentWidget();
    if (!own || !owner || isWindow() || !isVisible()) { return std::nullopt; } // A hidden one goes there when it is shown.
    const QRect place(mapTo(owner, QPoint()), size());
    return own->geometry() == place ? std::nullopt : std::optional(place);
}

/**
 * Our window has been given another place, and Qt has just read about it. The place of a page is what the widgets around it say, never
 * the other way round. While it is hidden Qt tells its window nothing, so an old place comes back from there: that of a dock which had
 * no size yet, when an app that still opens is taken along to it. The page then stood in the corner of the dock for good.
 */
void Host::keepPlace()
{
    if (!missedPlace()) { return; }
    // Put back once, and then not before it was left alone for a while: two that both want the last word never end, for all to see.
    const bool isNew = !m_rest.isActive();
    m_rest.start(RestMs);
    if (isNew) { followParents(); }
}

/** Not everybody who moves it twice insists, so it gets its place once more. Whoever takes it away even then may keep it. */
void Host::lookAgain()
{
    m_hasLooked = !m_hasLooked && missedPlace();
    if (!m_hasLooked) { return; }
    m_rest.start(RestMs);
    followParents();
}

void Host::setShown(bool shown)
{
    if (m_shown == shown) { return; }
    m_shown = shown;
    emit shownChanged(shown);
}

} // namespace hub::webview2
