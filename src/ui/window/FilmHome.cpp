/**
 * @file FilmHome.cpp
 * @brief See FilmHome.h.
 */
#include "ui/window/FilmHome.h"

#include "platform/ScreenWatch.h"

#include <QEvent>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QScreen>
#include <QWidget>
#include <QWindow>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shobjidl.h>

#include <optional>
#endif

namespace hub
{

namespace
{

constexpr int RestMs = 400;

#ifdef Q_OS_WIN
Q_LOGGING_CATEGORY(lcFilm, "commshub.film", QtWarningMsg)
#endif

/** Offscreen, in tests, there is no window manager either. */
bool isLeftAlone()
{
    const QString platform = QGuiApplication::platformName();
    return platform == QLatin1String("windows") || platform == QLatin1String("offscreen");
}

#ifdef Q_OS_WIN

std::optional<RECT> areaOf(HMONITOR monitor)
{
    MONITORINFO info {};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(monitor, &info)) { return {}; }
    return info.rcMonitor;
}

/** In real pixels: at 175 %, a screen of 1280 is one pixel wider than the same width in Qt's units, and the taskbar comes out. */
void fillMonitor(QWidget& film, HMONITOR monitor)
{
    const HWND window = reinterpret_cast<HWND>(film.internalWinId());
    const std::optional<RECT> area = areaOf(monitor);
    if (!area) { return; }
    SetWindowPos(window, nullptr, area->left, area->top, area->right - area->left, area->bottom - area->top,
                 SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
    // Otherwise Explorer goes by the size, and may have found the window too small for a moment. Chromium does the same.
    ITaskbarList2* taskbar = nullptr;
    if (FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar)))) { return; }
    if (SUCCEEDED(taskbar->HrInit())) { taskbar->MarkFullscreenWindow(window, TRUE); }
    taskbar->Release();
}

#endif

void fillScreen(QWidget& film, const QScreen& screen)
{
#ifdef Q_OS_WIN
    // There is none in tests.
    if (const auto* const native = screen.nativeInterface<QNativeInterface::QWindowsScreen>()) { fillMonitor(film, native->handle()); return; }
#endif
    if (film.windowHandle()->geometry() != screen.geometry()) { film.windowHandle()->setGeometry(screen.geometry()); }
}

} // namespace

FilmHome::FilmHome(QWidget& film, ScreenWatch& screens) : QObject(&film), m_film(film), m_screens(&screens)
{
    if (!isLeftAlone()) { return; }
    if (const QScreen* const screen = film.screen()) { m_screen = ScreenWatch::idOf(*screen); }
    m_rest.setSingleShot(true);
    m_rest.setInterval(RestMs);
    connect(&m_rest, &QTimer::timeout, this, &FilmHome::rest);
    connect(&screens, &ScreenWatch::changed, this, &FilmHome::fill);
    connect(&screens, &ScreenWatch::settled, this, &FilmHome::fill); // Windows may have moved it once more since then.
    film.installEventFilter(this);
#ifdef Q_OS_WIN
    qApp->installNativeEventFilter(this);
#endif
    QMetaObject::invokeMethod(this, &FilmHome::fill, Qt::QueuedConnection); // It is only about to be shown.
}

FilmHome::~FilmHome()
{
#ifdef Q_OS_WIN
    if (qApp) { qApp->removeNativeEventFilter(this); }
#endif
}

bool FilmHome::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type())
    {
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::WindowStateChange: m_rest.start(); break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

/** Whoever moves it, and for whatever reason: on each screen a film is as large as that screen, from the first moment on. */
bool FilmHome::nativeEventFilter([[maybe_unused]] const QByteArray& type, [[maybe_unused]] void* message, qintptr*)
{
#ifdef Q_OS_WIN
    const auto* const msg = static_cast<const MSG*>(message);
    if (msg->message != WM_WINDOWPOSCHANGING || msg->hwnd != reinterpret_cast<HWND>(m_film.internalWinId()) || IsIconic(msg->hwnd)) { return false; }
    auto* const place = reinterpret_cast<WINDOWPOS*>(msg->lParam);
    constexpr UINT Stays = SWP_NOMOVE | SWP_NOSIZE;
    if ((place->flags & Stays) == Stays) { return false; }
    RECT wanted {};
    GetWindowRect(msg->hwnd, &wanted);
    if (!(place->flags & SWP_NOSIZE)) { wanted.right = wanted.left + place->cx; wanted.bottom = wanted.top + place->cy; }
    if (!(place->flags & SWP_NOMOVE)) { OffsetRect(&wanted, place->x - wanted.left, place->y - wanted.top); }
    // Null: on its way to where Windows keeps what is minimised, beside all screens.
    if (const std::optional<RECT> area = areaOf(MonitorFromRect(&wanted, MONITOR_DEFAULTTONULL)))
    {
        qCDebug(lcFilm, "asked to %ld,%ld %ldx%ld, stays at %ld,%ld %ldx%ld", wanted.left, wanted.top, wanted.right - wanted.left, wanted.bottom - wanted.top,
                area->left, area->top, area->right - area->left, area->bottom - area->top);
        place->x = area->left;
        place->y = area->top;
        place->cx = area->right - area->left;
        place->cy = area->bottom - area->top;
        place->flags &= ~Stays;
    }
#endif
    return false;
}

void FilmHome::rest()
{
    if (!m_screens || !m_screens->isSettled()) { return; }  // fill() comes then.
    // Both screens are there, so it was the user who has moved it.
    const QScreen* const now = m_film.screen();
    const bool isMoved = now && ScreenWatch::find(m_screen) && ScreenWatch::find(m_screen) != now;
    if (isMoved) { m_screen = ScreenWatch::idOf(*now); }
    if (isMoved || m_due) { fill(); }
}

void FilmHome::fill()
{
    m_due = !m_film.isVisible() || m_film.isMinimized();
    if (m_due || !m_film.windowHandle()) { return; }
    const QScreen* const home = ScreenWatch::find(m_screen);
    if (const QScreen* const screen = home ? home : m_film.screen(); screen && !screen->geometry().isEmpty()) { fillScreen(m_film, *screen); }
}

} // namespace hub
