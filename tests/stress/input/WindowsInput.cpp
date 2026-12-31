/**
 * @file WindowsInput.cpp
 * @brief SendInput: the events go through the system's own queue, and through WebView2's as well.
 */
#include "input/Input.h"

#include <QHash>

#include <qt_windows.h>
#include <dwmapi.h>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace stress
{

namespace
{

constexpr int MostWindows = 2000;

struct Key
{
    WORD code = 0;
    bool shifted = false;
};

Key keyOf(int qtKey)
{
    static const QHash<int, WORD> known {
        { Qt::Key_Backspace, WORD(VK_BACK) }, { Qt::Key_Tab, WORD(VK_TAB) }, { Qt::Key_Return, WORD(VK_RETURN) }, { Qt::Key_Enter, WORD(VK_RETURN) },
        { Qt::Key_Escape, WORD(VK_ESCAPE) }, { Qt::Key_Home, WORD(VK_HOME) }, { Qt::Key_End, WORD(VK_END) }, { Qt::Key_Left, WORD(VK_LEFT) },
        { Qt::Key_Up, WORD(VK_UP) }, { Qt::Key_Right, WORD(VK_RIGHT) }, { Qt::Key_Down, WORD(VK_DOWN) }, { Qt::Key_PageUp, WORD(VK_PRIOR) },
        { Qt::Key_PageDown, WORD(VK_NEXT) }, { Qt::Key_Insert, WORD(VK_INSERT) }, { Qt::Key_Delete, WORD(VK_DELETE) }, { Qt::Key_Menu, WORD(VK_APPS) },
        { Qt::Key_Shift, WORD(VK_SHIFT) }, { Qt::Key_Control, WORD(VK_CONTROL) }, { Qt::Key_Alt, WORD(VK_MENU) }, { Qt::Key_Meta, WORD(VK_LWIN) } };
    if (qtKey >= Qt::Key_F1 && qtKey <= Qt::Key_F12) { return { WORD(VK_F1 + (qtKey - Qt::Key_F1)), false }; }
    if (const auto found = known.constFind(qtKey); found != known.cend()) { return { *found, false }; }
    if (qtKey < 0x20 || qtKey > 0xff) { return {}; }
    // Qt names the letters by their capitals; a capital that is typed comes with Shift as a key of its own.
    const wchar_t letter = qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z ? wchar_t(qtKey - Qt::Key_A + L'a') : wchar_t(qtKey);
    const SHORT scan = VkKeyScanW(letter);
    if (scan == -1) { return {}; }
    return { WORD(LOBYTE(scan)), (HIBYTE(scan) & 1) != 0 };
}

/** Where it is, if one can see it. */
std::optional<RECT> placeOf(HWND window)
{
    RECT place {};
    DWORD isCloaked = 0;                                    // Open, and yet not on the screen.
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &isCloaked, sizeof(isCloaked));
    const bool isSeen = IsWindowVisible(window) && !IsIconic(window) && isCloaked == 0 && GetWindowRect(window, &place) && !IsRectEmpty(&place);
    return isSeen ? std::optional(place) : std::nullopt;
}

DWORD programOf(HWND window)
{
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    return process;
}

/** A list or a menu of a page belongs to a process of Edge, and to a window of ours. */
bool isOurs(HWND window)
{
    const DWORD own = GetCurrentProcessId();
    return programOf(window) == own || programOf(GetAncestor(window, GA_ROOTOWNER)) == own;
}

QString nameOfProgram(DWORD process)
{
    const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) { return {}; }
    wchar_t path[MAX_PATH] {};
    DWORD length = MAX_PATH;
    const bool isKnown = QueryFullProcessImageNameW(handle, 0, path, &length);
    CloseHandle(handle);
    return isKnown ? QString::fromWCharArray(path, int(length)).section(u'\\', -1) : QString();
}

QString titleOf(HWND window)
{
    wchar_t title[256] {};
    InternalGetWindowText(window, title, 256);              // Does not ask the window, which may be busy.
    return QString::fromWCharArray(title);
}

ScreenWindow described(HWND window)
{
    wchar_t kind[256] {};
    GetClassNameW(window, kind, 256);
    const RECT place = placeOf(window).value_or(RECT {});
    const HWND owner = GetWindow(window, GW_OWNER);
    return { .program = nameOfProgram(programOf(window)), .kind = QString::fromWCharArray(kind), .title = titleOf(window),
        .place = QRect(place.left, place.top, place.right - place.left, place.bottom - place.top), .isOurs = isOurs(window),
        .isInFront = GetForegroundWindow() == window, .isAlwaysOnTop = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0,
        .owner = owner ? titleOf(owner) : QString() };
}

bool isExtended(WORD code) { return (code >= VK_PRIOR && code <= VK_DOWN) || code == VK_INSERT || code == VK_DELETE || code == VK_LWIN || code == VK_APPS; }

class WindowsInput final : public Input
{
public:
    QString name() const override { return u"SendInput"_s; }

    void move(QPoint to) override
    {
        // In 65536ths of the desktop with all its screens. SetCursorPos() would leave no event for a program that asks for raw input.
        const int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        const int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        INPUT input {};
        input.type = INPUT_MOUSE;
        input.mi.dx = LONG((qint64(to.x() - GetSystemMetrics(SM_XVIRTUALSCREEN)) * 65536 + width / 2) / std::max(1, width));
        input.mi.dy = LONG((qint64(to.y() - GetSystemMetrics(SM_YVIRTUALSCREEN)) * 65536 + height / 2) / std::max(1, height));
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        send(input);
    }

    void button(int number, bool down) override
    {
        INPUT input {};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = number == 3 ? (down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP)
            : number == 2              ? (down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP)
                                       : (down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
        send(input);
    }

    void wheel(int notches, bool sideways) override
    {
        INPUT input {};
        input.type = INPUT_MOUSE;
        input.mi.mouseData = DWORD((sideways ? -notches : notches) * WHEEL_DELTA);
        input.mi.dwFlags = sideways ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
        send(input);
    }

    void key(int qtKey, bool down, bool) override
    {
        // A real keyboard repeats a held key itself, SendInput does not. Windows counts the second "down" as a repetition.
        const Key wanted = keyOf(qtKey);
        if (wanted.code == 0) { return; }
        if (qtKey == Qt::Key_Shift) { m_shift = down; }
        const bool lift = wanted.shifted && !m_shift;
        if (lift && down) { press(VK_SHIFT, true); }
        press(wanted.code, down);
        if (lift && !down) { press(VK_SHIFT, false); }
    }

    std::optional<QRegion> above(const QWindow& window) const override
    {
        const HWND own = reinterpret_cast<HWND>(window.winId());
        POINT place {};
        ClientToScreen(own, &place);
        const double scale = window.devicePixelRatio();
        QRegion region;
        for (HWND other = GetWindow(own, GW_HWNDPREV); other; other = GetWindow(other, GW_HWNDPREV))
        {
            const std::optional<RECT> size = placeOf(other);
            if (!size) { continue; }
            region += QRectF((size->left - place.x) / scale, (size->top - place.y) / scale, (size->right - size->left) / scale, (size->bottom - size->top) / scale).toAlignedRect();
        }
        return region;
    }

    std::optional<QPoint> corner(const QWindow& window) const override
    {
        POINT place {};
        return ClientToScreen(reinterpret_cast<HWND>(window.winId()), &place) ? std::optional(QPoint(place.x, place.y)) : std::nullopt;
    }

    std::optional<InnerWindow> inner(const QWindow& window) const override
    {
        const HWND own = reinterpret_cast<HWND>(window.winId());
        const HWND around = GetAncestor(own, GA_PARENT);
        RECT place {};
        if (!around || around == GetDesktopWindow() || !GetWindowRect(own, &place)) { return std::nullopt; }
        MapWindowPoints(nullptr, around, reinterpret_cast<POINT*>(&place), 2);
        return InnerWindow { .place = QRect(place.left, place.top, place.right - place.left, place.bottom - place.top), .around = WId(around),
            .aroundTold = described(around).told(), .isSeen = IsWindowVisible(own) != FALSE };
    }

    QList<ScreenWindow> windows() const override
    {
        QList<ScreenWindow> all;
        // The order can change while one goes along it, so there is an end in any case.
        HWND one = GetTopWindow(nullptr);
        for (int i = 0; one && i < MostWindows; ++i, one = GetWindow(one, GW_HWNDNEXT)) { if (placeOf(one)) { all.append(described(one)); } }
        return all;
    }

    std::optional<ScreenWindow> strangerAt(QPoint point) const override
    {
        const POINT at { point.x(), point.y() };
        const HWND hit = WindowFromPoint(at);
        const HWND window = hit ? GetAncestor(hit, GA_ROOT) : nullptr;
        if (!window || isOurs(window)) { return std::nullopt; }
        // WindowFromPoint() looks through a window that waits for its question. A press does not.
        HWND above = GetWindow(window, GW_HWNDPREV);
        for (int i = 0; above && i < MostWindows; ++i, above = GetWindow(above, GW_HWNDPREV))
        {
            const std::optional<RECT> place = placeOf(above);
            if (place && PtInRect(&*place, at) && !IsWindowEnabled(above) && isOurs(above)) { return std::nullopt; }
        }
        return described(window);
    }

    std::optional<ScreenWindow> strangerInFront() const override
    {
        const HWND window = GetForegroundWindow();
        return window && !isOurs(window) ? std::optional(described(window)) : std::nullopt;
    }

    void fetch(const QWindow& window) const override
    {
        // Windows lets a program change the foreground while ALT is down. See front() in tests/windows/desktop_test.cpp.
        const HWND own = reinterpret_cast<HWND>(window.winId());
        press(VK_MENU, true);
        SetForegroundWindow(own);
        press(VK_MENU, false);
        if (GetForegroundWindow() == own) { return; }
        // Without the keyboard, but at least over all windows that are not on top of everything.
        for (const HWND place : { HWND_TOPMOST, HWND_NOTOPMOST }) { SetWindowPos(own, place, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }
    }

    /** Only of this thread, which is the one of the windows. */
    QString grabbed() const override { return GetCapture() ? u"the pointer"_s : QString(); }

private:
    static void send(INPUT& input) { SendInput(1, &input, sizeof(input)); }

    static void press(WORD code, bool down)
    {
        INPUT input {};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = code;
        input.ki.wScan = WORD(MapVirtualKeyW(code, MAPVK_VK_TO_VSC));
        input.ki.dwFlags = DWORD((down ? 0 : KEYEVENTF_KEYUP) | (isExtended(code) ? KEYEVENTF_EXTENDEDKEY : 0));
        send(input);
    }

    bool m_shift = false;
};

} // namespace

std::unique_ptr<Input> Input::ofSystem(QString*)
{
    return std::make_unique<WindowsInput>();
}

} // namespace stress
