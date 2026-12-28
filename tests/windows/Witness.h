/**
 * @file Witness.h
 * @brief What the desktop test tells about a step that went wrong: which windows moved and in which order, what the program
 *        said itself, and what its main thread is waiting for. Nobody can look at the build machine afterwards.
 */
#pragma once

#include "Report.h"

#include <dwmapi.h>
#include <wct.h>

#include <map>

namespace desk
{

/** The rectangle SetWindowPos wants, which can be larger than what is seen. */
inline RECT placeOf(HWND window)
{
    RECT place {};
    GetWindowRect(window, &place);
    return place;
}

/** What is seen, without the invisible sizing border. */
inline RECT frameOf(HWND window)
{
    RECT frame {};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof frame)) || IsRectEmpty(&frame)) { GetWindowRect(window, &frame); }
    return frame;
}

/** The part that the program draws itself, on the screen. */
inline RECT clientOf(HWND window)
{
    RECT client {};
    GetClientRect(window, &client);
    MapWindowPoints(window, nullptr, reinterpret_cast<POINT*>(&client), 2);
    return client;
}

inline std::string classOf(HWND window)
{
    wchar_t name[128] {};
    GetClassNameW(window, name, 128);
    return narrow(name);
}

inline std::string titleOf(HWND window)
{
    wchar_t title[128] {};
    InternalGetWindowText(window, title, 128);              // Asks no window that may hang.
    return narrow(title);
}

inline std::string nameOfProcess(DWORD id)
{
    wchar_t path[MAX_PATH] {};
    DWORD size = MAX_PATH;
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (process) { QueryFullProcessImageNameW(process, 0, path, &size); CloseHandle(process); }
    const std::wstring all = path;
    return narrow(all.substr(all.find_last_of(L'\\') + 1)) + print("(%lu)", id);
}

inline DWORD processOf(HWND window)
{
    DWORD id = 0;
    if (window) { GetWindowThreadProcessId(window, &id); }
    return id;
}

inline std::string nameOf(HWND window)
{
    if (!window) { return "none"; }
    return print("%p '%s' of class %s in %s", static_cast<void*>(window), titleOf(window).c_str(), classOf(window).c_str(), nameOfProcess(processOf(window)).c_str());
}

/** Everything that decides where a window is and what is seen of it. */
inline std::string measuresOf(HWND window)
{
    WINDOWPLACEMENT placement {};
    placement.length = sizeof placement;
    GetWindowPlacement(window, &placement);
    const UINT dpi = GetDpiForWindow(window);
    return print("window %s, seen %s, client %s, %s, normal %s, style %08lx, extended %08lx, %u dpi, a sizing frame is %d there",
                 print(placeOf(window)).c_str(), print(frameOf(window)).c_str(), print(clientOf(window)).c_str(),
                 IsIconic(window) ? "minimised" : IsZoomed(window) ? "maximised" : "neither maximised nor minimised", print(placement.rcNormalPosition).c_str(),
                 static_cast<unsigned long>(GetWindowLongPtrW(window, GWL_STYLE)), static_cast<unsigned long>(GetWindowLongPtrW(window, GWL_EXSTYLE)), dpi,
                 GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi));
}

// ---------------------------------------------------------------- what the program says

/** The program's error output goes to a file, with the lines that Qt and the program keep to themselves otherwise. */
class Words
{
public:
    explicit Words(std::wstring path) : m_path(std::move(path)) {}

    /** For the program that is started next. */
    static void ask()
    {
        SetEnvironmentVariableW(L"QT_FORCE_STDERR_LOGGING", L"1");
        SetEnvironmentVariableW(L"QT_LOGGING_RULES", L"commshub.*=true;qt.qpa.window=true;qt.qpa.trayicon=true");
        SetEnvironmentVariableW(L"QT_MESSAGE_PATTERN", L"%{time process} %{category} %{message}");
    }
    HANDLE open() const
    {
        SECURITY_ATTRIBUTES inherited { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
        const HANDLE file = CreateFileW(m_path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        return file == INVALID_HANDLE_VALUE ? nullptr : file;
    }
    /** From here on it is a new step. */
    void mark() { m_from = size(); }
    /** Without what Qt says about itself and about every window it makes or paints. */
    std::vector<std::string> sinceMark() const
    {
        static constexpr const char* Noise[] = { "setOpacity", "setCursor", "raise_sys", "GrabEnabled", "setWindowTitle_sys", "setWindowIcon", "WindowCreationData", "style=",
                                                 "exStyle=", "topLevel=", "requested:", "Requested:", "Obtained :", "NonClientDpiScaling", "CreateWindowEx", "CreationContext",
                                                 "createPlatformWindow", "WM_NCCALCSIZE", "refreshFonts", "refreshIconPixmapSizes", "DpiAwareness" };
        auto all = lines(m_from);
        std::erase_if(all, [](const std::string& one) { return std::ranges::any_of(Noise, [&](const char* word) { return one.find(word) != std::string::npos; }); });
        return all;
    }
    bool everSaid(const char* what) const { return has(lines(0), what); }
    bool saidSinceMark(const char* what) const { return has(lines(m_from), what); }

private:
    static bool has(const std::vector<std::string>& all, const char* what)
    {
        return std::ranges::any_of(all, [&](const std::string& one) { return one.find(what) != std::string::npos; });
    }

    static constexpr long long Most = 400 * 1024;

    long long size() const
    {
        WIN32_FILE_ATTRIBUTE_DATA about {};
        if (!GetFileAttributesExW(m_path.c_str(), GetFileExInfoStandard, &about)) { return 0; }
        return (static_cast<long long>(about.nFileSizeHigh) << 32) | about.nFileSizeLow;
    }
    std::vector<std::string> lines(long long from) const
    {
        std::vector<std::string> all;
        const HANDLE file = CreateFileW(m_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) { return all; }
        LARGE_INTEGER length {}, start {};
        GetFileSizeEx(file, &length);
        start.QuadPart = std::max(from, length.QuadPart - Most);
        std::string text(static_cast<size_t>(std::max(0LL, length.QuadPart - start.QuadPart)), '\0');
        DWORD got = 0;
        SetFilePointerEx(file, start, nullptr, FILE_BEGIN);
        if (!ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &got, nullptr)) { got = 0; }
        CloseHandle(file);
        text.resize(got);
        for (size_t at = 0; at < text.size();)
        {
            const size_t end = std::min(text.find('\n', at), text.size());
            std::string one = text.substr(at, end - at);
            while (!one.empty() && one.back() == '\r') { one.pop_back(); }
            if (!one.empty()) { all.push_back(std::move(one)); }
            at = end + 1;
        }
        return all;
    }

    std::wstring m_path;
    long long m_from = 0;
};

// ---------------------------------------------------------------- what the windows do

/**
 * Every move of the program's windows, of the page inside them, and every change of the window in front, as Windows reports it.
 * The reports arrive while the test waits in until(), so a rectangle can be a few milliseconds younger than its line.
 */
class Diary
{
public:
    Diary()
    {
        s_open = this;
        for (const auto& [first, last] : { std::pair<DWORD, DWORD> { EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND }, { EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND },
                                           { EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE }, { EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE } })
        {
            m_hooks.push_back(SetWinEventHook(first, last, nullptr, &Diary::hear, 0, 0, WINEVENT_OUTOFCONTEXT));
        }
    }
    ~Diary()
    {
        for (const HWINEVENTHOOK hook : m_hooks) { if (hook) { UnhookWinEvent(hook); } }
        s_open = nullptr;
    }
    Diary(const Diary&) = delete;
    Diary& operator=(const Diary&) = delete;

    void watch(DWORD process) { m_process = process; }
    void mark() { m_lines.clear(); m_last.clear(); m_start = GetTickCount64(); }
    const std::vector<std::string>& sinceMark() const { return m_lines; }

private:
    static constexpr size_t Most = 400;

    static void CALLBACK hear(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD)
    {
        if (s_open && window && object == OBJID_WINDOW && child == CHILDID_SELF) { s_open->write(event, window); }
    }
    void write(DWORD event, HWND window)
    {
        const HWND top = GetAncestor(window, GA_ROOT);
        if (!m_process || (processOf(top) != m_process && event != EVENT_SYSTEM_FOREGROUND)) { return; }
        const std::string name = classOf(window);
        // Of the windows inside one of ours only the page is of interest.
        if (window != top && !name.starts_with("Chrome_WidgetWin_")) { return; }
        const char* const what = event == EVENT_SYSTEM_FOREGROUND ? "comes in front" : event == EVENT_OBJECT_SHOW ? "is shown" : event == EVENT_OBJECT_HIDE ? "is hidden"
            : event == EVENT_OBJECT_LOCATIONCHANGE                ? "is at" : event == EVENT_SYSTEM_MINIMIZESTART ? "is minimised" : "is no longer minimised";
        const std::string where = print(placeOf(window)) + (IsIconic(window) ? " minimised" : IsZoomed(window) ? " maximised" : "")
            + (window == top ? ", client " + print(clientOf(window)) + print(", %u dpi", GetDpiForWindow(window)) : std::string());
        std::string& last = m_last[window];
        if (event == EVENT_OBJECT_LOCATIONCHANGE && std::exchange(last, where) == where) { return; }
        if (m_lines.size() >= Most) { return; }
        m_lines.push_back(print("+%llu ms %s %p '%s' %s ", GetTickCount64() - m_start, window == top ? "window" : "page", static_cast<void*>(window),
                                window == top ? titleOf(window).c_str() : "", what) + where);
    }

    static inline Diary* s_open = nullptr;
    std::vector<HWINEVENTHOOK> m_hooks;
    std::vector<std::string> m_lines;
    std::map<HWND, std::string> m_last;
    DWORD m_process = 0;
    ULONGLONG m_start = GetTickCount64();
};

// ---------------------------------------------------------------- a program that does not answer

/** Every top window of a process, those that are hidden as well: title, class, size, state. */
inline std::vector<std::string> everyWindowOf(DWORD process)
{
    struct Search { DWORD id; std::vector<std::string> found; } search { process, {} };
    EnumWindows([](HWND window, LPARAM to) -> BOOL
    {
        auto& s = *reinterpret_cast<Search*>(to);
        if (processOf(window) != s.id) { return TRUE; }
        const HWND owner = GetWindow(window, GW_OWNER);
        s.found.push_back(print("%p '%s' of class %s, %s%s%s%s%s%s", static_cast<void*>(window), titleOf(window).c_str(), classOf(window).c_str(), print(placeOf(window)).c_str(),
                                IsWindowVisible(window) ? ", visible" : ", hidden", IsIconic(window) ? ", minimised" : "", IsWindowEnabled(window) ? "" : ", DISABLED by a box in front of it",
                                IsHungAppWindow(window) ? ", HANGS" : "", owner ? print(", belongs to %p", static_cast<void*>(owner)).c_str() : ""));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

/** Whom a thread waits for: another process it has sent a message to, a call of COM, a lock. Without a debugger. */
inline std::string waitOf(DWORD thread)
{
    const HWCT session = OpenThreadWaitChainSession(0, nullptr);
    if (!session) { return "Windows does not say what it waits for"; }
    constexpr DWORD Most = 16;                              // WCT_MAX_NODE_COUNT, which not every SDK has. Nor the flags' name.
    WAITCHAIN_NODE_INFO nodes[Most] {};
    DWORD count = Most;
    BOOL cycle = FALSE;
    std::string chain;
    constexpr DWORD AcrossProcesses = 7;                    // WCTP_GETINFO_ALL_FLAGS.
    if (GetThreadWaitChain(session, 0, AcrossProcesses, thread, &count, nodes, &cycle))
    {
        static constexpr const char* Types[] = { "?", "a lock", "a message to a window", "a mutex", "a port", "a call of COM", "a thread", "a process", "a thread",
                                                 "the activation of a COM object", "something unknown", "a socket", "a file" };
        for (DWORD i = 0; i < std::min(count, Most); ++i)
        {
            const auto& node = nodes[i];
            chain += (chain.empty() ? "" : " -> ");
            chain += Types[std::min<size_t>(static_cast<size_t>(node.ObjectType), std::size(Types) - 1)];
            if (node.ObjectType == WctThreadType)
            {
                chain += print(" of %s, %s for %lu ms", nameOfProcess(node.ThreadObject.ProcessId).c_str(), node.ObjectStatus == WctStatusBlocked ? "blocked" : "not blocked", node.ThreadObject.WaitTime);
            }
        }
        if (cycle) { chain += " and round in a circle"; }
    }
    CloseThreadWaitChainSession(session);
    return chain.empty() ? "Windows does not say what it waits for" : chain;
}

/** Windows, keyboard and main thread of a program that did not do what it was asked. */
inline std::vector<std::string> stateOf(DWORD process)
{
    std::vector<std::string> all;
    all.push_back("in front is " + nameOf(GetForegroundWindow()));
    for (const std::string& one : everyWindowOf(process)) { all.push_back("window " + one); }
    struct Search { DWORD id, thread; HWND window; } search { process, 0, nullptr };
    EnumWindows([](HWND window, LPARAM to) -> BOOL
    {
        auto& s = *reinterpret_cast<Search*>(to);
        DWORD id = 0;
        const DWORD thread = GetWindowThreadProcessId(window, &id);
        // Every process has windows for input methods; Qt's are the main thread's.
        if (id != s.id || !classOf(window).starts_with("Q")) { return TRUE; }
        s.thread = thread;
        s.window = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    if (!search.thread) { all.push_back("its main thread has no window any more"); return all; }
    GUITHREADINFO about {};
    about.cbSize = sizeof about;
    if (GetGUIThreadInfo(search.thread, &about))
    {
        all.push_back("active is " + nameOf(about.hwndActive));
        all.push_back("the keyboard is in " + nameOf(about.hwndFocus));
        if (about.hwndCapture) { all.push_back("the mouse belongs to " + nameOf(about.hwndCapture)); }
        if (about.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE)) { all.push_back("it is in a menu of Windows"); }
        if (about.flags & GUI_INMOVESIZE) { all.push_back("it is moving or sizing a window"); }
    }
    DWORD_PTR ignored = 0;
    const ULONGLONG start = GetTickCount64();
    const bool answers = SendMessageTimeoutW(search.window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 3000, &ignored) != 0;
    all.push_back(answers ? print("the main thread answers after %llu ms", GetTickCount64() - start) : "THE MAIN THREAD DOES NOT ANSWER");
    all.push_back("it waits for: " + waitOf(search.thread));
    return all;
}

} // namespace desk
