/**
 * @file desktop_test.cpp
 * @brief Drives the packed program on a real Windows desktop: resolutions, scales, snap, tray, Explorer, other windows on top, "Leave this page?".
 *
 *     desktop-test <comms-hub.exe> <folder for pictures and report> --yes [--screen 1920x1080] [--only <part>,<part>]
 *     desktop-test <comms-hub.exe> <folder for pictures and report> --yes --displays      (only what needs two monitors)
 *
 * --screen is the mode the whole run starts from and returns to in between; build machines start with 1024x768.
 * --displays switches monitors off and on and writes their places down in Windows. It refuses to run anywhere but on a build
 * machine. How the monitors stood is put back at the end, as is everything else, also after a time limit or Ctrl+C.
 *
 * The program under test is started as a user starts it, with a profile folder of its own, and is only looked at from the
 * outside. Its pages come from a small server in here: they draw a border of one real pixel and report their size, so a page
 * that does not fill its frame shows in the picture and in the numbers. After every step the same things are checked
 * for every window (see Test::look). It changes the screen's mode and restarts Explorer, so it asks for --yes and is meant for
 * a build machine. Its pictures show the whole desktop, whatever else is open there. Everything it starts lives in one job
 * object and ends with it.
 */
#define _CRT_SECURE_NO_WARNINGS // For fopen.
#include <algorithm>

#include <winsock2.h>
#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <objidl.h>
#include <oleauto.h>
#include <psapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uiautomation.h>
using std::max; // gdiplus.h wants them, and NOMINMAX took them away.
using std::min;
#include <gdiplus.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

constexpr int RunSeconds = 20 * 60;     ///< Everything is ended and put back after this, whatever hangs.
constexpr int StepMs = 10000;           ///< The longest wait for one thing to happen.
constexpr int CalmMs = 500;             ///< Nothing has moved for this long: the step is over.
constexpr int ScreenCalmMs = 2000;      ///< The same after a change of the screens: the program waits 1.5 s before windows go home.
constexpr int Rounds = 10;              ///< Of the same change, for the search for leaks.
constexpr UINT TrayMessage = WM_APP + 101; ///< Qt's own (qwindowssystemtrayicon.cpp in 6.10.1 and 6.11.2).
constexpr COLORREF Border = RGB(255, 0, 255);

std::wstring wide(const std::string& text)
{
    std::wstring out(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()));
    return out;
}

std::string narrow(const std::wstring& text)
{
    std::string out(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}

std::string print(const char* format, ...)
{
    char text[1500];
    va_list values;
    va_start(values, format);
    vsnprintf(text, sizeof text, format, values);
    va_end(values);
    return text;
}

std::string print(const RECT& r) { return print("%ld,%ld %ldx%ld", r.left, r.top, r.right - r.left, r.bottom - r.top); }
bool same(const RECT& a, const RECT& b, long slack = 0)
{
    return std::abs(a.left - b.left) <= slack && std::abs(a.top - b.top) <= slack && std::abs(a.right - b.right) <= slack && std::abs(a.bottom - b.bottom) <= slack;
}
long widthOf(const RECT& r) { return r.right - r.left; }
long heightOf(const RECT& r) { return r.bottom - r.top; }

/** Waits for a condition while this thread's own windows stay alive. */
bool until(const std::function<bool()>& done, int limit = StepMs)
{
    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(limit);
    for (;;)
    {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
        if (done()) { return true; }
        if (GetTickCount64() >= end) { return false; }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 40, QS_ALLINPUT);
    }
}
void pause(int ms) { until([] { return false; }, ms); }

// ---------------------------------------------------------------- the report

class Report
{
public:
    explicit Report(std::wstring folder) : m_folder(std::move(folder))
    {
        m_file = _wfopen((m_folder + L"\\report.txt").c_str(), L"wb");
        m_counts = _wfopen((m_folder + L"\\counts.csv").c_str(), L"wb");
        if (m_counts) { fputs("step,gdi,user,handles,private_kb,processes,all_private_kb\n", m_counts); }
    }
    void pass(const std::string& what) { line("PASS", what); ++m_passed; }
    void fail(const std::string& what) { line("FAIL", what); ++m_failed; }
    void skip(const std::string& what) { line("SKIP", what); ++m_skipped; }
    void note(const std::string& what) { line("NOTE", what); }
    /** A question about Windows that nobody can answer elsewhere, and what the answer means. */
    void decides(const std::string& what) { line("SAYS", what); }
    bool check(bool good, const std::string& what, const std::string& detail = {})
    {
        if (good) { pass(what); } else { fail(detail.empty() ? what : what + ": " + detail); }
        return good;
    }
    void counts(const std::string& row) { if (m_counts) { fputs((row + "\n").c_str(), m_counts); fflush(m_counts); } }
    int end()
    {
        line("----", print("%d passed, %d failed, %d skipped", m_passed.load(), m_failed.load(), m_skipped.load()));
        return m_failed ? 1 : 0;
    }
    const std::wstring& folder() const { return m_folder; }

private:
    void line(const char* kind, const std::string& what)
    {
        const std::lock_guard lock(m_mutex);
        const std::string text = print("%6.1f  %s  ", static_cast<double>(GetTickCount64() - m_start) / 1000.0, kind) + what + "\n";
        fputs(text.c_str(), stdout);
        fflush(stdout);
        if (m_file) { fputs(text.c_str(), m_file); fflush(m_file); }
    }
    std::wstring m_folder;
    std::mutex m_mutex;
    FILE* m_file = nullptr;
    FILE* m_counts = nullptr;
    ULONGLONG m_start = GetTickCount64();
    std::atomic<int> m_passed = 0, m_failed = 0, m_skipped = 0;
};

// ---------------------------------------------------------------- the pages' server

struct Said
{
    int width = 0, height = 0;    ///< The page's size in real pixels.
    double ratio = 0;
    bool visible = false, focus = false;
    ULONGLONG when = 0;
    double born = 0;              ///< Another number for every page that is loaded.
    bool holds = false;           ///< It objects to being left, as with a form that is half filled in.
    bool clicked = false;         ///< Somebody clicked in it, or typed. Without that Edge lets it go however it objects.
};

/** One request per connection, only on this computer. */
class Pages
{
public:
    Pages()
    {
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
        m_listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(m_listener, reinterpret_cast<sockaddr*>(&address), sizeof address);
        listen(m_listener, SOMAXCONN);
        int size = sizeof address;
        getsockname(m_listener, reinterpret_cast<sockaddr*>(&address), &size);
        m_port = ntohs(address.sin_port);
        m_thread = std::thread([this] { serve(); });
    }
    ~Pages()
    {
        closesocket(m_listener);
        m_thread.join();
        WSACleanup();
    }
    Pages(const Pages&) = delete;
    Pages& operator=(const Pages&) = delete;

    int port() const { return m_port; }
    Said last(const std::string& page) { const std::lock_guard lock(m_mutex); return m_said[page]; }
    void order(const std::string& page, const std::string& what) { const std::lock_guard lock(m_mutex); m_orders[page] = what; }

private:
    static constexpr char Html[] = R"html(<!doctype html><meta charset="utf-8"><title>Page</title>
<style>html,body{margin:0;height:100%;overflow:hidden;background:#fff}canvas{position:fixed;inset:0;width:100vw;height:100vh;display:block}</style>
<canvas></canvas>
<script>
"use strict";
const name = new URLSearchParams(location.search).get("n"), canvas = document.querySelector("canvas"), pen = canvas.getContext("2d", { alpha: false });
document.title = "Page " + name;
let width = 0, height = 0;
new ResizeObserver(seen => {
  const box = seen[0].devicePixelContentBoxSize[0];
  canvas.width = width = box.inlineSize;
  canvas.height = height = box.blockSize;
  pen.fillStyle = "#ff00ff"; pen.fillRect(0, 0, width, height);
  pen.fillStyle = "#204060"; pen.fillRect(1, 1, width - 2, height - 2);
  pen.fillStyle = "#ffffff"; pen.font = 16 * devicePixelRatio + "px sans-serif"; pen.textAlign = "center";
  pen.fillText(document.title + "  " + width + " x " + height, width / 2, height / 2);
}).observe(canvas, { box: "device-pixel-content-box" });
let holds = false;
addEventListener("beforeunload", event => { if (holds) { event.preventDefault(); } });
addEventListener("click", () => { if (!holds && !document.fullscreenElement) { document.documentElement.requestFullscreen(); } });
const tick = async () => {
  try {
    const answer = await fetch("/say?" + new URLSearchParams({ n: name, w: width, h: height, ratio: devicePixelRatio,
      visible: document.visibilityState === "visible" ? 1 : 0, focus: document.hasFocus() ? 1 : 0, born: performance.timeOrigin,
      holds: holds ? 1 : 0, clicked: navigator.userActivation.hasBeenActive ? 1 : 0 }), { cache: "no-store" });
    const order = await answer.text();
    if (order === "popup") { window.open("/page?n=popup", "_blank", "width=500,height=400"); }
    if (order === "hold") { holds = true; }
    if (order === "let go") { holds = false; }
    if (order === "leave") { location.reload(); }
  } catch { }
  setTimeout(tick, 200);
};
tick();
</script>)html";

    static std::string value(const std::string& query, const std::string& key)
    {
        const size_t at = query.find(key + "=");
        if (at == std::string::npos) { return {}; }
        const size_t from = at + key.size() + 1;
        return query.substr(from, query.find_first_of("& ", from) - from);
    }

    void serve()
    {
        for (;;)
        {
            const SOCKET client = accept(m_listener, nullptr, nullptr);
            if (client == INVALID_SOCKET) { return; }
            DWORD limit = 2000;
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&limit), sizeof limit);
            std::string request;
            char part[4096];
            while (request.size() < 16384 && request.find("\r\n\r\n") == std::string::npos)
            {
                const int size = recv(client, part, sizeof part, 0);
                if (size <= 0) { break; }
                request.append(part, static_cast<size_t>(size));
            }
            const std::string target = request.substr(0, request.find("\r\n"));
            std::string body;
            if (target.starts_with("GET /page?")) { body = Html; }
            else if (target.starts_with("GET /say?")) { body = hear(target.substr(9)); }
            const std::string answer = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: "
                + std::to_string(body.size()) + "\r\n\r\n" + body;
            send(client, answer.data(), static_cast<int>(answer.size()), 0);
            shutdown(client, SD_SEND);
            while (recv(client, part, sizeof part, 0) > 0) { }
            closesocket(client);
        }
    }

    std::string hear(const std::string& query)
    {
        const std::string name = value(query, "n");
        const std::lock_guard lock(m_mutex);
        m_said[name] = { std::atoi(value(query, "w").c_str()), std::atoi(value(query, "h").c_str()), std::atof(value(query, "ratio").c_str()),
                         value(query, "visible") == "1", value(query, "focus") == "1", GetTickCount64(),
                         std::atof(value(query, "born").c_str()), value(query, "holds") == "1", value(query, "clicked") == "1" };
        return std::exchange(m_orders[name], {});
    }

    SOCKET m_listener = INVALID_SOCKET;
    int m_port = 0;
    std::mutex m_mutex;
    std::map<std::string, Said> m_said;
    std::map<std::string, std::string> m_orders;
    std::thread m_thread;
};

// ---------------------------------------------------------------- the screen

struct Picture
{
    RECT area {};
    std::vector<uint32_t> pixels; ///< 0x00RRGGBB
    std::optional<COLORREF> at(long x, long y) const
    {
        if (x < area.left || y < area.top || x >= area.right || y >= area.bottom) { return {}; }
        const uint32_t p = pixels[static_cast<size_t>(y - area.top) * static_cast<size_t>(widthOf(area)) + static_cast<size_t>(x - area.left)];
        return RGB((p >> 16) & 255, (p >> 8) & 255, p & 255);
    }
};

bool isBorder(COLORREF c)
{
    return std::abs(GetRValue(c) - GetRValue(Border)) < 24 && GetGValue(c) < 48 && std::abs(GetBValue(c) - GetBValue(Border)) < 24;
}

/** The whole desktop, all monitors. */
Picture photograph()
{
    Picture picture;
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int width = GetSystemMetrics(SM_CXVIRTUALSCREEN), height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    picture.area = { left, top, left + width, top + height };
    picture.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    const HDC screen = GetDC(nullptr);
    const HDC memory = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    const HGDIOBJ before = SelectObject(memory, bitmap);
    BitBlt(memory, 0, 0, width, height, screen, left, top, SRCCOPY | CAPTUREBLT);
    SelectObject(memory, before);
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
    GetDIBits(memory, bitmap, 0, static_cast<UINT>(height), picture.pixels.data(), &info, DIB_RGB_COLORS);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return picture;
}

void save(const Picture& picture, const std::wstring& path)
{
    static const CLSID Png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    const long width = widthOf(picture.area);
    Gdiplus::Bitmap image(width, heightOf(picture.area), width * 4, PixelFormat32bppRGB, reinterpret_cast<BYTE*>(const_cast<uint32_t*>(picture.pixels.data())));
    image.Save(path.c_str(), &Png, nullptr);
}

struct Mode
{
    DWORD width = 0, height = 0;
    bool operator<(const Mode& o) const { return std::pair(width * height, width) < std::pair(o.width * o.height, o.width); }
    bool operator==(const Mode&) const = default;
};
std::string print(const Mode& m) { return print("%lux%lu", m.width, m.height); }

Mode currentMode()
{
    DEVMODEW mode {};
    mode.dmSize = sizeof mode;
    EnumDisplaySettingsExW(nullptr, ENUM_CURRENT_SETTINGS, &mode, 0);
    return { mode.dmPelsWidth, mode.dmPelsHeight };
}

std::set<Mode> offeredModes()
{
    std::set<Mode> modes;
    DEVMODEW mode {};
    mode.dmSize = sizeof mode;
    for (DWORD i = 0; EnumDisplaySettingsExW(nullptr, i, &mode, 0); ++i)
    {
        if (mode.dmBitsPerPel == 32 && mode.dmPelsWidth >= 640 && mode.dmPelsHeight >= 480) { modes.insert({ mode.dmPelsWidth, mode.dmPelsHeight }); }
    }
    return modes;
}

/**
 * Everything that changes the screens goes through here. Ctrl+C and the time limit put the screens back in a thread of their
 * own, and after that the test, which does not know it yet, may not change them again.
 */
class ScreenLock
{
public:
    ScreenLock() : m_lock(s_mutex) {}
    static bool over() { return s_over; }
    static void end() { s_over = true; }

private:
    static inline std::recursive_mutex s_mutex;
    static inline bool s_over = false;
    std::lock_guard<std::recursive_mutex> m_lock;
};

/** flags 0 is what Settings does, CDS_FULLSCREEN what a game does. Neither is written to the registry. */
LONG changeMode(const Mode& to, DWORD flags)
{
    const ScreenLock lock;
    if (ScreenLock::over()) { return DISP_CHANGE_FAILED; }
    DEVMODEW mode {};
    mode.dmSize = sizeof mode;
    mode.dmPelsWidth = to.width;
    mode.dmPelsHeight = to.height;
    mode.dmBitsPerPel = 32;
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    return ChangeDisplaySettingsExW(nullptr, &mode, nullptr, flags, nullptr);
}

std::optional<Mode> homeMode; ///< From --screen. Without it home is what Windows has saved, which is never changed here.

void restoreMode()
{
    if (homeMode && changeMode(*homeMode, 0) == DISP_CHANGE_SUCCESSFUL) { return; }
    ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
}

std::optional<int> homeScale;                              ///< Before the first change. Not set: nothing was changed.

std::vector<MONITORINFO> monitors()
{
    std::vector<MONITORINFO> all;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM to) -> BOOL
    {
        MONITORINFO info {};
        info.cbSize = sizeof info;
        GetMonitorInfoW(monitor, &info);
        reinterpret_cast<std::vector<MONITORINFO>*>(to)->push_back(info);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&all));
    return all;
}

MONITORINFO monitorOf(const RECT& r)
{
    MONITORINFO info {};
    info.cbSize = sizeof info;
    GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &info);
    return info;
}
MONITORINFO primary() { return monitorOf({ 0, 0, 1, 1 }); }

std::atomic<bool> taskbarIsHidden = false;                 ///< By this test.
/** The setting "Automatically hide the taskbar". */
void hideTaskbar(bool hide)
{
    APPBARDATA bar {};
    bar.cbSize = sizeof bar;
    bar.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    bar.lParam = hide ? ABS_AUTOHIDE : ABS_ALWAYSONTOP;
    SHAppBarMessage(ABM_SETSTATE, &bar);
    taskbarIsHidden = hide;
}

/** Asks the taskbar to look again whether a window is a film. */
void isNoFilm(HWND window)
{
    ITaskbarList2* list = nullptr;
    if (FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&list)))) { return; }
    if (SUCCEEDED(list->HrInit())) { list->MarkFullscreenWindow(window, FALSE); }
    list->Release();
}

/**
 * The scale as the Settings page sets it: at once, without signing out. Windows has no documented call for this. The two
 * packets below are what Settings itself sends, found by others (github.com/lihas/windows-DPI-scaling-sample), so a refusal
 * is a skipped part and not a failure. Steps are counted from the scale Windows recommends for the monitor.
 */
class Scale
{
public:
    static constexpr int Percent[] = { 100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500 };
    struct Range { int lowest = 0, current = 0, highest = 0; };

    static std::optional<Range> read()
    {
        Get packet {};
        packet.header.type = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-3);
        packet.header.size = sizeof packet;
        if (!source(packet.header) || DisplayConfigGetDeviceInfo(&packet.header) != ERROR_SUCCESS) { return {}; }
        return Range { packet.lowest, std::clamp(packet.current, packet.lowest, packet.highest), packet.highest };
    }
    static bool write(int step)
    {
        Set packet {};
        const ScreenLock lock;
        if (ScreenLock::over()) { return false; }
        if (!homeScale) { if (const auto now = read()) { homeScale = now->current; } }
        packet.header.type = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-4);
        packet.header.size = sizeof packet;
        packet.step = step;
        return source(packet.header) && DisplayConfigSetDeviceInfo(&packet.header) == ERROR_SUCCESS;
    }

private:
    struct Get { DISPLAYCONFIG_DEVICE_INFO_HEADER header; int lowest, current, highest; };
    struct Set { DISPLAYCONFIG_DEVICE_INFO_HEADER header; int step; };

    /** The main screen: the source at the desktop's origin. */
    static bool source(DISPLAYCONFIG_DEVICE_INFO_HEADER& header)
    {
        UINT32 paths = 0, modes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) != ERROR_SUCCESS) { return false; }
        std::vector<DISPLAYCONFIG_PATH_INFO> path(paths);
        std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, path.data(), &modes, mode.data(), nullptr) != ERROR_SUCCESS) { return false; }
        for (UINT32 i = 0; i < modes; ++i)
        {
            const auto& m = mode[i];
            if (m.infoType != DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE || m.sourceMode.position.x || m.sourceMode.position.y) { continue; }
            header.adapterId = m.adapterId;
            header.id = m.id;
            return true;
        }
        return false;
    }
};

/** Names of the display devices that are part of the desktop, with x, y, width and height. */
using Desktops = std::map<std::wstring, std::array<long, 4>>;

Desktops desktops()
{
    Desktops all;
    DISPLAY_DEVICEW device {};
    device.cb = sizeof device;
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &device, 0); ++i)
    {
        DEVMODEW mode {};
        mode.dmSize = sizeof mode;
        if (!(device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) || (device.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER)) { continue; }
        if (!EnumDisplaySettingsExW(device.DeviceName, ENUM_CURRENT_SETTINGS, &mode, 0)) { continue; }
        all[device.DeviceName] = { mode.dmPosition.x, mode.dmPosition.y, static_cast<long>(mode.dmPelsWidth), static_cast<long>(mode.dmPelsHeight) };
    }
    return all;
}

/** Counts after ChangeDisplaySettingsExW() without a device. Size 0 takes the monitor off the desktop, as pulling the plug does. */
bool setDesktop(const std::wstring& device, const std::array<long, 4>& place)
{
    DEVMODEW mode {};
    mode.dmSize = sizeof mode;
    mode.dmFields = DM_POSITION | DM_PELSWIDTH | DM_PELSHEIGHT;
    mode.dmPosition = { place[0], place[1] };
    mode.dmPelsWidth = static_cast<DWORD>(place[2]);
    mode.dmPelsHeight = static_cast<DWORD>(place[3]);
    return ChangeDisplaySettingsExW(device.c_str(), &mode, nullptr, CDS_UPDATEREGISTRY | CDS_NORESET, nullptr) == DISP_CHANGE_SUCCESSFUL;
}

/** Which monitors are on, where they stand and in which mode, as Windows itself writes it down. */
class Arrangement
{
public:
    static std::optional<Arrangement> read()
    {
        Arrangement now;
        now.m_desktops = desktops();
        UINT32 paths = 0, modes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) != ERROR_SUCCESS) { return {}; }
        now.m_paths.resize(paths);
        now.m_modes.resize(modes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, now.m_paths.data(), &modes, now.m_modes.data(), nullptr) != ERROR_SUCCESS || !paths) { return {}; }
        now.m_paths.resize(paths);
        now.m_modes.resize(modes);
        return now;
    }
    bool isAccepted() { return apply(SDC_VALIDATE); }
    bool putBack()
    {
        apply(SDC_APPLY | SDC_SAVE_TO_DATABASE | SDC_ALLOW_CHANGES);
        const auto isBack = [this] { return desktops() == m_desktops; };
        if (until(isBack, 3000)) { return true; }
        // The older way, one monitor after the other. The only one that Wine knows.
        for (const auto& [device, place] : desktops()) { if (!m_desktops.contains(device)) { setDesktop(device, {}); } }
        for (const auto& [device, place] : m_desktops) { setDesktop(device, place); }
        ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
        return until(isBack, 3000);
    }

private:
    bool apply(UINT32 flags)
    {
        return SetDisplayConfig(static_cast<UINT32>(m_paths.size()), m_paths.data(), static_cast<UINT32>(m_modes.size()), m_modes.data(),
                                SDC_USE_SUPPLIED_DISPLAY_CONFIG | flags) == ERROR_SUCCESS;
    }

    Desktops m_desktops;
    std::vector<DISPLAYCONFIG_PATH_INFO> m_paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> m_modes;
};

std::optional<Arrangement> homeArrangement;                ///< Before the first change of the monitors. Not set: nothing was changed.

// ---------------------------------------------------------------- the program under test

enum class Kind { Main, Strip, Bubble, Trigger, Popup, Dialog, Film, Other };
const char* nameOf(Kind kind)
{
    static constexpr const char* Names[] = { "main window", "dock strip", "dock page", "folded dock", "pop-out", "dialog", "page in full screen", "other window" };
    return Names[static_cast<int>(kind)];
}

struct Window
{
    HWND handle = nullptr;
    Kind kind = Kind::Other;
    std::wstring title;
    RECT frame {};          ///< What is seen, without the invisible sizing border.
    bool topmost = false, minimised = false, maximised = false;
};

/** The rectangle SetWindowPos wants, which can be larger than what is seen. */
RECT placeOf(HWND window)
{
    RECT place {};
    GetWindowRect(window, &place);
    return place;
}

RECT frameOf(HWND window)
{
    RECT frame {};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof frame)) || IsRectEmpty(&frame)) { GetWindowRect(window, &frame); }
    return frame;
}

struct Counts { DWORD gdi = 0, user = 0, handles = 0; SIZE_T kilobytes = 0, allKilobytes = 0; int processes = 0; };

class Program
{
public:
    Program(std::wstring file, std::wstring profile) : m_file(std::move(file)), m_profile(std::move(profile))
    {
        m_job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit {};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
    }
    ~Program()
    {
        if (m_process) { CloseHandle(m_process); }
        CloseHandle(m_job);
    }
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;

    /** Started into the job, so the web engine's processes are in it too. */
    bool start()
    {
        if (m_process) { CloseHandle(std::exchange(m_process, nullptr)); }
        m_process = launch();
        m_id = m_process ? GetProcessId(m_process) : 0;
        return m_process != nullptr;
    }
    /** What a click on the shortcut does while the program runs. */
    bool startAgain()
    {
        const HANDLE second = launch();
        if (!second) { return false; }
        const bool ended = until([&] { return WaitForSingleObject(second, 0) == WAIT_OBJECT_0; });
        CloseHandle(second);
        return ended;
    }

    HANDLE process() const { return m_process; }
    DWORD id() const { return m_id; }
    HANDLE job() const { return m_job; }
    bool alive() const { return m_process && WaitForSingleObject(m_process, 0) == WAIT_TIMEOUT; }
    /** Empty when all have ended, nothing when Windows does not say. */
    std::optional<std::vector<ULONG_PTR>> everyProcess() const
    {
        std::vector<ULONG_PTR> buffer(2 + 256);
        auto* const list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(buffer.data());
        if (!QueryInformationJobObject(m_job, JobObjectBasicProcessIdList, list, static_cast<DWORD>(buffer.size() * sizeof(ULONG_PTR)), nullptr)) { return {}; }
        return std::vector(list->ProcessIdList, list->ProcessIdList + list->NumberOfProcessIdsInList);
    }

    std::vector<Window> windows() const
    {
        struct Search { DWORD id; std::vector<Window> found; } search { m_id, {} };
        EnumWindows([](HWND handle, LPARAM to) -> BOOL
        {
            auto& s = *reinterpret_cast<Search*>(to);
            DWORD id = 0;
            GetWindowThreadProcessId(handle, &id);
            BOOL cloaked = FALSE;
            DwmGetWindowAttribute(handle, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
            if (id != s.id || !IsWindowVisible(handle) || cloaked) { return TRUE; }
            if (GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_TRANSPARENT) { return TRUE; } // The smooth edge around the dock's page.
            Window w;
            w.handle = handle;
            wchar_t title[300] {};
            GetWindowTextW(handle, title, 300);
            w.title = title;
            w.frame = frameOf(handle);
            w.topmost = GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_TOPMOST;
            w.minimised = IsIconic(handle);
            w.maximised = IsZoomed(handle);
            const auto starts = [&](const wchar_t* with) { return w.title.starts_with(with); };
            if (starts(L"Comms Hub Dock Trigger")) { w.kind = Kind::Trigger; }
            else if (starts(L"Comms Hub Dock")) { w.kind = Kind::Strip; }
            else if (w.title == L"Comms Hub") { w.kind = GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_TOOLWINDOW ? Kind::Bubble : Kind::Main; }
            else if (w.title.find(L"Page popup") != std::wstring::npos) { w.kind = Kind::Popup; }
            else if (starts(L"http://127.0.0.1")) { w.kind = Kind::Film; } // Called after the site.
            else if (starts(L"Add an app")) { w.kind = Kind::Dialog; }
            s.found.push_back(w);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&search));
        return search.found;
    }
    std::optional<Window> window(Kind kind) const
    {
        for (const Window& w : windows()) { if (w.kind == kind) { return w; } }
        return {};
    }
    std::optional<Window> waitFor(Kind kind, int limit = StepMs) const
    {
        std::optional<Window> found;
        until([&] { found = window(kind); return found.has_value(); }, limit);
        return found;
    }

    Counts count() const
    {
        Counts c;
        c.gdi = GetGuiResources(m_process, GR_GDIOBJECTS);
        c.user = GetGuiResources(m_process, GR_USEROBJECTS);
        GetProcessHandleCount(m_process, &c.handles);
        c.kilobytes = memoryOf(m_process);
        for (const ULONG_PTR id : everyProcess().value_or(std::vector<ULONG_PTR> {}))
        {
            const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(id));
            if (!process) { continue; }
            ++c.processes;
            c.allKilobytes += memoryOf(process);
            CloseHandle(process);
        }
        return c;
    }
    double cpuSeconds() const
    {
        FILETIME made, ended, kernel, user;
        if (!GetProcessTimes(m_process, &made, &ended, &kernel, &user)) { return 0; }
        const auto seconds = [](const FILETIME& t) { return static_cast<double>((static_cast<ULONGLONG>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e7; };
        return seconds(kernel) + seconds(user);
    }

private:
    static SIZE_T memoryOf(HANDLE process)
    {
        PROCESS_MEMORY_COUNTERS_EX memory {};
        memory.cb = sizeof memory;
        GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof memory);
        return memory.PrivateUsage / 1024;
    }
    HANDLE launch() const
    {
        std::wstring line = L"\"" + m_file + L"\" --profile-dir \"" + m_profile + L"\"";
        STARTUPINFOW startup {};
        startup.cb = sizeof startup;
        PROCESS_INFORMATION made {};
        if (!CreateProcessW(m_file.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &startup, &made)) { return nullptr; }
        AssignProcessToJobObject(m_job, made.hProcess);
        AllowSetForegroundWindow(made.dwProcessId);
        ResumeThread(made.hThread);
        CloseHandle(made.hThread);
        return made.hProcess;
    }

    std::wstring m_file, m_profile;
    HANDLE m_job = nullptr, m_process = nullptr;
    DWORD m_id = 0;
};

/** The engine's window inside one of ours, if it is shown. */
HWND pageIn(HWND window)
{
    HWND found = nullptr;
    EnumChildWindows(window, [](HWND child, LPARAM to) -> BOOL
    {
        wchar_t name[64] {};
        GetClassNameW(child, name, 64);
        if (wcsncmp(name, L"Chrome_WidgetWin_", 17) != 0 || !IsWindowVisible(child)) { return TRUE; } // The outermost comes first.
        *reinterpret_cast<HWND*>(to) = child;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

// ---------------------------------------------------------------- hands

void click(long x, long y)
{
    INPUT input[2] {};
    input[0].type = input[1].type = INPUT_MOUSE;
    input[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    input[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    POINT at {};
    int calm = 0;
    for (int tries = 0; calm < 3 && tries < 20; ++tries)    // Under Wine the pointer jumps back once now and then.
    {
        if (!GetCursorPos(&at) || at.x != x || at.y != y) { SetCursorPos(x, y); calm = 0; }
        else { ++calm; }
        pause(40);
    }
    SendInput(1, &input[0], sizeof(INPUT));
    pause(60);
    SendInput(1, &input[1], sizeof(INPUT));
}

void press(std::initializer_list<WORD> keys)
{
    std::vector<INPUT> input;
    const auto add = [&](WORD key, DWORD flags)
    {
        INPUT one {};
        one.type = INPUT_KEYBOARD;
        one.ki.wVk = key;
        one.ki.dwFlags = flags | (key >= VK_PRIOR && key <= VK_DOWN ? KEYEVENTF_EXTENDEDKEY : 0);
        input.push_back(one);
    };
    for (const WORD key : keys) { add(key, 0); }
    for (auto key = std::rbegin(keys); key != std::rend(keys); ++key) { add(*key, KEYEVENTF_KEYUP); }
    SendInput(static_cast<UINT>(input.size()), input.data(), sizeof(INPUT));
    pause(60);
}

/** Finds buttons by the name a screen reader would say, and clicks them with the mouse. */
class Fingers
{
public:
    Fingers() { CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_automation)); }
    ~Fingers() { if (m_automation) { m_automation->Release(); } }
    Fingers(const Fingers&) = delete;
    Fingers& operator=(const Fingers&) = delete;

    std::optional<RECT> find(HWND window, const wchar_t* name) const
    {
        std::optional<RECT> place;
        if (!m_automation) { return place; }
        IUIAutomationElement *root = nullptr, *element = nullptr;
        IUIAutomationCondition* condition = nullptr;
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocString(name);
        if (SUCCEEDED(m_automation->ElementFromHandle(window, &root)) && root
            && SUCCEEDED(m_automation->CreatePropertyCondition(UIA_NamePropertyId, value, &condition)) && condition
            && SUCCEEDED(root->FindFirst(TreeScope_Descendants, condition, &element)) && element)
        {
            RECT r {};
            if (SUCCEEDED(element->get_CurrentBoundingRectangle(&r)) && !IsRectEmpty(&r)) { place = r; }
        }
        VariantClear(&value);
        if (element) { element->Release(); }
        if (condition) { condition->Release(); }
        if (root) { root->Release(); }
        return place;
    }
    bool click(HWND window, const wchar_t* name) const
    {
        std::optional<RECT> place;
        if (!until([&] { place = find(window, name); return place.has_value(); }, 4000)) { return false; }
        ::click((place->left + place->right) / 2, (place->top + place->bottom) / 2);
        return true;
    }

private:
    IUIAutomation* m_automation = nullptr;
};

/** A plain window of the test itself, as another program would have it. */
class Stranger
{
public:
    Stranger(const wchar_t* title, const RECT& r, DWORD exStyle, COLORREF colour) : m_brush(CreateSolidBrush(colour))
    {
        static const bool once = []
        {
            WNDCLASSW c {};
            c.lpfnWndProc = [](HWND w, UINT m, WPARAM a, LPARAM b) -> LRESULT
            {
                if (m == WM_ERASEBKGND)
                {
                    RECT all;
                    GetClientRect(w, &all);
                    FillRect(reinterpret_cast<HDC>(a), &all, reinterpret_cast<HBRUSH>(GetWindowLongPtrW(w, GWLP_USERDATA)));
                    return 1;
                }
                return DefWindowProcW(w, m, a, b);
            };
            c.hInstance = GetModuleHandleW(nullptr);
            c.lpszClassName = L"CommsHubDesktopTest";
            c.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
            RegisterClassW(&c);
            return true;
        }();
        static_cast<void>(once);
        m_window = CreateWindowExW(exStyle, L"CommsHubDesktopTest", title, WS_POPUP, r.left, r.top, widthOf(r), heightOf(r), nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        SetWindowLongPtrW(m_window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(m_brush));
    }
    ~Stranger() { DestroyWindow(m_window); DeleteObject(m_brush); }
    Stranger(const Stranger&) = delete;
    Stranger& operator=(const Stranger&) = delete;
    HWND handle() const { return m_window; }

private:
    HBRUSH m_brush;
    HWND m_window = nullptr;
};

/** Is a in front of b? */
bool inFront(HWND a, HWND b)
{
    for (HWND w = GetWindow(b, GW_HWNDPREV); w; w = GetWindow(w, GW_HWNDPREV)) { if (w == a) { return true; } }
    return false;
}

// ---------------------------------------------------------------- the test

class Test
{
public:
    Test(Report& report, std::wstring program, std::string only, bool displays)
        : m_report(report), m_file(std::move(program)), m_only(std::move(only)), m_displays(displays)
    {
        m_wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
        wchar_t folder[MAX_PATH] {};
        GetTempPathW(MAX_PATH, folder);
        m_profile = std::wstring(folder) + L"comms-hub-desktop-test-" + std::to_wstring(GetCurrentProcessId());
    }

    void run()
    {
        if (homeMode)
        {
            if (switchTo(*homeMode, 0) != DISP_CHANGE_SUCCESSFUL) { m_report.note("    Windows refused --screen " + print(*homeMode)); homeMode.reset(); }
            pause(1000);
        }
        m_native = currentMode();
        const auto all = monitors();
        m_report.note(print("%s, %zu monitor(s), main screen %s, work area %s, %u dpi", m_wine ? "WINE: this proves our code path, not Windows" : "Windows",
                            all.size(), print(m_native).c_str(), print(primary().rcWork).c_str(), GetDpiForSystem()));
        if (m_displays) { secondMonitor(); return; }
        startMaximised();
        fullWindow();
        dock();
    }

private:
    static constexpr struct { int x, y, width, height; } Saved { 60, 40, 900, 620 }; ///< The main window's place in the settings.

    struct Expect
    {
        std::set<Kind> windows;          ///< Exactly these are shown.
        bool page = true;                ///< A page is on screen in each of them that can have one.
        bool corner = true;              ///< The dock sits where it sat, seen from the work area's corner.
    };

    bool wanted(const std::string& part) const { return m_only.empty() || ("," + m_only + ",").find("," + part + ",") != std::string::npos; }

    // ------------------------------------------------------------ looking

    /** Waits until nothing moves and the pages have caught up. Returns the time it took. */
    int settle(const Program& program)
    {
        const ULONGLONG start = GetTickCount64();
        const ULONGLONG calmMs = std::exchange(m_screensChanged, false) ? ScreenCalmMs : CalmMs;
        std::string before;
        ULONGLONG since = start;
        until([&]
        {
            std::string now;
            bool caughtUp = true;
            for (const Window& w : program.windows())
            {
                now += print("%p ", static_cast<void*>(w.handle)) + print(w.frame);
                const HWND page = w.minimised ? nullptr : pageIn(w.handle);
                if (!page) { continue; }
                RECT r;
                GetWindowRect(page, &r);
                now += " " + print(r) + ";";
                const Said said = m_pages.last(w.kind == Kind::Popup ? "popup" : "main");
                caughtUp = caughtUp && said.width == widthOf(r) && said.height == heightOf(r);
            }
            if (now != before) { before = now; since = GetTickCount64(); }
            const ULONGLONG calm = GetTickCount64() - since;
            return calm > calmMs && (caughtUp || calm > 4000);
        });
        return static_cast<int>(since - start);
    }

    Picture snap(const std::string& step)
    {
        Picture picture = photograph();
        save(picture, m_report.folder() + wide(print("\\%02d-", ++m_step) + step + ".png"));
        return picture;
    }

    /** Takes the picture and checks everything that has to be true in every state. */
    void look(Program& program, const std::string& step, const Expect& expect)
    {
        const int took = settle(program);
        const std::vector<Window> windows = program.windows();
        const Picture picture = snap(step);
        std::vector<std::string> wrong;
        if (!program.alive()) { m_report.fail(step + ": the program has ended"); return; }

        std::set<Kind> shown;
        std::string places;
        for (const Window& w : windows)
        {
            if (w.kind == Kind::Other && (IsRectEmpty(&w.frame) || widthOf(w.frame) < 8)) { continue; }
            shown.insert(w.kind);
            places += print(" [%s %s%s]", nameOf(w.kind), print(w.frame).c_str(), w.minimised ? " minimised" : w.maximised ? " maximised" : "");
            DWORD_PTR ignored = 0;
            if (!SendMessageTimeoutW(w.handle, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 3000, &ignored)) { wrong.push_back(print("the %s does not answer", nameOf(w.kind))); }
            if (w.minimised) { continue; }
            checkPlace(w, expect, wrong);
            checkPage(w, expect, picture, wrong);
        }
        for (const Kind kind : expect.windows) { if (!shown.count(kind)) { wrong.push_back(print("no %s", nameOf(kind))); } }
        for (const Kind kind : shown) { if (!expect.windows.count(kind)) { wrong.push_back(print("an unexpected %s", nameOf(kind))); } }

        const Counts c = program.count();
        m_report.counts(step + print(",%lu,%lu,%lu,%zu,%d,%zu", c.gdi, c.user, c.handles, static_cast<size_t>(c.kilobytes), c.processes, static_cast<size_t>(c.allKilobytes)));
        std::string all;
        for (const std::string& one : wrong) { all += (all.empty() ? "" : "; ") + one; }
        m_report.check(wrong.empty(), step, all);
        m_report.note(print("    calm after %d ms,%s", took, places.c_str()));
    }

    void checkPlace(const Window& w, const Expect& expect, std::vector<std::string>& wrong)
    {
        const MONITORINFO monitor = monitorOf(w.frame);
        const RECT& work = monitor.rcWork;
        const bool dockWindow = w.kind == Kind::Strip || w.kind == Kind::Bubble || w.kind == Kind::Trigger;
        if (w.maximised) { checkMaximised(w, work, wrong); }
        else
        {
            // Inside. Only a window that is as small as it can be and still too large may stick out, to the right and below.
            const long slack = 1;
            MINMAXINFO limits {};
            DWORD_PTR ignored = 0;
            SendMessageTimeoutW(w.handle, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&limits), SMTO_ABORTIFHUNG, 1000, &ignored);
            const bool wide = widthOf(w.frame) > widthOf(work) && widthOf(w.frame) <= limits.ptMinTrackSize.x + slack;
            const bool high = heightOf(w.frame) > heightOf(work) && heightOf(w.frame) <= limits.ptMinTrackSize.y + slack;
            const bool inside = w.frame.left >= work.left - slack && w.frame.top >= work.top - slack
                && (wide || w.frame.right <= work.right + slack) && (high || w.frame.bottom <= work.bottom + slack);
            if (!inside)
            {
                wrong.push_back(print("the %s %s leaves the work area %s, its smallest size is %ldx%ld", nameOf(w.kind), print(w.frame).c_str(), print(work).c_str(),
                                      limits.ptMinTrackSize.x, limits.ptMinTrackSize.y));
            }
        }
        if (w.kind != Kind::Other && w.topmost != dockWindow) { wrong.push_back(print("the %s %s", nameOf(w.kind), w.topmost ? "stays in front of other programs" : "is no longer always on top")); }
        if (dockWindow && expect.corner)
        {
            const double scale = GetDpiForWindow(w.handle) / 96.0;
            const POINT now = { std::lround((w.frame.left - work.left) / scale), std::lround((work.bottom - w.frame.bottom) / scale) };
            const auto [kept, fresh] = m_corners.try_emplace(w.kind, now);
            if (!fresh && (std::abs(kept->second.x - now.x) > 1 || std::abs(kept->second.y - now.y) > 1))
            {
                wrong.push_back(print("the %s is %ld,%ld from its corner and was %ld,%ld", nameOf(w.kind), now.x, now.y, kept->second.x, kept->second.y));
            }
        }
    }

    /**
     * Windows lays a maximised window over the edges of its screen by the width of a sizing frame. So the window's own place says
     * little: its inside has to cover the work area, and all that can be used has to lie in it, up to the very edge.
     */
    void checkMaximised(const Window& w, const RECT& work, std::vector<std::string>& wrong)
    {
        const RECT place = placeOf(w.handle);
        RECT inside {}, usual = work;
        GetClientRect(w.handle, &inside);
        MapWindowPoints(w.handle, nullptr, reinterpret_cast<POINT*>(&inside), 2);
        const UINT dpi = GetDpiForWindow(w.handle);
        const int border = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        InflateRect(&usual, border, border);
        m_report.decides(print("the maximised %s at %u dpi (the system started with %u): window %s, inside %s, seen %s, work area %s, a sizing frame is %d, style %08lx. That is ",
                               nameOf(w.kind), dpi, GetDpiForSystem(), print(place).c_str(), print(inside).c_str(), print(w.frame).c_str(), print(work).c_str(), border,
                               static_cast<unsigned long>(GetWindowLongPtrW(w.handle, GWL_STYLE)))
                         + (same(place, usual)  ? "the work area with a frame around it, as Windows does it for every program and as the program expects it"
                               : same(place, work) ? "the work area itself: somebody was stronger than Windows. Good as well, if the lines below pass"
                                                   : "neither the work area nor that with a frame around it: the program's lines 'commshub.frame' say who asked for it"));
        if (inside.left > work.left || inside.top > work.top || inside.right < work.right || inside.bottom < work.bottom)
        {
            wrong.push_back(print("the maximised %s leaves a part of the work area %s free, its inside is %s", nameOf(w.kind), print(work).c_str(), print(inside).c_str()));
        }
        if (w.kind != Kind::Main) { return; }
        const auto button = m_fingers.find(w.handle, L"Restore");
        if (!button) { wrong.push_back("the maximised main window has no button to restore it"); return; }
        const double scale = dpi / 96.0;
        const long close = button->right + std::lround(46 * scale), slack = static_cast<long>(std::ceil(scale)); // The close button is 46 wide.
        if (std::abs(button->top - work.top) > slack || std::abs(close - work.right) > slack)
        {
            wrong.push_back(print("the buttons are not in the corner of the work area %s: Restore is %s, and Close ends at %ld", print(work).c_str(), print(*button).c_str(), close));
        }
        // Who throws the mouse against the edge of the screen means the button there.
        const auto part = [&](long x, long y)
        {
            DWORD_PTR answer = 0;
            SendMessageTimeoutW(w.handle, WM_NCHITTEST, 0, MAKELPARAM(x, y), SMTO_ABORTIFHUNG, 1000, &answer);
            return static_cast<int>(answer);
        };
        const int corner = part(work.right - 1, work.top), middle = part((button->left + button->right) / 2, work.top), left = part(work.left, work.top);
        if (corner != HTCLIENT || middle != HTMAXBUTTON || left != HTCAPTION)
        {
            wrong.push_back(print("the first row of pixels is not the title bar's: Close answers %d (not %d), Restore %d (not %d), the handle %d (not %d)",
                                  corner, HTCLIENT, middle, HTMAXBUTTON, left, HTCAPTION));
        }
    }

    void checkPage(const Window& w, const Expect& expect, const Picture& picture, std::vector<std::string>& wrong)
    {
        const bool canHave = w.kind == Kind::Main || w.kind == Kind::Bubble || w.kind == Kind::Popup;
        const HWND page = canHave ? pageIn(w.handle) : nullptr;
        if (!page)
        {
            if (canHave && expect.page) { wrong.push_back(print("no page in the %s", nameOf(w.kind))); }
            return;
        }
        RECT r, frame, client;
        GetWindowRect(page, &r);
        GetWindowRect(GetParent(page), &frame);
        GetClientRect(w.handle, &client);
        MapWindowPoints(w.handle, nullptr, reinterpret_cast<POINT*>(&client), 2);
        if (w.maximised) { const RECT all = client, work = monitorOf(w.frame).rcWork; IntersectRect(&client, &all, &work); }
        const Said said = m_pages.last(w.kind == Kind::Popup ? "popup" : "main");
        if (!same(r, frame)) { wrong.push_back(print("the page is %s and its frame %s", print(r).c_str(), print(frame).c_str())); }
        if (said.width != widthOf(r) || said.height != heightOf(r))
        {
            wrong.push_back(print("the page thinks it is %dx%d and is %s", said.width, said.height, print(r).c_str()));
        }
        const double scale = GetDpiForWindow(w.handle) / 96.0 * textScale();
        if (std::abs(said.ratio - scale) > 0.01) { wrong.push_back(print("the page's scale is %.2f and the window's %.2f", said.ratio, scale)); }
        // The frame has to follow the window: the strips to the right of the page and below it keep their width. At 125, 150 and
        // 175 % our own frames give up to three more to them, so that the page ends with a whole pixel.
        const long slack = w.kind != Kind::Popup && std::abs(scale - std::round(scale)) > 0.01 ? 4 : 1;
        const POINT strips = { std::lround((client.right - r.right) / scale), std::lround((client.bottom - r.bottom) / scale) };
        const auto [kept, fresh] = m_strips.try_emplace(w.kind, strips);
        if (!fresh && (std::abs(kept->second.x - strips.x) > slack || std::abs(kept->second.y - strips.y) > slack))
        {
            wrong.push_back(print("beside and below the page of the %s are %ld,%ld and were %ld,%ld", nameOf(w.kind), strips.x, strips.y, kept->second.x, kept->second.y));
        }
        // What the eye sees: the outermost pixels of the page are its border, on all four sides.
        int seen = 0, missing = 0;
        for (int i = 1; i <= 7; ++i)
        {
            const long x = r.left + widthOf(r) * i / 8, y = r.top + heightOf(r) * i / 8;
            for (const POINT p : { POINT { x, r.top }, POINT { x, r.bottom - 1 }, POINT { r.left, y }, POINT { r.right - 1, y } })
            {
                if (GetAncestor(WindowFromPoint(p), GA_ROOT) != w.handle) { continue; } // Covered, or off the screen.
                const auto colour = picture.at(p.x, p.y);
                if (!colour) { continue; }
                ++seen;
                if (!isBorder(*colour)) { ++missing; }
            }
        }
        // Wine cuts windows off at the edge of a smaller screen and leaves that part black when the screen grows again.
        // It also shows a foreign window in front of one that is always on top.
        if (missing && m_wine && !m_wineDraws) { m_report.note(print("    %d of %d border pixels are missing in Wine", missing, seen)); }
        else if (missing) { wrong.push_back(print("%d of %d border pixels of the page in the %s are not on the screen", missing, seen, nameOf(w.kind))); }
        else if (seen < 4) { m_report.note(print("    the page in the %s is covered, its pixels were not looked at", nameOf(w.kind))); }
    }

    static bool taskbarHides()
    {
        APPBARDATA bar {};
        bar.cbSize = sizeof bar;
        return SHAppBarMessage(ABM_GETSTATE, &bar) & ABS_AUTOHIDE;
    }

    static double textScale()
    {
        DWORD percent = 100, size = sizeof percent;
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Accessibility", L"TextScaleFactor", RRF_RT_REG_DWORD, nullptr, &percent, &size);
        return percent / 100.0;
    }

    // ------------------------------------------------------------ starting and ending

    void writeConfig(const char* mode, bool maximised) const
    {
        CreateDirectoryW(m_profile.c_str(), nullptr);
        std::string services;
        for (const char* id : { "gmail", "calendar", "tasks", "discord", "messenger", "slack", "teams" })
        {
            services += print(R"({"id":"%s","enabled":false},)", id);
        }
        const std::string text = "{\"version\":1,\"services\":[" + services
            + print(R"({"id":"main","name":"Page main","url":"http://127.0.0.1:%d/page?n=main","icon":"builtin:globe","enabled":true}],)", m_pages.port())
            + print(R"("settings":{"activeServiceId":"main","windowMode":"%s","closeToTray":true,"launchAtLogin":false,"startMinimized":false},)", mode)
            + print(R"("mainWindow":{"x":%d,"y":%d,"width":%d,"height":%d,"maximized":%s}})", Saved.x, Saved.y, Saved.width, Saved.height, maximised ? "true" : "false");
        if (FILE* const file = _wfopen((m_profile + L"\\hub-config.json").c_str(), L"wb")) { fwrite(text.data(), 1, text.size(), file); fclose(file); }
    }

    bool begin(Program& program, const char* mode, const Expect& expect, const std::string& step, bool maximised = false)
    {
        writeConfig(mode, maximised);
        m_corners.clear();
        m_strips.clear();
        m_wineDraws = true;
        if (!m_report.check(program.start(), step + ": the program starts")) { return false; }
        const ULONGLONG start = GetTickCount64();
        const bool good = until([&]
        {
            return !program.alive() || std::ranges::all_of(expect.windows, [&](Kind kind)
            {
                const auto w = program.window(kind);
                return w && (kind == Kind::Strip || pageIn(w->handle));
            });
        }, 60000);
        m_report.note(print("    first page after %.1f s", static_cast<double>(GetTickCount64() - start) / 1000.0));
        look(program, step, expect);
        return good && program.alive();
    }

    /**
     * By "Quit Comms Hub", the last entry of the tray's menu, or by the message that installers and taskkill send.
     * Everything has to be gone afterwards.
     */
    void quit(Program& program, const std::string& step, bool byMenu)
    {
        const HWND tray = trayWindow(program);
        if (byMenu && m_wine) { m_report.skip(step + ": the tray's menu, which Wine closes at once"); }
        if (tray && (!byMenu || m_wine)) { PostMessageW(tray, WM_CLOSE, 0, 0); }
        else if (tray)
        {
            POINT at { 200, 200 };
            NOTIFYICONIDENTIFIER icon {};
            icon.cbSize = sizeof icon;
            icon.hWnd = tray;
            RECT r {};
            if (Shell_NotifyIconGetRect(&icon, &r) == S_OK) { at = { r.left, r.top }; }
            front(tray); // As the taskbar does it: a menu of a program in the back closes at once.
            std::set<HWND> before;
            for (const Window& w : program.windows()) { before.insert(w.handle); }
            PostMessageW(tray, TrayMessage, MAKEWPARAM(at.x, at.y), MAKELPARAM(WM_CONTEXTMENU, 0));
            // Qt draws the menu itself: one more window of the program.
            const bool open = until([&] { return std::ranges::any_of(program.windows(), [&](const Window& w) { return !before.count(w.handle); }); }, 5000);
            pause(500);
            snap(step + "-menu");
            m_report.check(open, step + ": the tray's menu opens");
            press({ VK_UP });
            press({ VK_RETURN });
        }
        else { m_report.fail(step + ": there is no tray icon to quit with"); }
        const bool ended = until([&] { return !program.alive(); }, 15000);
        if (!ended) { snap(step + "-does-not-end"); }
        DWORD code = STILL_ACTIVE;
        GetExitCodeProcess(program.process(), &code);
        if (m_report.check(ended && code == 0, step + ": Quit ends the program", ended ? print("exit code 0x%lx", code) : "it is still running"))
        {
            const auto gone = [&] { const auto all = program.everyProcess(); return all && all->empty(); };
            const bool empty = until(gone, 15000);
            const auto still = program.everyProcess();
            std::string left = still ? "" : "Windows does not say which are left";
            for (const ULONG_PTR id : still.value_or(std::vector<ULONG_PTR> {})) { left += nameOfProcess(static_cast<DWORD>(id)) + " "; }
            m_report.check(empty, step + ": no process is left behind", left);
        }
        TerminateJobObject(program.job(), 9);
        until([&] { const auto all = program.everyProcess(); return all && all->empty(); }, 5000);
        const std::filesystem::path folder = L"\\\\?\\" + m_profile; // Written so, a path may be longer than 260 characters.
        until([&]
        {
            std::error_code ignored;
            std::filesystem::remove_all(folder, ignored);
            return GetFileAttributesW(m_profile.c_str()) == INVALID_FILE_ATTRIBUTES;
        }, 8000);
        m_report.check(GetFileAttributesW(m_profile.c_str()) == INVALID_FILE_ATTRIBUTES, step + ": nobody holds a file of the profile");
    }

    static std::string nameOfProcess(DWORD id)
    {
        wchar_t path[MAX_PATH] {};
        DWORD size = MAX_PATH;
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
        if (process) { QueryFullProcessImageNameW(process, 0, path, &size); CloseHandle(process); }
        const std::wstring all = path;
        return narrow(all.substr(all.find_last_of(L'\\') + 1)) + print("(%lu)", id);
    }

    static HWND trayWindow(const Program& program)
    {
        for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, nullptr, L"QTrayIconMessageWindow")) != nullptr;)
        {
            DWORD id = 0;
            GetWindowThreadProcessId(w, &id);
            if (id == program.id()) { return w; }
        }
        return nullptr;
    }
    static bool trayIconShown(const Program& program)
    {
        NOTIFYICONIDENTIFIER icon {};
        icon.cbSize = sizeof icon;
        icon.hWnd = trayWindow(program);
        RECT r {};
        return icon.hWnd && SUCCEEDED(Shell_NotifyIconGetRect(&icon, &r));
    }

    // ------------------------------------------------------------ screen modes

    LONG switchTo(const Mode& to, DWORD flags)
    {
        m_wineDraws = false;
        m_screensChanged = true;
        const LONG result = changeMode(to, flags);
        if (result == DISP_CHANGE_SUCCESSFUL) { until([&] { return currentMode() == to; }); }
        return result;
    }
    void switchBack()
    {
        m_screensChanged = true;
        restoreMode();
        until([&] { return currentMode() == m_native; });
    }

    /** One change of the screen's mode, as Settings does it, and the way it is reported. */
    void change(Program& program, const Mode& to, const std::string& step, const Expect& expect)
    {
        const LONG result = switchTo(to, 0);
        if (result != DISP_CHANGE_SUCCESSFUL) { m_report.skip(step + print(": Windows refused the mode (%ld)", result)); return; }
        if (!(currentMode() == to)) { m_report.skip(step + ": the mode did not change"); return; }
        look(program, step, expect);
    }

    std::vector<Mode> someModes() const
    {
        const std::set<Mode> all = offeredModes();
        if (all.empty()) { return {}; }
        std::vector<Mode> list(all.begin(), all.end());
        std::vector<Mode> some = { list.front(), list.back(), list[list.size() / 2] };
        std::vector<Mode> once;
        for (const Mode& m : some) { if (std::ranges::find(once, m) == once.end()) { once.push_back(m); } }
        return once;
    }

    void modes(Program& program, const std::string& state, const Expect& expect, bool every)
    {
        if (!wanted("modes")) { return; }
        std::vector<Mode> list = someModes();
        if (every)
        {
            // Smallest, largest, second smallest, second largest and so on: the largest jumps there are.
            const std::set<Mode> all = offeredModes();
            std::vector<Mode> sorted(all.begin(), all.end());
            list.clear();
            for (size_t low = 0, high = sorted.size(); low < high;) { list.push_back(sorted[low++]); if (low < high) { list.push_back(sorted[--high]); } }
        }
        if (list.size() < 2) { m_report.skip(state + ": the screen has only one mode"); return; }
        const std::map<HWND, RECT> before = placesOf(program);
        for (const Mode& mode : list) { change(program, mode, state + "-" + print(mode), expect); }
        switchBack();
        look(program, state + "-back", expect);
        checkHome(program, before, state + ": the windows are where they were before the changes");
        // As a game does it: Windows leaves every window alone and expects the same of the programs, so that all is as before.
        const Mode other = list.front() == m_native ? list.back() : list.front();
        if (switchTo(other, CDS_FULLSCREEN) != DISP_CHANGE_SUCCESSFUL) { m_report.skip(state + ": no temporary mode"); return; }
        settle(program);
        snap(state + "-game");
        switchBack();
        look(program, state + "-after-game", expect);
        checkHome(program, before, state + ": and after a game's temporary mode");
    }

    static std::map<HWND, RECT> placesOf(const Program& program)
    {
        std::map<HWND, RECT> places;
        for (const Window& w : program.windows()) { places[w.handle] = w.frame; }
        return places;
    }

    void checkHome(const Program& program, const std::map<HWND, RECT>& before, const std::string& what)
    {
        std::string wrong;
        for (const Window& w : program.windows())
        {
            const auto was = before.find(w.handle);
            if (was == before.end() || same(was->second, w.frame, 1)) { continue; }
            wrong += print("%sthe %s is %s and was %s", wrong.empty() ? "" : "; ", nameOf(w.kind), print(w.frame).c_str(), print(was->second).c_str());
        }
        m_report.check(wrong.empty(), what, wrong);
    }

    /** The same change again and again: what grows with every round is a leak. */
    void leaks(Program& program, const std::string& state, const Expect& expect)
    {
        const std::vector<Mode> list = someModes();
        if (!wanted("leaks")) { return; }
        if (list.size() < 2) { m_report.skip(state + ": no leak check, the screen has only one mode"); return; }
        const auto round = [&]
        {
            switchTo(list[0], 0);
            settle(program);
            switchTo(list[1], 0);
            settle(program);
        };
        for (int i = 0; i < 3; ++i) { round(); }
        const Counts first = program.count();
        for (int i = 0; i < Rounds; ++i) { round(); }
        const Counts last = program.count();
        switchBack();
        settle(program);
        const std::string text = print("GDI %lu to %lu, USER %lu to %lu, handles %lu to %lu, memory %zu to %zu KB", first.gdi, last.gdi, first.user, last.user,
                                       first.handles, last.handles, static_cast<size_t>(first.kilobytes), static_cast<size_t>(last.kilobytes));
        if (!first.gdi || !first.handles || !first.kilobytes) { m_report.skip(state + ": no leak check, this system does not count (Wine)"); return; }
        const bool good = last.gdi <= first.gdi + Rounds / 2 && last.user <= first.user + Rounds / 2 && last.handles <= first.handles + Rounds * 2
            && last.kilobytes <= first.kilobytes + 10 * 1024;
        m_report.check(good, state + print(": nothing grows in %d rounds of two modes", Rounds), text);
        m_report.note("    " + text);
        look(program, state + "-after-rounds", expect);
    }

    void scales(Program& program, const std::string& state, const Expect& expect)
    {
        if (!wanted("scales")) { return; }
        const auto range = Scale::read();
        if (!range) { m_report.skip(state + ": this Windows does not tell its scales"); return; }
        if (range->lowest == range->highest) { m_report.skip(state + ": the screen offers one scale only"); return; }
        m_report.note(print("    scales %d to %d percent, now %d", Scale::Percent[0], Scale::Percent[std::min<size_t>(static_cast<size_t>(range->highest - range->lowest), std::size(Scale::Percent) - 1)],
                            Scale::Percent[std::min<size_t>(static_cast<size_t>(range->current - range->lowest), std::size(Scale::Percent) - 1)]));
        const std::map<HWND, RECT> before = placesOf(program);
        for (int step = range->lowest; step <= range->highest; ++step)
        {
            m_screensChanged = true;
            const int percent = Scale::Percent[std::min<size_t>(static_cast<size_t>(step - range->lowest), std::size(Scale::Percent) - 1)];
            if (!Scale::write(step)) { m_report.skip(state + print(": Windows refused %d percent", percent)); break; }
            const auto some = program.windows();
            if (some.empty() || !until([&] { return static_cast<int>(GetDpiForWindow(some.front().handle)) == percent * 96 / 100; }))
            {
                m_report.skip(state + print(": the scale did not change to %d percent", percent));
                break;
            }
            look(program, state + print("-scale-%d", percent), expect);
        }
        Scale::write(range->current);
        m_screensChanged = true;
        look(program, state + "-scale-back", expect);
        checkHome(program, before, state + ": and as large as before the changes of the scale");
    }

    // ------------------------------------------------------------ the full window

    /** Whoever maximised the window, Windows or the program, both buttons have to know it. */
    void startMaximised()
    {
        if (!wanted("states")) { return; }
        Program program(m_file, m_profile);
        const Expect plain { { Kind::Main } };
        if (!begin(program, "full", plain, "start-maximised", true)) { return; }
        const auto shown = program.window(Kind::Main);
        if (!shown || !m_report.check(shown->maximised, "start-maximised: the window is maximised")) { return; }
        const HWND main = shown->handle;
        front(main);
        const double scale = GetDpiForWindow(main) / 96.0;
        const RECT saved { std::lround(Saved.x * scale), std::lround(Saved.y * scale), std::lround((Saved.x + Saved.width) * scale), std::lround((Saved.y + Saved.height) * scale) };
        for (const char* step : { "start-maximised-restored", "start-maximised-again-restored" })
        {
            if (!m_fingers.click(main, L"Restore")) { m_report.skip(std::string(step) + ": the Restore button was not found by its name"); break; }
            look(program, step, plain);
            m_report.check(!IsZoomed(main) && same(saved, frameOf(main), 1), std::string(step) + ": the saved place is back", print(frameOf(main)) + " instead of " + print(saved));
            if (!m_fingers.click(main, L"Maximise") || !until([&] { return IsZoomed(main); })) { m_report.fail(std::string(step) + ": the Maximise button does not work"); break; }
            settle(program);
        }
        quit(program, "start-maximised", false);
    }

    void fullWindow()
    {
        Program program(m_file, m_profile);
        const Expect plain { { Kind::Main } };
        if (!begin(program, "full", plain, "full")) { return; }
        const HWND main = program.window(Kind::Main) ? program.window(Kind::Main)->handle : nullptr;
        if (!main) { return; }
        front(main);
        m_report.check(until([&] { return m_pages.last("main").visible; }), "full: the page knows that it is seen");

        modes(program, "full", plain, true);
        states(program, main, plain);
        if (wanted("states"))
        {
            ShowWindow(main, SW_MAXIMIZE);
            look(program, "maximised", plain);
            modes(program, "maximised", plain, false);
            scales(program, "maximised", plain);
            waysToMaximise(program, main, plain);
            hiddenTaskbar(program, main, plain);
            ShowWindow(main, SW_RESTORE);
            look(program, "maximised-restored", plain);
        }
        scales(program, "full", plain);
        film(program, main);
        leaving(program, main);
        extraWindows(program, main);
        toTray(program, main, plain);
        explorer(program, "full", plain);
        leaks(program, "full", plain);
        quit(program, "full", true);
    }

    /** Windows, the program and the user can all do it. The button and ShowWindow() are looked at elsewhere. */
    void waysToMaximise(Program& program, HWND main, const Expect& plain)
    {
        const auto by = [&](const std::string& way, const std::function<void()>& go)
        {
            ShowWindow(main, SW_RESTORE);
            settle(program);
            front(main);
            go();
            if (m_report.check(until([&] { return IsZoomed(main); }), "maximised by " + way)) { look(program, "maximised-by-" + way, plain); }
        };
        by("double-click", [&]
        {
            const RECT frame = frameOf(main);
            const long x = frame.left + 20, y = frame.top + 20;
            click(x, y);
            click(x, y);
        });
        if (m_wine || !FindWindowW(L"Shell_TrayWnd", nullptr)) { m_report.skip("maximised by Win+Up needs Windows' own shell"); }
        else { by("win-up", [] { press({ VK_LWIN, VK_UP }); }); }
        ShowWindow(main, SW_MAXIMIZE);
        settle(program);
        ShowWindow(main, SW_MINIMIZE);
        until([&] { return IsIconic(main); });
        settle(program);
        ShowWindow(main, SW_RESTORE);
        if (m_report.check(until([&] { return IsZoomed(main) && !IsIconic(main); }), "maximised, minimised and back again")) { look(program, "maximised-after-minimised", plain); }
    }

    /** A maximised window that draws its own frame looks to Windows like a film, and a taskbar does not come out over one. */
    void hiddenTaskbar(Program& program, HWND main, const Expect& plain)
    {
        const HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (m_wine || !bar || taskbarHides()) { m_report.skip("hidden-taskbar: needs Windows' own, one that does not hide yet"); return; }
        hideTaskbar(true);
        m_screensChanged = true;
        if (until([&] { return primary().rcWork.bottom == primary().rcMonitor.bottom; }))
        {
            // Below the edge there is nothing, so the pointer is thrown against it, twice: Windows wants to see it move.
            const auto comes = [&]
            {
                const RECT all = primary().rcMonitor;
                SetCursorPos((all.left + all.right) / 2, all.bottom - 60);
                pause(1500);
                INPUT down {};
                down.type = INPUT_MOUSE;
                down.mi.dwFlags = MOUSEEVENTF_MOVE;
                down.mi.dy = 200;
                SendInput(1, &down, sizeof down);
                pause(200);
                SendInput(1, &down, sizeof down);
                const bool out = until([&] { return placeOf(bar).bottom <= all.bottom + 2; }, 4000);
                const POINT inIt { (all.left + all.right) / 2, all.bottom - 10 };
                const HWND seen = GetAncestor(WindowFromPoint(inIt), GA_ROOT);
                m_report.note(print("    the taskbar is %s, and its place belongs to %s", print(placeOf(bar)).c_str(), seen == bar ? "itself" : seen == main ? "OUR WINDOW" : "somebody else"));
                return out && seen == bar;
            };
            look(program, "hidden-taskbar-maximised", plain);
            front(main);
            const bool over = comes();
            snap("hidden-taskbar-called");
            SetCursorPos(primary().rcMonitor.left + 200, primary().rcMonitor.top + 200);
            ShowWindow(main, SW_RESTORE);
            settle(program);
            front(main);
            const bool beside = comes();
            snap("hidden-taskbar-called-beside");
            SetCursorPos(primary().rcMonitor.left + 200, primary().rcMonitor.top + 200);
            ShowWindow(main, SW_MAXIMIZE);
            settle(program);
            front(main);
            bool asked = over;
            if (beside && !over)
            {
                isNoFilm(main);
                asked = comes();
            }
            if (!beside) { m_report.skip("hidden-taskbar: here it does not come out at a normal window either, so this says nothing"); }
            else
            {
                m_report.check(over, "hidden-taskbar: comes out over the maximised window");
                m_report.decides(over    ? "the property NonRudeHWND is enough: Windows does not take the maximised window for a film"
                                 : asked ? "the property NonRudeHWND is NOT enough, but ITaskbarList2::MarkFullscreenWindow(window, FALSE) is, which the test has just called: WindowFrame has to"
                                         : "neither the property NonRudeHWND nor MarkFullscreenWindow(window, FALSE) is enough: what is left is a client area that is two pixels short");
            }
            SetCursorPos(primary().rcMonitor.left + 200, primary().rcMonitor.top + 200);
        }
        else { m_report.skip("hidden-taskbar: Windows did not hide it"); }
        hideTaskbar(false);
        m_screensChanged = true;
        until([&] { return primary().rcWork.bottom < primary().rcMonitor.bottom; });
        look(program, "hidden-taskbar-back", plain);
    }

    static void front(HWND window)
    {
        if (GetForegroundWindow() == window) { return; }
        // Windows lets a program change the foreground while ALT is down. No window sees both the press and the release,
        // which would open its menu.
        INPUT alt {};
        alt.type = INPUT_KEYBOARD;
        alt.ki.wVk = VK_MENU;
        SendInput(1, &alt, sizeof alt);
        SetForegroundWindow(window);
        alt.ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(1, &alt, sizeof alt);
        until([&] { return GetForegroundWindow() == window; }, 2000);
    }

    void states(Program& program, HWND main, const Expect& plain)
    {
        if (!wanted("states")) { return; }
        const RECT before = frameOf(main), place = placeOf(main);
        // The title bar is our own, so its buttons are clicked as a user clicks them.
        // The panel slides in and out beside the page, and the page has to follow it to the pixel.
        const Mode wide { 1280, 1024 }, was = currentMode();
        if (was.width < wide.width) { for (const Mode& m : offeredModes()) { if (m.width >= wide.width) { switchTo(m, 0); break; } } }
        if (monitorOf(before).rcWork.right - before.left >= 1100)
        {
            SetWindowPos(main, nullptr, place.left, place.top, 1100, 620, SWP_NOZORDER | SWP_NOACTIVATE);
            look(program, "panel-beside-page", plain);
            for (const char* step : { "panel-switched", "panel-switched-back" })
            {
                if (!m_fingers.click(main, L"Settings")) { m_report.skip("states: the Settings button was not found by its name"); break; }
                look(program, step, plain);
            }
            SetWindowPos(main, nullptr, place.left, place.top, widthOf(place), heightOf(place), SWP_NOZORDER | SWP_NOACTIVATE);
            look(program, "panel-narrow-again", plain);
        }
        else { m_report.skip("states: the screen is too narrow for the settings panel"); }
        if (!(currentMode() == was)) { switchBack(); settle(program); }

        if (m_fingers.click(main, L"Maximise"))
        {
            m_report.check(until([&] { return IsZoomed(main); }), "states: our own Maximise button works");
            look(program, "button-maximised", plain);
            m_report.check(m_fingers.click(main, L"Restore") && until([&] { return !IsZoomed(main); }), "states: our own Restore button works");
            settle(program);
            m_report.check(same(before, frameOf(main), 1), "states: Restore brings the old place back", print(frameOf(main)) + " instead of " + print(before));
        }
        else { m_report.skip("states: the Maximise button was not found by its name"); }

        ShowWindow(main, SW_MINIMIZE);
        m_report.check(until([&] { return IsIconic(main); }), "states: minimises");
        m_report.check(until([&] { return !m_pages.last("main").visible; }, 5000), "states: the page knows that it is minimised");
        look(program, "minimised", { { Kind::Main }, false });
        // The mode changes while the window is minimised: it must come back on the screen.
        if (const auto list = someModes(); list.size() > 1 && wanted("modes"))
        {
            switchTo(list[0], 0);
            pause(500);
            ShowWindow(main, SW_RESTORE);
            look(program, "restored-in-" + print(list[0]), plain);
            ShowWindow(main, SW_MINIMIZE);
            switchBack();
        }
        ShowWindow(main, SW_RESTORE);
        look(program, "restored", plain);

        const Mode big { 1920, 1080 };
        if (m_wine || !FindWindowW(L"Shell_TrayWnd", nullptr)) { m_report.skip("states: snapping needs Windows' own shell"); return; }
        if (offeredModes().count(big) && !(was == big)) { switchTo(big, 0); }
        for (const auto& [key, name] : { std::pair { WORD(VK_LEFT), "left" }, std::pair { WORD(VK_RIGHT), "right" } })
        {
            ShowWindow(main, SW_RESTORE);
            settle(program);
            front(main);
            press({ VK_LWIN, key });
            settle(program);
            press({ VK_ESCAPE }); // Closes Windows' offer of what to put in the other half.
            const RECT work = monitorOf(frameOf(main)).rcWork, now = frameOf(main);
            const long half = (work.left + work.right) / 2;
            const bool snapped = key == VK_LEFT ? std::abs(now.left - work.left) <= 1 : std::abs(now.right - work.right) <= 1;
            m_report.check(snapped && std::abs(now.top - work.top) <= 1 && std::abs(now.bottom - work.bottom) <= 1
                               && std::abs((key == VK_LEFT ? now.right : now.left) - half) <= 2,
                           print("states: snaps to the %s half", name), print(now) + " in " + print(work));
            front(main);
            look(program, print("snapped-%s", name), plain);
        }
        ShowWindow(main, SW_RESTORE);
        switchBack();
        settle(program);
        // Snapping leaves the window's normal size alone; a plain move puts it back for the next part.
        SetWindowPos(main, nullptr, place.left, place.top, widthOf(place), heightOf(place), SWP_NOZORDER | SWP_NOACTIVATE);
        look(program, "unsnapped", plain);
    }

    void extraWindows(Program& program, HWND main)
    {
        if (!wanted("windows")) { return; }
        m_pages.order("main", "popup");
        const auto popup = program.waitFor(Kind::Popup, 15000);
        if (m_report.check(popup.has_value(), "windows: a page's own pop-out opens"))
        {
            until([&] { return m_pages.last("popup").width > 0; });
            const Expect both { { Kind::Main, Kind::Popup } };
            look(program, "popout", both);
            modes(program, "popout", both, false);
            scales(program, "popout", both);
            PostMessageW(popup->handle, WM_CLOSE, 0, 0);
            m_report.check(until([&] { return !program.window(Kind::Popup); }), "windows: the pop-out closes");
        }
        front(main);
        if (!m_fingers.click(main, L"Add an app")) { m_report.skip("windows: the button of the dialog was not found by its name"); return; }
        const auto dialog = program.waitFor(Kind::Dialog, 5000);
        if (!m_report.check(dialog.has_value(), "windows: the dialog opens")) { snap("no-dialog"); return; }
        m_report.check(until([&] { return GetForegroundWindow() == dialog->handle; }, 3000), "windows: the dialog has the keyboard");
        const Expect both { { Kind::Main, Kind::Dialog } };
        look(program, "dialog", both);
        modes(program, "dialog", both, false);
        front(dialog->handle);
        press({ VK_ESCAPE });
        m_report.check(until([&] { return !program.window(Kind::Dialog); }), "windows: Escape closes the dialog");
        m_report.check(until([&] { return GetForegroundWindow() == main; }, 3000), "windows: the main window has the keyboard again");
    }

    /** A page in full screen fills the screen, also after the screen or its scale has changed under it. */
    void film(Program& program, HWND main)
    {
        if (!wanted("windows")) { return; }
        const HWND page = pageIn(main);
        if (!page) { return; }
        RECT r;
        GetWindowRect(page, &r);
        front(main);
        click((r.left + r.right) / 2, (r.top + r.bottom) / 2);
        if (!m_report.check(program.waitFor(Kind::Film).has_value(), "film: a page can go to full screen")) { return; }
        const auto fills = [&](const std::string& when)
        {
            settle(program);
            snap("film-" + when);
            const auto w = program.window(Kind::Film);
            const HWND shown = w ? pageIn(w->handle) : nullptr;
            RECT inside {};
            if (shown) { GetWindowRect(shown, &inside); }
            const RECT all = primary().rcMonitor;
            m_report.check(w && same(w->frame, all) && same(inside, all), "film: fills the screen " + when,
                           w ? "the window is " + print(w->frame) + ", the page " + print(inside) + " and the screen " + print(all) : "it is gone");
            // As large as the screen is not enough: Explorer decides by itself whether its bar goes behind.
            const HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
            RECT place {};
            if (!w || m_wine || !bar || !GetWindowRect(bar, &place)) { return; }
            const HWND seen = GetAncestor(WindowFromPoint({ (place.left + place.right) / 2, (place.top + place.bottom) / 2 }), GA_ROOT);
            wchar_t name[64] {};
            GetClassNameW(seen, name, 64);
            m_report.check(seen == w->handle, "film: lies over the taskbar " + when, "there is a window of class " + narrow(name) + " at " + print(place));
        };
        m_report.note("    film: in the program's own words, 'commshub.film: asked to ..., stays at ...' is somebody's attempt to move it. With a failure and without such a line "
                      "it was moved past WM_WINDOWPOSCHANGING. With the right size and the taskbar in front, Explorer does not take it for a full screen");
        fills("at once");
        if (const auto list = someModes(); list.size() > 1)
        {
            switchTo(list[0] == m_native ? list[1] : list[0], 0);
            fills("after a change of the mode");
            switchBack();
            fills("after the way back");
        }
        if (const auto range = wanted("scales") ? Scale::read() : std::nullopt; range && range->lowest != range->highest)
        {
            for (int step = range->lowest; step <= range->highest; ++step)
            {
                m_screensChanged = true;
                if (Scale::write(step)) { fills(print("at scale %d of %d", step - range->lowest + 1, range->highest - range->lowest + 1)); }
            }
            Scale::write(range->current);
            m_screensChanged = true;
            fills("after the old scale is back");
        }
        press({ VK_ESCAPE });
        m_report.check(until([&] { return !program.window(Kind::Film); }), "film: Escape ends it");
        settle(program);
    }

    /**
     * A page that objects to being left. Edge listens to that only after a real click, which the program's self-test cannot
     * make, so the whole way of "Leave this page?" is walked here.
     */
    void leaving(Program& program, HWND main)
    {
        if (!wanted("windows")) { return; }
        const auto said = [this] { return m_pages.last("main"); };
        const auto box = [&]() -> HWND
        {
            for (const Window& w : program.windows()) { if (w.handle != main && m_fingers.find(w.handle, L"Stay")) { return w.handle; } }
            return nullptr;
        };
        const auto hold = [&](const std::string& step)
        {
            m_pages.order("main", "hold");
            const bool holds = until([&] { return said().holds; });
            RECT r {};
            if (const HWND page = pageIn(main)) { GetWindowRect(page, &r); }
            front(main);
            click((r.left + r.right) / 2, (r.top + r.bottom) / 2);
            return m_report.check(holds && until([&] { return said().clicked; }, 3000), step + ": the page objects, and somebody has clicked in it");
        };
        const auto reload = [&](const std::string& step)
        {
            front(main);
            press({ VK_CONTROL, 'R' });
            HWND found = nullptr;
            const bool asks = until([&] { return (found = box()) != nullptr; });
            snap(step);
            m_report.check(asks, step + ": Ctrl+R brings up \"Leave this page?\"");
            pause(1000); // What is clicked while such a box comes does not count.
            return found;
        };

        if (!hold("leaving")) { return; }
        const double first = said().born;
        if (const HWND asks = reload("leaving-stay"))
        {
            pause(3000); // The program gives a page that hangs 2 s. This one only waits for an answer.
            m_report.check(box() == asks && m_fingers.click(asks, L"Stay") && until([&] { return !box(); }), "leaving: the box waits, and Stay closes it");
            const ULONGLONG now = GetTickCount64();
            m_report.check(until([&] { return said().when > now + 1000; }) && said().born == first && said().holds, "leaving: after Stay the page is as it was and goes on");
        }
        if (const HWND asks = reload("leaving-leave"))
        {
            m_report.check(m_fingers.click(asks, L"Leave") && until([&] { return said().born != first; }), "leaving: after Leave the page is a new one");
        }

        // Where nobody sees the page there is no box, and the page keeps what it holds and goes on.
        if (said().born != first && hold("leaving-unseen"))
        {
            const double second = said().born;
            ShowWindow(main, SW_MINIMIZE);
            until([&] { return !said().visible; }, 5000);
            const ULONGLONG now = GetTickCount64();
            m_pages.order("main", "leave");
            const bool goesOn = until([&] { return said().when > now + 3000; });
            m_report.check(!box() && goesOn && said().born == second, "leaving-unseen: a minimised page stays, goes on and shows no box");
            ShowWindow(main, SW_RESTORE);
        }
        m_pages.order("main", "let go"); // Or the program would ask before it quits.
        m_report.check(until([&] { return !said().holds; }), "leaving: the page has let go");
        settle(program);
    }

    void toTray(Program& program, HWND main, const Expect& plain)
    {
        if (!wanted("tray")) { return; }
        if (!m_report.check(trayWindow(program) != nullptr, "tray: the icon was made")) { return; }
        if (m_wine) { m_report.skip("tray: where the icon is"); } else { m_report.check(trayIconShown(program), "tray: Windows shows the icon"); }
        const RECT before = frameOf(main);
        PostMessageW(main, WM_CLOSE, 0, 0);
        m_report.check(until([&] { return !program.window(Kind::Main); }), "tray: closing hides the window");
        m_report.check(until([&] { return !m_pages.last("main").visible || GetTickCount64() - m_pages.last("main").when > 3000; }, 6000), "tray: the hidden page knows it");
        look(program, "tray", { {}, false });
        if (const auto list = someModes(); list.size() > 1)
        {
            // The screen shrinks while the window is away.
            switchTo(list[0], 0);
            m_report.check(program.startAgain(), "tray: a second start ends by itself");
            program.waitFor(Kind::Main);
            look(program, "tray-shown-in-" + print(list[0]), plain);
            switchBack();
        }
        else { m_report.check(program.startAgain(), "tray: a second start ends by itself"); }
        m_report.check(program.waitFor(Kind::Main).has_value(), "tray: a second start shows the window");
        m_report.check(until([&] { return GetForegroundWindow() == main; }, 3000), "tray: and in front");
        settle(program);
        if (!same(before, frameOf(main), 1)) { m_report.note("    the window came back at " + print(frameOf(main)) + " and was at " + print(before)); }
        look(program, "tray-back", plain);
    }

    void explorer(Program& program, const std::string& state, const Expect& expect)
    {
        if (!wanted("explorer")) { return; }
        const HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
        DWORD id = 0;
        if (bar) { GetWindowThreadProcessId(bar, &id); }
        if (m_wine || !id) { m_report.skip(state + ": there is no Explorer to restart"); return; }
        const HANDLE shell = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
        if (!shell) { m_report.skip(state + ": Explorer cannot be ended"); return; }
        TerminateProcess(shell, 1); // Any code but 0 makes Windows start it again.
        WaitForSingleObject(shell, 5000);
        CloseHandle(shell);
        look(program, state + "-without-explorer", { expect.windows, expect.page, false });
        const auto back = [&] { const HWND now = FindWindowW(L"Shell_TrayWnd", nullptr); return now && now != bar && IsWindowVisible(now); };
        if (!until(back, 10000)) { startExplorer(); }
        if (!m_report.check(until(back, 20000), state + ": Explorer is back")) { return; }
        m_report.check(until([&] { return trayIconShown(program); }, 15000), state + ": the tray icon is back after Explorer's restart");
        look(program, state + "-explorer-back", expect);
    }

public:
    static void startExplorer()
    {
        wchar_t path[MAX_PATH] {};
        GetWindowsDirectoryW(path, MAX_PATH);
        ShellExecuteW(nullptr, L"open", (std::wstring(path) + L"\\explorer.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

private:
    // ------------------------------------------------------------ the dock

    void dock()
    {
        if (!wanted("modes") && !wanted("dock") && !wanted("leaks") && !wanted("scales") && !wanted("explorer")) { return; }
        Program program(m_file, m_profile);
        const Expect open { { Kind::Strip, Kind::Bubble } }, folded { { Kind::Trigger }, false };
        if (!begin(program, "dock", open, "dock-open")) { return; }
        modes(program, "dock-open", open, true);
        scales(program, "dock-open", open);
        if (wanted("dock"))
        {
            staysOnTop(program, open);
            besideOthers(program, open);
            behindFullScreen(program, "dock-open");
        }
        const auto bubble = program.window(Kind::Bubble);
        if (bubble && m_fingers.click(bubble->handle, L"Collapse to dock") && m_report.check(program.waitFor(Kind::Trigger).has_value(), "dock: folds up"))
        {
            look(program, "dock-folded", folded);
            modes(program, "dock-folded", folded, false);
            scales(program, "dock-folded", folded);
            if (wanted("dock")) { behindFullScreen(program, "dock-folded"); }
            explorer(program, "dock-folded", folded);
            const RECT r = program.window(Kind::Trigger) ? program.window(Kind::Trigger)->frame : RECT {};
            click((r.left + r.right) / 2, (r.top + r.bottom) / 2);
            m_report.check(program.waitFor(Kind::Bubble).has_value(), "dock: a click opens it again");
            look(program, "dock-open-again", open);
        }
        else if (bubble) { m_report.skip("dock: folding, the button was not found by its name"); }
        leaks(program, "dock-open", open);
        quit(program, "dock", false);
    }

    /** Windows and other programs can take the place on top away. It is asked for again when the dock is placed anyway. */
    void staysOnTop(Program& program, const Expect& open)
    {
        for (const Window& w : program.windows()) { SetWindowPos(w.handle, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER); }
        const auto list = someModes();
        if (list.size() < 2) { m_report.skip("dock: on top again after a change of the screen"); return; }
        switchTo(list[0] == m_native ? list[1] : list[0], 0);
        look(program, "dock-on-top-again", open);
        switchBack();
        look(program, "dock-on-top-back", open);
    }

    /** Counts how often two windows swap places while nobody touches anything. */
    struct Peace { int swaps = 0; bool rivalInFront = false; int focusChanges = 0; double cpu = 0; };
    Peace watch(const Program& program, HWND rival, HWND ours, int ms, const std::function<void()>& meanwhile = {})
    {
        Peace peace;
        bool front = inFront(rival, ours);
        HWND focus = GetForegroundWindow();
        const double cpu = program.cpuSeconds();
        const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(ms);
        while (GetTickCount64() < end)
        {
            if (meanwhile) { meanwhile(); }
            pause(20);
            const bool now = inFront(rival, ours);
            if (now != front) { ++peace.swaps; front = now; }
            if (GetForegroundWindow() != focus) { ++peace.focusChanges; focus = GetForegroundWindow(); }
        }
        peace.rivalInFront = front;
        peace.cpu = program.cpuSeconds() - cpu;
        return peace;
    }

    void besideOthers(Program& program, const Expect& open)
    {
        const auto strip = program.window(Kind::Strip);
        if (!strip) { return; }
        RECT over = strip->frame;
        over.top += heightOf(over) / 3;
        over.right += 40;
        {
            // A program that is always on top too, comes later and lies over a part of the dock: the later one stays in front.
            Stranger rival(L"Always on top as well", over, WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, RGB(220, 120, 0));
            ShowWindow(rival.handle(), SW_SHOWNOACTIVATE);
            SetWindowPos(rival.handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            Peace peace = watch(program, rival.handle(), strip->handle, 6000);
            look(program, "dock-beside-rival", open);
            m_report.check(peace.swaps == 0 && peace.rivalInFront && peace.focusChanges == 0, "dock: leaves another window that is always on top alone",
                           print("%d swaps, the other one %s, %d changes of focus", peace.swaps, peace.rivalInFront ? "in front" : "behind", peace.focusChanges));
            // One that insists, twenty times a second: we must not answer, so the processor stays idle.
            peace = watch(program, rival.handle(), strip->handle, 4000, [&]
            {
                SetWindowPos(rival.handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            });
            m_report.check(peace.swaps == 0 && peace.focusChanges == 0, "dock: does not fight one that insists", print("%d swaps, %d changes of focus", peace.swaps, peace.focusChanges));
            m_report.note(print("    our program used %.0f ms of processor time in those 4 s", peace.cpu * 1000));
        }
        // An ordinary window in front must not cover the dock.
        m_wineDraws = false;
        const RECT work = primary().rcWork;
        Stranger ordinary(L"An ordinary window", work, WS_EX_TOOLWINDOW, RGB(200, 200, 210));
        ShowWindow(ordinary.handle(), SW_SHOW);
        front(ordinary.handle());
        look(program, "dock-over-ordinary", open);
        m_report.check(inFront(strip->handle, ordinary.handle()), "dock: stays in front of an ordinary window");
        m_report.check(GetForegroundWindow() == ordinary.handle(), "dock: leaves the keyboard to it");
    }

    /**
     * A borderless window over the whole main screen, as games and players have it. The dock gets out of its way without
     * taking the keyboard, and is in its place, on top and usable afterwards. Wine tells nobody of such windows, so there it is
     * only written down whether the dock was seen.
     */
    void behindFullScreen(Program& program, const std::string& state)
    {
        const auto kinds = state == "dock-folded" ? std::set<Kind> { Kind::Trigger } : std::set<Kind> { Kind::Strip, Kind::Bubble };
        const auto ours = program.window(*kinds.begin());
        if (!ours) { return; }
        constexpr COLORREF Green = RGB(10, 90, 40);
        m_wineDraws = false;
        {
            const RECT all = primary().rcMonitor;
            Stranger game(L"A game", all, 0, Green);
            ShowWindow(game.handle(), SW_SHOW);
            front(game.handle());
            QUERY_USER_NOTIFICATION_STATE told {};
            until([&] { return SUCCEEDED(SHQueryUserNotificationState(&told)) && told != QUNS_ACCEPTS_NOTIFICATIONS; }, 3000);
            const Peace peace = watch(program, game.handle(), ours->handle, 3000);
            const Picture picture = snap(state + "-full-screen");
            const auto seen = picture.at((ours->frame.left + ours->frame.right) / 2, (ours->frame.top + ours->frame.bottom) / 2);
            const bool covers = seen && *seen != Green;
            m_report.note(print("    %s: the dock is %s the full-screen window; Windows reports state %d", state.c_str(), covers ? "SEEN IN FRONT OF" : "not seen in front of", static_cast<int>(told)));
            if (!m_wine) { m_report.check(!covers, state + ": makes way for a full-screen window"); }
            m_report.check(peace.focusChanges == 0 && GetForegroundWindow() == game.handle(), state + ": a full-screen window keeps the keyboard");
            // It changes the mode as a game does, and gives it back.
            const auto list = someModes();
            if (list.size() > 1)
            {
                const Mode other = list[0] == m_native ? list[1] : list[0];
                if (switchTo(other, CDS_FULLSCREEN) == DISP_CHANGE_SUCCESSFUL)
                {
                    SetWindowPos(game.handle(), HWND_TOP, 0, 0, static_cast<int>(other.width), static_cast<int>(other.height), SWP_NOACTIVATE);
                    pause(1500);
                    snap(state + "-full-screen-" + print(other));
                    m_report.check(GetForegroundWindow() == game.handle(), state + ": and still has it after its own change of the mode");
                    switchBack();
                }
            }
        }
        look(program, state + "-after-full-screen", { kinds, state != "dock-folded" });
    }

    // ------------------------------------------------------------ a second monitor

    bool attach(const std::wstring& device, bool on, long x, long y, DWORD width, DWORD height)
    {
        const ScreenLock lock;
        if (ScreenLock::over()) { return false; }
        m_screensChanged = true;
        const std::array<long, 4> place { x, y, static_cast<long>(width), static_cast<long>(height) };
        return setDesktop(device, on ? place : std::array<long, 4> {}) && ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr) == DISP_CHANGE_SUCCESSFUL;
    }

    /** The monitors besides the main one, as names of their display devices. */
    static std::vector<std::wstring> others()
    {
        std::vector<std::wstring> names;
        DISPLAY_DEVICEW d {};
        d.cb = sizeof d;
        for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &d, 0); ++i)
        {
            if ((d.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && !(d.StateFlags & (DISPLAY_DEVICE_PRIMARY_DEVICE | DISPLAY_DEVICE_MIRRORING_DRIVER))) { names.push_back(d.DeviceName); }
        }
        return names;
    }

    /** Only with --displays: needs a second monitor, real or from a virtual driver. A third and fourth are taken off first. */
    void secondMonitor()
    {
        homeArrangement = Arrangement::read();
        if (!homeArrangement || !homeArrangement->isAccepted())
        {
            homeArrangement.reset();
            m_report.fail("two monitors: Windows does not say how they stand now, so it could not be put back");
            return;
        }
        if (others().empty())
        {
            const ScreenLock lock;
            if (ScreenLock::over()) { return; }
            SetDisplayConfig(0, nullptr, 0, nullptr, SDC_APPLY | SDC_TOPOLOGY_EXTEND); // What Win+P, Extend does.
            until([&] { return !others().empty(); }, 5000);
        }
        const std::vector<std::wstring> names = others();
        if (names.empty()) { m_report.skip("two monitors: there is no second one on the desktop"); return; }
        const std::wstring device = names.front();
        for (const std::wstring& name : names) { if (name != device) { attach(name, false, 0, 0, 0, 0); } }
        const auto wait = [](size_t count) { return until([&] { return monitors().size() == count; }); };
        if (!wait(2)) { m_report.skip("two monitors: Windows did not leave two on the desktop"); return; }

        // Its largest mode: there Windows recommends another scale, so the window meets two scales as well.
        Mode size { 1024, 768 };
        DEVMODEW mode {};
        mode.dmSize = sizeof mode;
        for (DWORD i = 0; EnumDisplaySettingsExW(device.c_str(), i, &mode, 0); ++i) { size = std::max(size, Mode { mode.dmPelsWidth, mode.dmPelsHeight }); }
        m_report.note("    the second monitor is " + narrow(device) + ", " + print(size));
        const struct { const char* name; long x, y; } places[] = {
            { "right", static_cast<long>(m_native.width), 0 }, { "left", -static_cast<long>(size.width), 200 }, { "above", 100, -static_cast<long>(size.height) } };

        Program program(m_file, m_profile);
        const Expect plain { { Kind::Main } };
        if (!begin(program, "full", plain, "two-full")) { return; }
        const HWND main = program.window(Kind::Main)->handle;
        for (const auto& place : places)
        {
            const std::string step = print("two-%s", place.name);
            if (!attach(device, true, place.x, place.y, size.width, size.height)) { m_report.skip(step + ": Windows refused the arrangement"); continue; }
            wait(2);
            settle(program);
            SetWindowPos(main, nullptr, static_cast<int>(place.x) + 60, static_cast<int>(place.y) + 40, 900, 620, SWP_NOZORDER | SWP_NOACTIVATE);
            look(program, step, plain);
            const RECT there = monitorOf(frameOf(main)).rcMonitor;
            m_report.check(there.left == place.x && there.top == place.y, step + ": the window is on the second monitor", print(there));
            m_report.note(print("    at %u dpi, the main screen has %u", GetDpiForWindow(main), GetDpiForSystem()));
            ShowWindow(main, SW_MAXIMIZE);
            look(program, step + "-maximised", plain);
            ShowWindow(main, SW_RESTORE);
            settle(program);
            const std::map<HWND, RECT> before = placesOf(program);
            attach(device, false, 0, 0, 0, 0); // Pulled out while the window is on it.
            wait(1);
            look(program, step + "-unplugged", plain);
            attach(device, true, place.x, place.y, size.width, size.height);
            wait(2);
            look(program, step + "-plugged-in", plain);
            checkHome(program, before, step + ": the window is back on its monitor");
        }
        quit(program, "two-full", true);

        Program docked(m_file, m_profile);
        const Expect open { { Kind::Strip, Kind::Bubble } };
        if (!begin(docked, "dock", open, "two-dock")) { return; }
        attach(device, false, 0, 0, 0, 0);
        wait(1);
        look(docked, "two-dock-unplugged", open);
        attach(device, true, static_cast<long>(m_native.width), 0, size.width, size.height);
        wait(2);
        look(docked, "two-dock-plugged-in", open);
        quit(docked, "two-dock", true);
    }

    Report& m_report;
    std::wstring m_file, m_profile;
    std::string m_only;
    bool m_displays = false, m_wine = false;
    bool m_wineDraws = true;           ///< Until the mode changes or a foreign window comes, Wine's pictures are right.
    bool m_screensChanged = false;     ///< Since the last time everything was calm.
    Mode m_native;
    Pages m_pages;
    Fingers m_fingers;
    int m_step = 0;
    std::map<Kind, POINT> m_corners;   ///< Distance of a dock window to the corner of the work area.
    std::map<Kind, POINT> m_strips;    ///< What is between the page and the window's right and lower edge.
};

/** Once, by whoever comes first: the end of the test, the time limit or Ctrl+C. Nothing changes the screens after it. */
void putBack()
{
    const ScreenLock lock;
    if (ScreenLock::over()) { return; }
    if (homeScale) { Scale::write(*homeScale); }
    homeMode.reset();
    restoreMode();
    if (homeArrangement && !homeArrangement->putBack())
    {
        fputs("The monitors could not be put back as they stood. Windows' display settings can do it.\n", stderr);
    }
    ScreenLock::end();
    if (taskbarIsHidden) { hideTaskbar(false); }
    if (!FindWindowW(L"Shell_TrayWnd", nullptr)) { Test::startExplorer(); }
}

} // namespace

int wmain(int count, wchar_t** values)
{
    std::vector<std::wstring> words(values + 1, values + count);
    const auto take = [&](const wchar_t* flag)
    {
        const auto at = std::ranges::find(words, flag);
        if (at == words.end()) { return false; }
        words.erase(at);
        return true;
    };
    const bool yes = take(L"--yes"), displays = take(L"--displays");
    std::string only;
    if (const auto at = std::ranges::find(words, L"--only"); at != words.end() && at + 1 != words.end())
    {
        only = narrow(*(at + 1));
        words.erase(at, at + 2);
    }
    if (const auto at = std::ranges::find(words, L"--screen"); at != words.end() && at + 1 != words.end())
    {
        unsigned width = 0, height = 0;
        if (swscanf((at + 1)->c_str(), L"%ux%u", &width, &height) == 2) { homeMode = Mode { width, height }; }
        words.erase(at, at + 2);
    }
    if (words.size() != 2 || !yes)
    {
        fputs("desktop-test <comms-hub.exe> <folder for pictures and report> --yes [--screen 1920x1080] [--displays] [--only modes,states,scales,windows,tray,explorer,dock,leaks]\n"
              "Changes the screen's resolution, restarts Explorer and moves the mouse. Save your work first; --yes says that you did.\n"
              "Its pictures show the whole desktop, with every window that is open on it: close what nobody else may see.\n"
              "--displays also switches monitors off and on. It works on a build machine only.\n", stderr);
        return 2;
    }
    wchar_t onBuildMachine[8] {};
    if (displays && (!GetEnvironmentVariableW(L"GITHUB_ACTIONS", onBuildMachine, 8) || wcscmp(onBuildMachine, L"true")))
    {
        fputs("--displays rearranges the monitors, so it runs on a build machine only (GITHUB_ACTIONS is not \"true\").\n", stderr);
        return 2;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t program[MAX_PATH] {}, folder[MAX_PATH] {};
    GetFullPathNameW(words[0].c_str(), MAX_PATH, program, nullptr);
    GetFullPathNameW(words[1].c_str(), MAX_PATH, folder, nullptr);
    CreateDirectoryW(folder, nullptr);
    if (GetFileAttributesW(program) == INVALID_FILE_ATTRIBUTES) { fputs("There is no such program.\n", stderr); return 2; }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ULONG_PTR drawing = 0;
    const Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&drawing, &input, nullptr);
    Report report(folder);
    std::atomic<bool> over = false;
    std::thread guard([&]
    {
        for (int i = 0; i < RunSeconds * 10 && !over; ++i) { Sleep(100); }
        if (over) { return; }
        report.fail(print("not done after %d minutes, stopped", RunSeconds / 60));
        putBack();
        report.end();
        ExitProcess(3); // The job object goes with us, and everything in it.
    });
    SetConsoleCtrlHandler([](DWORD) -> BOOL { putBack(); return FALSE; }, TRUE);
    {
        Test test(report, program, only, displays);
        test.run();
    }
    putBack();
    over = true;
    guard.join();
    const int code = report.end();
    Gdiplus::GdiplusShutdown(drawing);
    CoUninitialize();
    return code;
}
