/**
 * @file WindowsDesktop.cpp
 * @brief See WindowsDesktop.h. The messages are those of SHAppBarMessage in Microsoft's documentation.
 */
#include "platform/dock/WindowsDesktop.h"

#include "platform/UserHere.h"

#include <QScreen>

#include <shellapi.h>

#include <algorithm>
#include <cwchar>
#include <utility>

namespace hub
{

namespace
{

constexpr UINT AppBarMessage = WM_APP + 1;
constexpr wchar_t ClassName[] = L"CommsHubDesktop";

UINT taskbarCreatedMessage()
{
    static const UINT message = RegisterWindowMessageW(L"TaskbarCreated");
    return message;
}

APPBARDATA appBar(HWND window)
{
    APPBARDATA bar {};
    bar.cbSize = sizeof bar;
    bar.hWnd = window;
    bar.uCallbackMessage = AppBarMessage;
    return bar;
}

bool isForeign(HWND window)
{
    DWORD process = 0;
    if (!window || window == GetShellWindow() || !GetWindowThreadProcessId(window, &process) || process == GetCurrentProcessId()) { return false; }
    wchar_t name[16] {};
    GetClassNameW(window, name, 16);
    return std::wcscmp(name, L"WorkerW") != 0;              // The desktop itself, after a click on it.
}

bool fills(HWND window, const RECT& monitor)
{
    RECT area {};
    if (!window || !IsWindowVisible(window) || IsIconic(window) || !GetWindowRect(window, &area)) { return false; }
    return area.left <= monitor.left && area.top <= monitor.top && area.right >= monitor.right && area.bottom >= monitor.bottom;
}

bool staysOnTop(HWND window) { return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; }

} // namespace

WindowsDesktop::WindowsDesktop()
{
    WNDCLASSW kind {};
    kind.lpfnWndProc = handle;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.lpszClassName = ClassName;
    RegisterClassW(&kind);                                  // Fails from the second time on, which is as good.
    // A window of its own, because one for messages only gets no broadcasts. Never shown.
    m_window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, ClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, kind.hInstance, nullptr);
    if (!m_window) { return; }
    SetWindowLongPtrW(m_window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    enter();
}

WindowsDesktop::~WindowsDesktop()
{
    if (!m_window) { return; }
    SetWindowLongPtrW(m_window, GWLP_USERDATA, 0);
    APPBARDATA bar = appBar(m_window);
    SHAppBarMessage(ABM_REMOVE, &bar);
    DestroyWindow(m_window);
}

void WindowsDesktop::enter()
{
    APPBARDATA bar = appBar(m_window);
    SHAppBarMessage(ABM_NEW, &bar);                         // Without ABM_SETPOS, so no room is taken from other windows.
}

void WindowsDesktop::report(bool fullScreen)
{
    if (std::exchange(m_isFull, fullScreen) == fullScreen) { return; }
    m_film = nullptr;
    emit changed();
}

LRESULT CALLBACK WindowsDesktop::handle(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    auto* const self = reinterpret_cast<WindowsDesktop*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self && message == AppBarMessage)
    {
        if (wparam == ABN_FULLSCREENAPP) { self->report(lparam != 0); }
        return 0;
    }
    if (self && message == taskbarCreatedMessage())
    {
        // The new taskbar knows neither this bar nor what was in full screen under the old one.
        self->enter();
        self->report(false);
        emit self->taskbarCreated();
        return 0;
    }
    if (self && message == WM_ACTIVATEAPP && !wparam)
    {
        // Every window of the program hears it, hidden or not. Later, because Windows is still handing over.
        QMetaObject::invokeMethod(self, [self] { if (!isUserHere()) { emit self->left(); } }, Qt::QueuedConnection);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

bool WindowsDesktop::isCovered(const QScreen& screen)
{
    const auto* const native = screen.nativeInterface<QNativeInterface::QWindowsScreen>();
    MONITORINFO monitor {};
    monitor.cbSize = sizeof monitor;
    if (!m_isFull || !native || !GetMonitorInfoW(native->handle(), &monitor)) { return false; }
    if (const HWND front = GetForegroundWindow(); isForeign(front) && fills(front, monitor.rcMonitor)) { m_film = front; }
    return fills(m_film, monitor.rcMonitor);
}

bool WindowsDesktop::keepOnTop(HWND window)
{
    return window && !staysOnTop(window) && putOnTop(window);
}

bool WindowsDesktop::putOnTop(HWND window)
{
    return SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

bool WindowsDesktop::isInOrder(const QList<HWND>& lowestFirst)
{
    struct Search
    {
        const QList<HWND>* wanted = nullptr;
        QList<HWND> found;
    };
    Search search { &lowestFirst, {} };
    // All in one go: walking from one to the next need not end while they move.
    EnumWindows([](HWND one, LPARAM to) -> BOOL
    {
        auto& in = *reinterpret_cast<Search*>(to);
        if (in.wanted->contains(one)) { in.found.prepend(one); } // They come from the top.
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found == lowestFirst && std::ranges::all_of(lowestFirst, staysOnTop);
}

} // namespace hub
