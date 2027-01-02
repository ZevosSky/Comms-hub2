/**
 * @file desktop_test.cpp
 * @brief Drives the packed program on a real Windows desktop: resolutions, scales, snap, tray, Explorer, other windows on top, "Leave this page?",
 * and the settings as a screen reader presses them.
 *
 *     desktop-test <comms-hub.exe> <folder for pictures and report> --yes [--screen 1920x1080] [--only <group>,<group>]
 *     desktop-test <comms-hub.exe> <folder for pictures and report> --yes --displays      (only what needs two monitors)
 *
 * --only runs the named groups, in the order given (see Test::Groups). Each brings the program into the state it needs.
 * --screen is the mode the whole run starts from and returns to in between; build machines start with 1024x768.
 * --pictures-in-log prints small pictures as text at the end, for whoever sees only the log (see Album).
 * --displays switches monitors off and on and writes their places down in Windows. It refuses to run anywhere but on a build
 * machine. How the monitors stood is put back at the end, as is everything else, also after a time limit or Ctrl+C.
 *
 * The program under test is started as a user starts it, with a profile folder of its own, and is only looked at from the
 * outside. Its pages come from a small server in here: they draw a border of one real pixel and report their size, so a page
 * that does not fill its frame shows in the picture and in the numbers. After every step the same things are checked
 * for every window (see Test::look). It changes the screen's mode and restarts Explorer, so it asks for --yes and is meant for
 * a build machine. Its pictures show the whole desktop, whatever else is open there. Everything it starts lives in one job
 * object and ends with it.
 *
 * THE LINES. PASS, FAIL and SKIP count. NOTE is for whoever reads on. SLOW: it came, but late, which is no fault on a build
 * machine. SAYS: what settles a question about Windows that nobody can answer elsewhere, and what the answer means.
 * After a FAIL come the windows' measures, their moves in order, and what Qt and the program said themselves.
 * "Edge's main process ended by itself" is a fault of Edge's. Nobody in here ends it, and its dump is in the profile folder, which is deleted.
 */
#include "Report.h"
#include "Witness.h"

#include <oleauto.h>
#include <psapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uiautomation.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

using namespace desk;
using desk::nameOf;                     // Both get more kinds of things to name here.
using desk::print;

constexpr int RunSeconds = 16 * 60;     ///< Everything is ended and put back after this, whatever hangs.
constexpr int StepMs = 30000;           ///< The longest wait for one thing to happen. Build machines can be very slow.
constexpr int SlowMs = 5000;            ///< What takes longer is written down.
constexpr int CalmMs = 500;             ///< Nothing has moved for this long: the step is over.
constexpr int ScreenCalmMs = 2000;      ///< The same after a change of the screens: the program waits 1.5 s before windows go home.
constexpr int LateMs = 15000;           ///< The longest wait for a page that says nothing about its new size.
constexpr int Rounds = 6;               ///< Of the same change, for the search for leaks.
constexpr int QuitMs = 40000;           ///< The program ends itself by force 8 s after everything has been saved.
constexpr int MostTold = 20;            ///< Steps whose whole story is printed.
constexpr UINT TrayMessage = WM_APP + 101; ///< Qt's own (qwindowssystemtrayicon.cpp in 6.10.1 and 6.11.2).
constexpr COLORREF Border = RGB(255, 0, 255);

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

// ---------------------------------------------------------------- the pages' server

struct Said
{
    int width = 0, height = 0;    ///< The page's size in real pixels.
    double ratio = 0;
    int ownWidth = 0, ownHeight = 0; ///< In the page's own units.
    bool visible = false, focus = false;
    ULONGLONG when = 0;
    int times = 0;                ///< How often it has said something.
    double born = 0;              ///< Another number for every page that is loaded.
    bool holds = false;           ///< It objects to being left, as with a form that is half filled in.
    bool clicked = false;         ///< Somebody clicked in it, or typed. Without that Edge lets it go however it objects.
    int clicks = 0, keys = 0;     ///< Only the plain pages count them.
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
    ULONGLONG firstAsked() { const std::lock_guard lock(m_mutex); return m_firstAsked; } ///< When the browser first asked for a page. 0: not yet.
    /** When the browser asked for the page that wants a password, one entry for each time. */
    std::vector<ULONGLONG> lockedAsked() { const std::lock_guard lock(m_mutex); return m_lockedAsked; }
    void forget() { const std::lock_guard lock(m_mutex); m_said.clear(); m_orders.clear(); m_firstAsked = 0; }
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
    const answer = await fetch("/say?" + new URLSearchParams({ n: name, w: width, h: height, ratio: devicePixelRatio, iw: innerWidth, ih: innerHeight,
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

    /**
     * Nothing but one colour, "c". At "hang" it says so, as a page that holds, and then hears and draws nothing for four seconds. With "busy" it is
     * one as large services have them: long scripts when it is shown and in its first frames, and much to lay out and to paint, all in that colour.
     */
    static constexpr char Plain[] = R"html(<!doctype html><meta charset="utf-8"><title>Plain</title>
<script>
"use strict";
const asked = new URLSearchParams(location.search), name = asked.get("n");
document.title = "Plain " + name;
document.documentElement.style.background = "#" + asked.get("c");
let clicks = 0, keys = 0;
addEventListener("pointerdown", () => { ++clicks; });
addEventListener("keydown", () => { ++keys; });
const work = ms => { for (const end = performance.now() + ms; performance.now() < end;) { } };
const fill = () => {
  const look = document.createElement("style"), colour = document.documentElement.style.background;
  look.textContent = `body{margin:0;overflow:hidden;color:${colour};font:13px sans-serif}.wide i{width:82px}
    i{display:inline-block;width:80px;margin:1px;padding:2px;border-radius:5px;
      background:linear-gradient(${colour},${colour});box-shadow:0 0 9px ${colour}}`;
  document.head.append(look);
  document.body.innerHTML = Array.from({ length: 2000 }, (_, i) => `<i>word ${i}</i>`).join("");
  document.addEventListener("visibilitychange", () => {
    if (document.visibilityState !== "visible") { return; }
    work(80);
    let left = 2;
    const next = () => { document.body.classList.toggle("wide"); work(30); if (--left > 0) { requestAnimationFrame(next); } };
    requestAnimationFrame(next);
  });
};
if (asked.has("busy")) { addEventListener("DOMContentLoaded", fill); }
const say = async holds => (await fetch("/say?" + new URLSearchParams({ n: name, holds, clicks, keys,
  visible: document.visibilityState === "visible" ? 1 : 0, focus: document.hasFocus() ? 1 : 0 }), { cache: "no-store" })).text();
const tick = async () => {
  try {
    if (await say(0) === "hang") {
      await say(1);
      work(4000);
    }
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
            const bool isLocked = target.starts_with("GET /locked?"); // Nobody has the password. The page is what comes after a no.
            std::string body;
            if (target.starts_with("GET /page?"))
            {
                body = Html;
                const std::lock_guard lock(m_mutex);
                if (!m_firstAsked) { m_firstAsked = GetTickCount64(); }
            }
            else if (target.starts_with("GET /plain?") || isLocked) { body = Plain; }
            else if (target.starts_with("GET /say?")) { body = hear(target.substr(9)); }
            if (isLocked)
            {
                const std::lock_guard lock(m_mutex);
                m_lockedAsked.push_back(GetTickCount64());
            }
            const std::string status = isLocked ? "401 Unauthorized\r\nWWW-Authenticate: Basic realm=\"test\"" : "200 OK";
            const std::string answer = "HTTP/1.1 " + status
                + "\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: "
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
        const auto number = [&](const char* key) { return std::atoi(value(query, key).c_str()); };
        m_said[name] = { number("w"), number("h"), std::atof(value(query, "ratio").c_str()), number("iw"), number("ih"), number("visible") == 1, number("focus") == 1,
                         GetTickCount64(), m_said[name].times + 1, std::atof(value(query, "born").c_str()), number("holds") == 1, number("clicked") == 1,
                         number("clicks"), number("keys") };
        return std::exchange(m_orders[name], {});
    }

    SOCKET m_listener = INVALID_SOCKET;
    int m_port = 0;
    std::mutex m_mutex;
    std::map<std::string, Said> m_said;
    std::map<std::string, std::string> m_orders;
    ULONGLONG m_firstAsked = 0;
    std::vector<ULONGLONG> m_lockedAsked;
    std::thread m_thread;
};

// ---------------------------------------------------------------- the screen

bool isBorder(COLORREF c)
{
    return std::abs(GetRValue(c) - GetRValue(Border)) < 24 && GetGValue(c) < 48 && std::abs(GetBValue(c) - GetBValue(Border)) < 24;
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

enum class Kind { Main, Strip, Bubble, Trigger, Popup, Dialog, Question, Film, Menu, Other };
const char* nameOf(Kind kind)
{
    static constexpr const char* Names[] = { "main window", "dock strip", "dock page", "folded dock", "pop-out", "dialog", "question", "page in full screen", "menu", "other window" };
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

struct Counts { DWORD gdi = 0, user = 0, handles = 0; SIZE_T kilobytes = 0, allKilobytes = 0; int processes = 0; };

class Program
{
public:
    Program(std::wstring file, std::wstring profile, const std::wstring& log) : m_file(std::move(file)), m_profile(std::move(profile)), m_words(log)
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
        const HANDLE log = m_words.open();
        m_process = launch(log);
        if (log) { CloseHandle(log); }
        m_id = m_process ? GetProcessId(m_process) : 0;
        return m_process != nullptr;
    }
    /** What a click on the shortcut does while the program runs. */
    bool startAgain()
    {
        const HANDLE second = launch(nullptr);
        if (!second) { return false; }
        const bool ended = until([&] { return WaitForSingleObject(second, 0) == WAIT_OBJECT_0; });
        CloseHandle(second);
        return ended;
    }

    HANDLE process() const { return m_process; }
    DWORD id() const { return m_id; }
    HANDLE job() const { return m_job; }
    Words& words() { return m_words; }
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
            if (classOf(handle).find("QWindowPopup") != std::string::npos) { w.kind = Kind::Menu; } // Menus and lists, in every version of Qt.
            else if (starts(L"Comms Hub Dock Trigger")) { w.kind = Kind::Trigger; }
            else if (starts(L"Comms Hub Dock")) { w.kind = Kind::Strip; }
            else if (w.title == L"Comms Hub")
            {
                // Its questions are called the same, but they belong to a window.
                w.kind = GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_TOOLWINDOW ? Kind::Bubble : GetWindow(handle, GW_OWNER) ? Kind::Question : Kind::Main;
            }
            else if (starts(L"Page main") || starts(L"Sign in - ")) { w.kind = Kind::Question; } // What the page asks is called after its app.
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
    HANDLE launch(HANDLE log) const
    {
        std::wstring line = L"\"" + m_file + L"\" --profile-dir \"" + m_profile + L"\"";
        STARTUPINFOW startup {};
        startup.cb = sizeof startup;
        if (log)
        {
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdOutput = startup.hStdError = log;
        }
        Words::ask();
        PROCESS_INFORMATION made {};
        if (!CreateProcessW(m_file.c_str(), line.data(), nullptr, nullptr, log != nullptr, CREATE_SUSPENDED, nullptr, nullptr, &startup, &made)) { return nullptr; }
        AssignProcessToJobObject(m_job, made.hProcess);
        AllowSetForegroundWindow(made.dwProcessId);
        ResumeThread(made.hThread);
        CloseHandle(made.hThread);
        return made.hProcess;
    }

    std::wstring m_file, m_profile;
    Words m_words;
    HANDLE m_job = nullptr, m_process = nullptr;
    DWORD m_id = 0;
};

/** The engine's window inside one of ours, if it is shown. */
HWND pageIn(HWND window)
{
    HWND found = nullptr;
    EnumChildWindows(window, [](HWND child, LPARAM to) -> BOOL
    {
        if (!classOf(child).starts_with("Chrome_WidgetWin_") || !IsWindowVisible(child)) { return TRUE; } // The outermost comes first.
        *reinterpret_cast<HWND*>(to) = child;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

/** All of them that are shown, the one on top first. More than one while one gives way to another. */
std::vector<HWND> pagesIn(HWND window)
{
    std::vector<HWND> found;
    EnumChildWindows(window, [](HWND child, LPARAM to) -> BOOL
    {
        const bool isPage = classOf(child).starts_with("Chrome_WidgetWin_") && !classOf(GetParent(child)).starts_with("Chrome_WidgetWin_");
        if (isPage && IsWindowVisible(child)) { reinterpret_cast<std::vector<HWND>*>(to)->push_back(child); }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

// ---------------------------------------------------------------- hands

void button(DWORD flag)
{
    INPUT input {};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = flag;
    SendInput(1, &input, sizeof input);
}

/** `moves` false: the pointer is there already, and this is the second click of two. */
void click(long x, long y, bool moves = true)
{
    POINT at {};
    int calm = 0;
    for (int tries = 0; moves && calm < 3 && tries < 20; ++tries)    // Under Wine the pointer jumps back once now and then.
    {
        if (!GetCursorPos(&at) || at.x != x || at.y != y) { SetCursorPos(x, y); calm = 0; }
        else { ++calm; }
        pause(40);
    }
    button(MOUSEEVENTF_LEFTDOWN);
    pause(60);
    button(MOUSEEVENTF_LEFTUP);
}

/** As a hand does it: with the way in between, and a moment at its end. */
void drag(POINT from, POINT to)
{
    constexpr int Steps = 20;
    const auto moveTo = [](long x, long y)
    {
        const long width = std::max(1, GetSystemMetrics(SM_CXSCREEN) - 1), height = std::max(1, GetSystemMetrics(SM_CYSCREEN) - 1);
        INPUT input {};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
        input.mi.dx = x * 65535 / width;
        input.mi.dy = y * 65535 / height;
        SendInput(1, &input, sizeof input);
        pause(25);
    };
    moveTo(from.x, from.y);
    button(MOUSEEVENTF_LEFTDOWN);
    for (int i = 1; i <= Steps; ++i) { moveTo(from.x + (to.x - from.x) * i / Steps, from.y + (to.y - from.y) * i / Steps); }
    pause(400);
    button(MOUSEEVENTF_LEFTUP);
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

/** Whether the engine has made any window yet, seen or not: the page is there from then on, if only empty. */
bool hasAnyPage(DWORD process)
{
    struct Search { DWORD id; bool found; } search { process, false };
    const auto look = [](HWND top, LPARAM to) -> BOOL
    {
        auto& s = *reinterpret_cast<Search*>(to);
        if (processOf(top) != s.id) { return TRUE; }
        EnumChildWindows(top, [](HWND child, LPARAM in) -> BOOL
        {
            if (!classOf(child).starts_with("Chrome_WidgetWin_")) { return TRUE; }
            reinterpret_cast<Search*>(in)->found = true;
            return FALSE;
        }, to);
        return s.found ? FALSE : TRUE;
    };
    EnumWindows(look, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

/** Lets go of what COM has handed out. */
struct Release { void operator()(IUnknown* one) const { if (one) { one->Release(); } } };
template <typename Kind> using Held = std::unique_ptr<Kind, Release>;

/** Finds buttons by the name a screen reader would say. Clicks them with the mouse, or presses them as a screen reader does. */
class Fingers
{
public:
    Fingers() { CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_automation)); }
    ~Fingers() { if (m_automation) { m_automation->Release(); } }
    Fingers(const Fingers&) = delete;
    Fingers& operator=(const Fingers&) = delete;

    std::optional<RECT> find(HWND window, const wchar_t* name) const
    {
        const auto one = element(window, name);
        RECT r {};
        if (one && SUCCEEDED(one->get_CurrentBoundingRectangle(&r)) && !IsRectEmpty(&r)) { return r; }
        return {};
    }

    /** What Narrator, NVDA and Voice Access can ask of a control. */
    enum class Way { Invoke, Toggle, Select };
    /** False: there is no such control, or it knows no such way. */
    bool press(HWND window, const wchar_t* name, Way way) const
    {
        const auto one = element(window, name);
        if (!one) { return false; }
        switch (way)
        {
        case Way::Invoke: { const auto can = pattern<IUIAutomationInvokePattern>(*one, UIA_InvokePatternId); return can && SUCCEEDED(can->Invoke()); }
        case Way::Toggle: { const auto can = pattern<IUIAutomationTogglePattern>(*one, UIA_TogglePatternId); return can && SUCCEEDED(can->Toggle()); }
        case Way::Select: { const auto can = pattern<IUIAutomationSelectionItemPattern>(*one, UIA_SelectionItemPatternId); return can && SUCCEEDED(can->Select()); }
        }
        return false;
    }
    /** How it says that it stands: "on", "off", "chosen", "not chosen", each perhaps with ", disabled". Empty: there is none. */
    std::string stateOf(HWND window, const wchar_t* name) const
    {
        const auto one = element(window, name);
        if (!one) { return {}; }
        std::string state = "no state";
        BOOL chosen = FALSE, enabled = TRUE;
        ToggleState on = ToggleState_Off;
        // One of several has both ways.
        if (const auto item = pattern<IUIAutomationSelectionItemPattern>(*one, UIA_SelectionItemPatternId); item && SUCCEEDED(item->get_CurrentIsSelected(&chosen))) { state = chosen ? "chosen" : "not chosen"; }
        else if (const auto turns = pattern<IUIAutomationTogglePattern>(*one, UIA_TogglePatternId); turns && SUCCEEDED(turns->get_CurrentToggleState(&on))) { state = on == ToggleState_On ? "on" : "off"; }
        if (SUCCEEDED(one->get_CurrentIsEnabled(&enabled)) && !enabled) { state += ", disabled"; }
        return state;
    }
    /** What there is instead, for a button that was not found. */
    std::string names(HWND window) const
    {
        if (!m_automation) { return "Windows' UI Automation is not there"; }
        std::string all;
        IUIAutomationElement* root = nullptr;
        IUIAutomationCondition* any = nullptr;
        IUIAutomationElementArray* found = nullptr;
        int length = 0, named = 0;
        if (SUCCEEDED(m_automation->ElementFromHandle(window, &root)) && root && SUCCEEDED(m_automation->CreateTrueCondition(&any)) && any
            && SUCCEEDED(root->FindAll(TreeScope_Descendants, any, &found)) && found)
        {
            found->get_Length(&length);
            for (int i = 0; i < length && named < 60; ++i)
            {
                IUIAutomationElement* one = nullptr;
                if (FAILED(found->GetElement(i, &one)) || !one) { continue; }
                BSTR name = nullptr;
                if (SUCCEEDED(one->get_CurrentName(&name)) && name && *name) { all += (named++ ? ", '" : "'") + narrow(std::wstring(name).substr(0, 60)) + "'"; }
                SysFreeString(name);
                one->Release();
            }
        }
        if (found) { found->Release(); }
        if (any) { any->Release(); }
        if (root) { root->Release(); }
        return print("%d elements with these names: ", length) + (all.empty() ? "none" : all);
    }
    /** For what the mouse cannot reach, such as a row of the settings that is scrolled out of sight. */
    bool invoke(HWND window, const wchar_t* name) const
    {
        const auto once = [&]
        {
            bool done = false;
            IUIAutomationElement *root = nullptr, *element = nullptr;
            IUIAutomationCondition* condition = nullptr;
            IUIAutomationInvokePattern* pattern = nullptr;
            VARIANT value;
            VariantInit(&value);
            value.vt = VT_BSTR;
            value.bstrVal = SysAllocString(name);
            if (SUCCEEDED(m_automation->ElementFromHandle(window, &root)) && root
                && SUCCEEDED(m_automation->CreatePropertyCondition(UIA_NamePropertyId, value, &condition)) && condition
                && SUCCEEDED(root->FindFirst(TreeScope_Descendants, condition, &element)) && element
                && SUCCEEDED(element->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(&pattern))) && pattern) { done = SUCCEEDED(pattern->Invoke()); }
            VariantClear(&value);
            if (pattern) { pattern->Release(); }
            if (element) { element->Release(); }
            if (condition) { condition->Release(); }
            if (root) { root->Release(); }
            return done;
        };
        return m_automation && until(once, 8000);
    }
    bool click(HWND window, const wchar_t* name) const
    {
        std::optional<RECT> place;
        if (!until([&] { place = find(window, name); return place.has_value(); }, 8000)) { return false; }
        ::click((place->left + place->right) / 2, (place->top + place->bottom) / 2);
        return true;
    }

private:
    Held<IUIAutomationElement> element(HWND window, const wchar_t* name) const
    {
        if (!m_automation) { return {}; }
        IUIAutomationElement* root = nullptr;
        IUIAutomationCondition* condition = nullptr;
        IUIAutomationElementArray* all = nullptr;
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocString(name);
        if (SUCCEEDED(m_automation->ElementFromHandle(window, &root)) && root
            && SUCCEEDED(m_automation->CreatePropertyCondition(UIA_NamePropertyId, value, &condition)) && condition)
        {
            root->FindAll(TreeScope_Descendants, condition, &all);
        }
        // Windows adds some of its own to a window, such as the menu "System". They are the second choice.
        Held<IUIAutomationElement> found;
        bool isOurs = false;
        int length = 0;
        if (all) { all->get_Length(&length); }
        for (int i = 0; i < length && !isOurs; ++i)
        {
            IUIAutomationElement* one = nullptr;
            if (FAILED(all->GetElement(i, &one)) || !one) { continue; }
            BSTR from = nullptr;
            isOurs = SUCCEEDED(one->get_CurrentFrameworkId(&from)) && from && wcscmp(from, L"Qt") == 0;
            SysFreeString(from);
            if (isOurs || !found) { found.reset(one); }
            else { one->Release(); }
        }
        if (all) { all->Release(); }
        VariantClear(&value);
        if (condition) { condition->Release(); }
        if (root) { root->Release(); }
        return found;
    }
    template <typename Pattern> static Held<Pattern> pattern(IUIAutomationElement& control, PATTERNID id)
    {
        Pattern* found = nullptr;
        control.GetCurrentPatternAs(id, IID_PPV_ARGS(&found));
        return Held<Pattern>(found);
    }

    IUIAutomation* m_automation = nullptr;
};

/** Hears which of several was chosen, as a screen reader is told of it. Windows wants a thread for that which does nothing else. */
class Ear
{
public:
    explicit Ear(HWND window) : m_thread([this, window] { listen(window); }) { until([this] { return m_isSet.load(); }, 10000); }
    ~Ear()
    {
        SetEvent(m_over);
        m_thread.join();
        CloseHandle(m_over);
    }
    Ear(const Ear&) = delete;
    Ear& operator=(const Ear&) = delete;

    bool isListening() const { return m_isListening; }
    bool hasHeard(const std::wstring& name) const { return m_heard->has(name); }

private:
    class Names
    {
    public:
        void add(const std::wstring& name) { const std::lock_guard lock(m_mutex); m_names.insert(name); }
        bool has(const std::wstring& name) const { const std::lock_guard lock(m_mutex); return m_names.contains(name); }

    private:
        mutable std::mutex m_mutex;
        std::set<std::wstring> m_names;
    };

    class Handler final : public IUIAutomationEventHandler
    {
    public:
        explicit Handler(std::shared_ptr<Names> heard) : m_heard(std::move(heard)) {}
        ULONG STDMETHODCALLTYPE AddRef() override { return ++m_count; }
        ULONG STDMETHODCALLTYPE Release() override
        {
            const ULONG left = --m_count;
            if (left == 0) { delete this; }
            return left;
        }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID wanted, void** found) override
        {
            if (!found) { return E_POINTER; }
            const bool isOurs = wanted == __uuidof(IUnknown) || wanted == __uuidof(IUIAutomationEventHandler);
            *found = isOurs ? static_cast<IUIAutomationEventHandler*>(this) : nullptr;
            if (isOurs) { AddRef(); }
            return isOurs ? S_OK : E_NOINTERFACE;
        }
        HRESULT STDMETHODCALLTYPE HandleAutomationEvent(IUIAutomationElement* sender, EVENTID) override
        {
            BSTR name = nullptr;
            if (sender && SUCCEEDED(sender->get_CachedName(&name)) && name) { m_heard->add(name); }
            SysFreeString(name);
            return S_OK;
        }

    private:
        std::atomic<ULONG> m_count { 1 };
        std::shared_ptr<Names> m_heard;                     ///< One that comes late may find nobody else.
    };

    void listen(HWND window)
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            IUIAutomation* made = nullptr;
            IUIAutomationElement* top = nullptr;
            IUIAutomationCacheRequest* names = nullptr;
            CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&made));
            const Held<IUIAutomation> automation(made);
            if (automation) { automation->ElementFromHandle(window, &top); }
            const Held<IUIAutomationElement> root(top);
            if (automation) { automation->CreateCacheRequest(&names); }
            const Held<IUIAutomationCacheRequest> withName(names);
            const Held<Handler> handler(new Handler(m_heard));
            constexpr auto Everything = static_cast<TreeScope>(TreeScope_Element | TreeScope_Children | TreeScope_Descendants);
            m_isListening = root && withName && SUCCEEDED(withName->AddProperty(UIA_NamePropertyId))
                && SUCCEEDED(automation->AddAutomationEventHandler(UIA_SelectionItem_ElementSelectedEventId, root.get(), Everything, withName.get(), handler.get()));
            m_isSet = true;
            WaitForSingleObject(m_over, INFINITE);
            if (m_isListening) { automation->RemoveAutomationEventHandler(UIA_SelectionItem_ElementSelectedEventId, root.get(), handler.get()); }
        }
        CoUninitialize();
    }

    const std::shared_ptr<Names> m_heard = std::make_shared<Names>();
    const HANDLE m_over = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::atomic<bool> m_isSet { false };
    std::atomic<bool> m_isListening { false };
    std::thread m_thread;                                   ///< The last: it uses the others.
};

/** A plain window of the test itself, as another program would have it. */
class Stranger
{
public:
    Stranger(const wchar_t* title, const RECT& r, DWORD exStyle, COLORREF colour, DWORD style = WS_POPUP) : m_brush(CreateSolidBrush(colour))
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
        m_window = CreateWindowExW(exStyle, L"CommsHubDesktopTest", title, style, r.left, r.top, widthOf(r), heightOf(r), nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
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
    /** The parts of the test. Each stands alone: it finds the program at rest in the mode it needs, or starts it. */
    struct Group { const char* name; void (Test::*run)(); };
    static const std::vector<Group>& groups()
    {
        static const std::vector<Group> All {
            { "start", &Test::start }, { "first-pictures", &Test::firstPictures }, { "title-bar", &Test::titleBar }, { "flashes", &Test::flashes },
            { "modes", &Test::everyMode },
            { "states", &Test::states }, { "maximised", &Test::maximised }, { "scales", &Test::everyScale }, { "film", &Test::film },
            { "leaving", &Test::leaving }, { "popout", &Test::popout }, { "dialog", &Test::dialog }, { "access", &Test::access },
            { "tray", &Test::toTray },
            { "explorer", &Test::withoutExplorer }, { "leaks", &Test::fullLeaks }, { "quit", &Test::quitting }, { "dock", &Test::dock }, { "dock-modes", &Test::dockModes },
            { "dock-scales", &Test::dockScales }, { "dock-folded", &Test::dockFolded }, { "dock-leaks", &Test::dockLeaks } };
        return All;
    }
    static const Group* groupCalled(const std::string& name)
    {
        const auto found = std::ranges::find_if(groups(), [&](const Group& one) { return name == one.name; });
        return found == groups().end() ? nullptr : &*found;
    }

    Test(Report& report, std::wstring program, bool displays) : m_report(report), m_file(std::move(program)), m_displays(displays)
    {
        m_wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
        wchar_t folder[MAX_PATH] {};
        GetTempPathW(MAX_PATH, folder);
        m_profile = std::wstring(folder) + L"comms-hub-desktop-test-" + std::to_wstring(GetCurrentProcessId());
    }

    /** These groups in this order, or all of them. */
    void run(const std::vector<std::string>& wanted)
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
        std::vector<const Group*> list;
        for (const std::string& name : wanted) { list.push_back(groupCalled(name)); }
        if (wanted.empty()) { for (const Group& one : groups()) { list.push_back(&one); } }
        for (const Group* const group : list)
        {
            const ULONGLONG start = GetTickCount64();
            m_report.note(print("== %s", group->name));
            (this->*group->run)();
            tidy();
            m_report.note(print("== %s took %.0f s", group->name, static_cast<double>(GetTickCount64() - start) / 1000.0));
        }
        endSession();
    }

private:
    static constexpr struct { int x, y, width, height; } Saved { 60, 40, 900, 620 }; ///< The main window's place in the settings.

    struct Expect
    {
        std::set<Kind> windows;          ///< Exactly these are shown.
        bool page = true;                ///< A page is on screen in each of them that can have one.
        bool corner = true;              ///< The dock sits where it sat, seen from the work area's corner.
    };

    // ------------------------------------------------------------ the running program

    static constexpr const char* Full = "full";
    static constexpr const char* Dock = "dock";
    static Expect plain() { return { { Kind::Main } }; }
    static Expect open() { return { { Kind::Strip, Kind::Bubble } }; }
    static Expect folded() { return { { Kind::Trigger }, false }; }

    /** The program at rest in the mode that a group needs. Null when it does not start, which has been reported then. */
    Program* session(const char* mode)
    {
        if (m_program && (m_mode != mode || !m_program->alive())) { endSession(); }
        if (!m_program && !begin(mode, mode == std::string(Full) ? plain() : open(), mode)) { endSession(); return nullptr; }
        if (m_mode == Full)
        {
            front(mainWindow());
            m_place = placeOf(mainWindow());
        }
        return m_program.get();
    }
    HWND mainWindow() const
    {
        const auto w = m_program ? m_program->window(Kind::Main) : std::nullopt;
        return w ? w->handle : nullptr;
    }

    /** Ends the program as installers do. A group that ends it itself has left none. */
    void endSession()
    {
        if (!m_program) { return; }
        if (m_program->alive()) { postQuit(); }
        waitForEnd(m_mode);
    }

    /** What a group left behind must not become the next one's failure. */
    void tidy()
    {
        if (!(currentMode() == m_native)) { switchBack(); }
        if (homeScale && Scale::read() && Scale::read()->current != *homeScale) { Scale::write(*homeScale); m_screensChanged = true; }
        if (!m_program || !m_program->alive()) { return; }
        for (const Window& w : m_program->windows())
        {
            if (w.kind == Kind::Film) { front(w.handle); press({ VK_ESCAPE }); }
            if (w.kind == Kind::Popup || w.kind == Kind::Dialog || w.kind == Kind::Question || w.kind == Kind::Menu) { PostMessageW(w.handle, WM_CLOSE, 0, 0); }
        }
        if (m_mode == Full)
        {
            if (!mainWindow()) { m_program->startAgain(); m_program->waitFor(Kind::Main); }
            const HWND main = mainWindow();
            if (!main) { return; }
            if (IsIconic(main) || IsZoomed(main)) { ShowWindow(main, SW_RESTORE); }
            settle();
            if (!IsRectEmpty(&m_place) && !same(m_place, placeOf(main)))
            {
                SetWindowPos(main, nullptr, m_place.left, m_place.top, widthOf(m_place), heightOf(m_place), SWP_NOZORDER | SWP_NOACTIVATE);
                settle();
            }
        }
        else if (const auto trigger = m_program->window(Kind::Trigger))
        {
            click((trigger->frame.left + trigger->frame.right) / 2, (trigger->frame.top + trigger->frame.bottom) / 2);
            m_program->waitFor(Kind::Bubble);
            settle();
        }
        else { settle(); }
    }

    // ------------------------------------------------------------ what went wrong

    /** Waits for something that has to come. Late is written down, and only never is a failure. `instead` says what is there then. */
    bool comes(const std::string& what, const std::function<bool()>& isThere, const std::function<std::string()>& instead = {})
    {
        const ULONGLONG start = GetTickCount64();
        const bool came = until(isThere);
        const ULONGLONG took = GetTickCount64() - start;
        if (came && took > SlowMs) { m_report.slow(what, took); }
        return check(came, what, !came && instead ? instead() : std::string());
    }

    /** A check with a picture and the whole story when it fails. */
    bool check(bool good, const std::string& what, const std::string& detail = {})
    {
        if (!m_report.check(good, what, detail)) { tell(what, snap("failed")); }
        return good;
    }

    static std::string inFrontIs() { return "in front is " + nameOf(GetForegroundWindow()); }

    void newStep()
    {
        m_diary.mark();
        if (!m_program) { return; }
        checkBrowser();
        m_program->words().mark();
    }

    /** Nobody in here ends the browser. The program opens its pages anew when that breaks, so no picture shows it, and only its log says so. */
    void checkBrowser()
    {
        for (const std::string& one : m_program->words().sinceMark())
        {
            if (const size_t at = one.find("Edge's main process ended by itself"); at != std::string::npos) { m_report.fail(m_mode + ": " + one.substr(at)); }
        }
    }

    void printed(const char* what, const std::vector<std::string>& lines, size_t first, size_t last)
    {
        for (size_t i = 0; i < lines.size(); ++i)
        {
            if (i == first && lines.size() > first + last) { m_report.note(print("        ... %zu more ...", lines.size() - first - last)); i = lines.size() - last; }
            m_report.note(print("      %s: ", what) + lines[i].substr(0, 420));
        }
    }

    void tell(const std::string& step, const Picture& picture)
    {
        m_report.show(step.substr(0, 80), picture, Album::Why::Failed);
        if (!m_program || !m_program->alive()) { return; }
        const MONITORINFO monitor = primary();
        m_report.note(print("      screen %s, work area %s", print(monitor.rcMonitor).c_str(), print(monitor.rcWork).c_str()));
        for (const Window& w : m_program->windows())
        {
            if (w.kind == Kind::Other) { continue; }
            m_report.note(print("      %s: ", nameOf(w.kind)) + measuresOf(w.handle));
            if (const HWND page = pageIn(w.handle))
            {
                m_report.note(print("        its page: %s in a frame of %s", print(placeOf(page)).c_str(), print(placeOf(GetParent(page))).c_str()));
            }
        }
        if (m_told++ >= MostTold) { return; }
        printed("moves", m_diary.sinceMark(), 12, 24);
        printed("says", m_program->words().sinceMark(), 12, 28);
        newStep();
    }

    // ------------------------------------------------------------ looking

    /** Waits until nothing moves and the pages have caught up. Returns the time it took. */
    int settle()
    {
        const ULONGLONG start = GetTickCount64();
        const ULONGLONG calmMs = std::exchange(m_screensChanged, false) ? ScreenCalmMs : CalmMs;
        std::string before;
        ULONGLONG since = start;
        std::map<std::string, int> times;                   // How often each page had spoken when things became calm.
        until([&]
        {
            std::string now;
            bool caughtUp = true, hasSaid = true;
            for (const Window& w : m_program->windows())
            {
                now += print("%p ", static_cast<void*>(w.handle)) + print(w.frame);
                const HWND page = w.minimised ? nullptr : pageIn(w.handle);
                if (!page) { continue; }
                RECT r;
                GetWindowRect(page, &r);
                const std::string name = w.kind == Kind::Popup ? "popup" : "main";
                const Said said = m_pages.last(name);
                now += " " + print(r) + print(" %dx%d;", said.width, said.height);
                caughtUp = caughtUp && said.width == widthOf(r) && said.height == heightOf(r);
                // A page that has said the same wrong size eight times is not late.
                hasSaid = hasSaid && said.times >= times.try_emplace(name, said.times).first->second + 8;
            }
            if (now != before) { before = now; since = GetTickCount64(); times.clear(); }
            const ULONGLONG calm = GetTickCount64() - since;
            return calm > calmMs && (caughtUp || hasSaid || calm > LateMs);
        });
        const ULONGLONG took = since - start;
        if (took > SlowMs) { m_report.slow("until nothing moves", took); }
        return static_cast<int>(took);
    }

    Picture snap(const std::string& step)
    {
        // What somebody who sees only the log should have seen.
        static const std::set<std::string> Chosen { "start-maximised", "maximised", "full-scale-150", "maximised-scale-150", "film-at once", "popout", "dialog",
                                                    "title-bar-light", "title-bar-dark", "title-bar-switched-light", "title-bar-switched-dark", "snapped-quarter-at-150",
                                                    "tray-menu", "quit-question", "dock", "dock-folded", "dock-open-scale-150", "two-right", "two-right-maximised" };
        Picture picture = photograph();
        save(picture, m_report.folder() + wide(print("\\%02d-", ++m_step) + step + ".png"));
        if (Chosen.contains(step)) { m_report.show(step, picture, Album::Why::Chosen); }
        return picture;
    }

    /** Takes the picture and checks everything that has to be true in every state. */
    void look(const std::string& step, const Expect& expect)
    {
        Program& program = *m_program;
        const int took = settle();
        Picture picture = snap(step);
        if (!program.alive()) { m_report.fail(step + ": the program has ended"); return; }
        Seen seen = examine(expect, picture);
        // The page has said its new size, but the picture may come a moment later.
        if (seen.wrong.size() == seen.unpainted && seen.unpainted)
        {
            pause(1500);
            picture = snap(step + "-later");
            seen = examine(expect, picture);
            if (seen.wrong.empty()) { m_report.slow(step + ", until the page was painted", 1500); }
        }

        const Counts c = program.count();
        m_report.counts(step + print(",%lu,%lu,%lu,%zu,%d,%zu", c.gdi, c.user, c.handles, static_cast<size_t>(c.kilobytes), c.processes, static_cast<size_t>(c.allKilobytes)));
        std::string all;
        for (const std::string& one : seen.wrong) { all += (all.empty() ? "" : "; ") + one; }
        const bool good = m_report.check(seen.wrong.empty(), step, all);
        m_report.note(print("    calm after %d ms,%s", took, seen.places.c_str()));
        if (!good) { tell(step, picture); }
        newStep();
    }

    struct Seen
    {
        std::string places;
        std::vector<std::string> wrong;
        size_t unpainted = 0;            ///< How many of them say only that something is not on the screen.
    };
    Seen examine(const Expect& expect, const Picture& picture)
    {
        Seen seen;
        std::set<Kind> shown;
        for (const Window& w : m_program->windows())
        {
            if (w.kind == Kind::Other && (IsRectEmpty(&w.frame) || widthOf(w.frame) < 8)) { continue; }
            shown.insert(w.kind);
            seen.places += print(" [%s %s%s]", nameOf(w.kind), print(w.frame).c_str(), w.minimised ? " minimised" : w.maximised ? " maximised" : "");
            DWORD_PTR ignored = 0;
            if (!SendMessageTimeoutW(w.handle, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 8000, &ignored)) { seen.wrong.push_back(print("the %s does not answer", nameOf(w.kind))); }
            if (w.minimised) { continue; }
            checkPlace(w, expect, seen.wrong);
            checkPage(w, expect, picture, seen);
        }
        for (const Kind kind : expect.windows) { if (!shown.count(kind)) { seen.wrong.push_back(print("no %s", nameOf(kind))); } }
        for (const Kind kind : shown) { if (!expect.windows.count(kind)) { seen.wrong.push_back(print("an unexpected %s", nameOf(kind))); } }
        return seen;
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
            // On a low screen the dock is lower as well, and what it folds up to is always in its middle.
            const bool isLow = w.kind == Kind::Trigger && heightOf(work) / scale < 456;
            if (isLow && std::abs(w.frame.top + w.frame.bottom - work.top - work.bottom) > 2)
            {
                wrong.push_back(print("the folded dock %s is not in the middle of the work area %s", print(w.frame).c_str(), print(work).c_str()));
            }
            if (!isLow && !fresh && (std::abs(kept->second.x - now.x) > 1 || std::abs(kept->second.y - now.y) > 1))
            {
                wrong.push_back(print("the %s is %ld,%ld from its corner and was %ld,%ld", nameOf(w.kind), now.x, now.y, kept->second.x, kept->second.y));
            }
        }
    }

    /** What a sizing frame measures at the window's scale, on each side. */
    static int sizingFrame(HWND window)
    {
        const UINT dpi = GetDpiForWindow(window);
        return GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    }

    /**
     * Windows lays a maximised window over the edges of its screen by the width of a sizing frame. So the window's own place says
     * little: its inside has to cover the work area, and all that can be used has to lie in it, up to the very edge.
     */
    void checkMaximised(const Window& w, const RECT& work, std::vector<std::string>& wrong)
    {
        const RECT inside = clientOf(w.handle);
        if (inside.left > work.left || inside.top > work.top || inside.right < work.right || inside.bottom < work.bottom)
        {
            wrong.push_back(print("the maximised %s leaves a part of the work area %s free, its inside is %s", nameOf(w.kind), print(work).c_str(), print(inside).c_str()));
        }
        if (w.kind != Kind::Main || m_wine) { return; }     // Wine finds no buttons.
        const auto button = m_fingers.find(w.handle, L"Restore");
        if (!button) { wrong.push_back("the maximised main window has no button to restore it"); return; }
        const double scale = GetDpiForWindow(w.handle) / 96.0;
        const long close = button->right + std::lround(46 * scale), slack = std::lround(std::ceil(scale)); // The close button is 46 wide.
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

    /**
     * How large Edge makes a page that gets so many pixels. It multiplies by the inverse of the scale in single precision and
     * rounds up, so at 175 % some pages get one of their own pixels too many, though the size goes in without a rest. The last
     * row or column is cut off then. That stays: a strip beside the page would be seen, and the missing pixel is not.
     */
    static long sizeInEdge(long pixels, double scale)
    {
        const float own = static_cast<float>(pixels) * (1.0F / static_cast<float>(scale));
        return std::lround(std::ceil(own) * scale);
    }

    void checkPage(const Window& w, const Expect& expect, const Picture& picture, Seen& result)
    {
        std::vector<std::string>& wrong = result.wrong;
        const bool canHave = w.kind == Kind::Main || w.kind == Kind::Bubble || w.kind == Kind::Popup;
        const HWND page = canHave ? pageIn(w.handle) : nullptr;
        if (!page)
        {
            if (canHave && expect.page) { wrong.push_back(print("no page in the %s", nameOf(w.kind))); }
            return;
        }
        const RECT r = placeOf(page), frame = placeOf(GetParent(page)), all = clientOf(w.handle), work = monitorOf(w.frame).rcWork;
        RECT client = all;
        if (w.maximised)
        {
            IntersectRect(&client, &all, &work);
            if (r.left < work.left || r.top < work.top || r.right > work.right || r.bottom > work.bottom)
            {
                wrong.push_back(print("the page %s goes on outside of the work area %s", print(r).c_str(), print(work).c_str()));
            }
        }
        const Said said = m_pages.last(w.kind == Kind::Popup ? "popup" : "main");
        if (!same(r, frame)) { wrong.push_back(print("the page is %s and its frame %s", print(r).c_str(), print(frame).c_str())); }
        const double scale = GetDpiForWindow(w.handle) / 96.0 * textScale();
        const long wide = sizeInEdge(widthOf(r), scale), high = sizeInEdge(heightOf(r), scale);
        if ((said.width != widthOf(r) && said.width != wide) || (said.height != heightOf(r) && said.height != high))
        {
            wrong.push_back(print("the page thinks it is %dx%d and is %s", said.width, said.height, print(r).c_str()));
        }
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
                if ((p.x == r.right - 1 && wide > widthOf(r)) || (p.y == r.bottom - 1 && high > heightOf(r))) { continue; }
                const auto colour = picture.at(p.x, p.y);
                if (!colour) { continue; }
                ++seen;
                if (!isBorder(*colour)) { ++missing; }
            }
        }
        // Wine cuts windows off at the edge of a smaller screen and leaves that part black when the screen grows again.
        // It also shows a foreign window in front of one that is always on top.
        if (missing && m_wine && !m_wineDraws) { m_report.note(print("    %d of %d border pixels are missing in Wine", missing, seen)); }
        else if (missing)
        {
            wrong.push_back(print("%d of %d border pixels of the page in the %s are not on the screen", missing, seen, nameOf(w.kind)));
            ++result.unpainted;
        }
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
            + print(R"({"id":"main","name":"Page main","url":"http://127.0.0.1:%d/page?n=main","icon":"builtin:globe","enabled":true}%s],)", m_pages.port(), m_apps.c_str())
            + print(R"("settings":{"activeServiceId":"main","windowMode":"%s","closeToTray":true,"launchAtLogin":false,"startMinimized":false%s},)", mode, m_looks.c_str())
            + print(R"("mainWindow":{"x":%d,"y":%d,"width":%d,"height":%d,"maximized":%s}})", Saved.x, Saved.y, Saved.width, Saved.height, maximised ? "true" : "false");
        if (FILE* const file = _wfopen((m_profile + L"\\hub-config.json").c_str(), L"wb")) { fwrite(text.data(), 1, text.size(), file); fclose(file); }
    }

    bool begin(const char* mode, const Expect& expect, const std::string& step, bool maximised = false)
    {
        writeConfig(mode, maximised);
        m_corners.clear();
        m_strips.clear();
        m_pages.forget();
        m_place = {};
        m_wineDraws = true;
        m_mode = mode;
        m_program = std::make_unique<Program>(m_file, m_profile, m_report.folder() + L"\\program-" + std::to_wstring(++m_starts) + L".log");
        newStep();
        const ULONGLONG start = GetTickCount64();
        if (!m_report.check(m_program->start(), step + ": the program starts")) { m_program.reset(); return false; }
        Program& program = *m_program;
        m_diary.watch(program.id());
        const auto isThere = [&](Kind kind) { const auto w = program.window(kind); return w && (kind == Kind::Strip || pageIn(w->handle)); };
        // What a start is made of. The program shows nothing before the browser is there, since that may be missing or too old.
        double browser = 0, window = 0, made = 0;
        const auto note = [&](double& moment, bool now) { if (moment == 0 && now) { moment = static_cast<double>(GetTickCount64() - start) / 1000.0; } };
        const bool good = until([&]
        {
            if (!program.alive()) { return true; }
            if (browser == 0)
            {
                const auto all = program.everyProcess().value_or(std::vector<ULONG_PTR> {});
                note(browser, std::ranges::any_of(all, [](ULONG_PTR id) { return nameOfProcess(static_cast<DWORD>(id)).starts_with("msedgewebview2"); }));
            }
            if (window == 0) { note(window, !program.windows().empty()); }
            if (made == 0) { note(made, hasAnyPage(program.id())); }
            return std::ranges::all_of(expect.windows, isThere);
        }, 90000);
        const double all = static_cast<double>(GetTickCount64() - start) / 1000.0;
        until([&] { return m_pages.last("main").times > 0; });
        const double asked = m_pages.firstAsked() ? static_cast<double>(m_pages.firstAsked() - start) / 1000.0 : 0;
        const std::string moments = print("the browser's process after %.1f s, our window after %.1f s, the page's window after %.1f s, "
                                          "the page asked for after %.1f s, the page spoke after %.1f s",
                                          browser, window, made, asked, static_cast<double>(GetTickCount64() - start) / 1000.0);
        m_report.note(print("    first page after %.1f s: ", all) + moments);
        if (m_starts == 1 && browser > 0)
        {
            const double ours = browser, edges = window - browser, after = all - window;
            const char* const most = edges >= ours && edges >= after
                ? "the browser's own start. The program can only do something else meanwhile, such as show its window"
                : ours >= after ? "before the browser is started: Windows loads the program and its libraries for the first time"
                                : "after the browser is there, so it is in the program or in the page";
            m_report.decides("the very first start: most of it is " + std::string(most));
        }
        look(step, expect);
        return good && program.alive();
    }

    /** The message that installers and taskkill send. */
    void postQuit()
    {
        if (const HWND tray = trayWindow(*m_program)) { PostMessageW(tray, WM_CLOSE, 0, 0); }
        else { m_report.fail(m_mode + ": there is no tray icon to quit with"); }
    }

    /**
     * Opens the tray's menu as Explorer does after a right click on the icon, while another program has the keyboard. Null
     * when it does not open.
     */
    HWND openTrayMenu(const std::string& step, HWND other)
    {
        const HWND tray = trayWindow(*m_program);
        if (!check(tray != nullptr, step + ": there is a tray icon")) { return nullptr; }
        POINT at { 200, 200 };
        NOTIFYICONIDENTIFIER icon {};
        icon.cbSize = sizeof icon;
        icon.hWnd = tray;
        RECT r {};
        if (Shell_NotifyIconGetRect(&icon, &r) == S_OK) { at = { r.left, r.top }; }
        front(other);
        pause(500);                                         // Qt closes every menu when it hears that the program has lost the keyboard.
        newStep();
        AllowSetForegroundWindow(m_program->id());          // As Explorer does.
        PostMessageW(tray, TrayMessage, MAKEWPARAM(at.x, at.y), MAKELPARAM(WM_CONTEXTMENU, 0));
        // Qt draws it itself, so it is a window of the program.
        if (!comes(step + ": the tray's menu opens", [&] { return m_program->window(Kind::Menu).has_value(); })) { return nullptr; }
        const HWND menu = m_program->window(Kind::Menu)->handle;
        until([&] { return GetForegroundWindow() == menu; }, 2000);
        pause(300);
        snap("tray-menu");
        const std::vector<std::string> said = m_program->words().sinceMark();
        if (const auto line = std::ranges::find_if(said, [](const std::string& one) { return one.find("menu open.") != std::string::npos; }); line != said.end() && !std::exchange(m_toldOfMenu, true))
        {
            const bool wrong = line->find("keyboard to be in QWindow(0x0)") == std::string::npos && line->find("keyboard to be in 0x0") == std::string::npos;
            m_report.decides("the tray's menu: " + *line + (wrong ? ". Another program had the keyboard and Qt did not know it, so Qt alone would have left the menu without it: this is why Quit came to nothing before"
                                                                  : ". Qt knew that it had lost the keyboard, so it was not the reason why Quit came to nothing before"));
        }
        check(GetForegroundWindow() == menu, step + ": the menu has the keyboard", inFrontIs());
        return menu;
    }

    /** Opens the tray's menu and chooses "Quit Comms Hub". By the keys it is the last entry. Whether the program has heard it. */
    bool chooseQuit(const std::string& step, HWND other, bool byMouse)
    {
        const HWND menu = openTrayMenu(step, other);
        if (!menu) { return false; }
        if (byMouse && !m_fingers.click(menu, L"Quit Comms Hub"))
        {
            m_report.note("    no entry called \"Quit Comms Hub\" in the menu, so by the keys. " + m_fingers.names(menu));
            byMouse = false;
        }
        if (!byMouse)
        {
            press({ VK_UP });
            press({ VK_RETURN });
        }
        const auto isHeard = [&] { return m_program->words().saidSinceMark("Quit was asked for") || m_program->window(Kind::Question) || !m_program->alive(); };
        // Wine loses the pointer's place now and then.
        if (m_wine && byMouse && !until(isHeard, 5000)) { m_report.skip(step + ": the click on the menu came to nothing in Wine"); return chooseQuit(step, other, false); }
        return comes(step + ": the program hears it", isHeard);
    }

    /** The program has been asked to end. Everything has to be gone afterwards, and it has to say so when it was not. */
    void waitForEnd(const std::string& step)
    {
        Program& program = *m_program;
        const ULONGLONG start = GetTickCount64();
        const bool ended = until([&] { return !program.alive(); }, QuitMs);
        const ULONGLONG took = GetTickCount64() - start;
        if (!ended)
        {
            m_report.show(step + "-does-not-end", snap(step + "-does-not-end"), Album::Why::Failed);
            for (const std::string& one : stateOf(program.id())) { m_report.note("      " + one); }
            printed("moves", m_diary.sinceMark(), 12, 24);
            printed("says", program.words().sinceMark(), 12, 48);
        }
        else if (took > SlowMs) { m_report.slow(step + ": the end of the program", took); }
        DWORD code = STILL_ACTIVE;
        GetExitCodeProcess(program.process(), &code);
        m_report.check(ended && code == 0, step + ": Quit ends the program", ended ? print("exit code 0x%lx", code) : print("it is still running after %d s", QuitMs / 1000));
        m_report.note(print("    ended after %.1f s", static_cast<double>(took) / 1000.0));
        if (program.words().everSaid("its end took too long"))
        {
            m_report.decides(step + ": the program hung after it had saved everything and ended itself by force, see SureEnd.h. What it said last:");
            printed("says", program.words().sinceMark(), 0, 12);
        }
        if (ended)
        {
            const auto gone = [&] { const auto all = program.everyProcess(); return all && all->empty(); };
            const bool empty = until(gone, 15000);
            const auto still = program.everyProcess();
            std::string left = still ? "" : "Windows does not say which are left";
            for (const ULONG_PTR id : still.value_or(std::vector<ULONG_PTR> {})) { left += nameOfProcess(static_cast<DWORD>(id)) + " "; }
            m_report.check(empty, step + ": no process is left behind", left);
        }
        checkBrowser();
        TerminateJobObject(program.job(), 9);
        until([&] { const auto all = program.everyProcess(); return all && all->empty(); }, 5000);
        const std::filesystem::path folder = L"\\\\?\\" + m_profile; // Written so, a path may be longer than 260 characters.
        until([&]
        {
            std::error_code ignored;
            std::filesystem::remove_all(folder, ignored);
            return GetFileAttributesW(m_profile.c_str()) == INVALID_FILE_ATTRIBUTES;
        }, 15000);
        m_report.check(GetFileAttributesW(m_profile.c_str()) == INVALID_FILE_ATTRIBUTES, step + ": nobody holds a file of the profile");
        m_diary.watch(0);
        m_program.reset();
    }

    /** A button by its name. When there is none, that is the finding, with the names there are. */
    bool pressButton(HWND window, const wchar_t* name, const std::string& step)
    {
        if (m_fingers.click(window, name)) { return true; }
        const std::string what = step + ": no button is called \"" + narrow(name) + "\"";
        if (m_wine) { m_report.skip(what + ", Wine does not find any"); }
        else { check(false, what, m_fingers.names(window)); }
        return false;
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
    void change(const Mode& to, const std::string& step, const Expect& expect)
    {
        const LONG result = switchTo(to, 0);
        if (result != DISP_CHANGE_SUCCESSFUL) { m_report.skip(step + print(": Windows refused the mode (%ld)", result)); return; }
        if (!(currentMode() == to)) { m_report.skip(step + ": the mode did not change"); return; }
        look(step, expect);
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

    void modes(const std::string& state, const Expect& expect, bool every)
    {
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
        const std::map<HWND, RECT> before = placesOf(*m_program);
        for (const Mode& mode : list) { change(mode, state + "-" + print(mode), expect); }
        switchBack();
        look(state + "-back", expect);
        checkHome(before, state + ": the windows are where they were before the changes");
        // As a game does it: Windows leaves every window alone and expects the same of the programs, so that all is as before.
        const Mode other = list.front() == m_native ? list.back() : list.front();
        if (switchTo(other, CDS_FULLSCREEN) != DISP_CHANGE_SUCCESSFUL) { m_report.skip(state + ": no temporary mode"); return; }
        settle();
        snap(state + "-game");
        switchBack();
        look(state + "-after-game", expect);
        checkHome(before, state + ": and after a game's temporary mode");
    }

    static std::map<HWND, RECT> placesOf(const Program& program)
    {
        std::map<HWND, RECT> places;
        for (const Window& w : program.windows()) { places[w.handle] = w.frame; }
        return places;
    }

    void checkHome(const std::map<HWND, RECT>& before, const std::string& what)
    {
        std::string wrong;
        for (const Window& w : m_program->windows())
        {
            const auto was = before.find(w.handle);
            if (was == before.end() || same(was->second, w.frame, 1)) { continue; }
            wrong += print("%sthe %s is %s and was %s", wrong.empty() ? "" : "; ", nameOf(w.kind), print(w.frame).c_str(), print(was->second).c_str());
        }
        check(wrong.empty(), what, wrong);
    }

    /** The same change again and again: what grows with every round is a leak. */
    void leaks(const std::string& state, const Expect& expect)
    {
        const std::vector<Mode> list = someModes();
        if (list.size() < 2) { m_report.skip(state + ": no leak check, the screen has only one mode"); return; }
        const auto round = [&]
        {
            switchTo(list[0], 0);
            settle();
            switchTo(list[1], 0);
            settle();
        };
        for (int i = 0; i < 2; ++i) { round(); }
        const Counts first = m_program->count();
        for (int i = 0; i < Rounds; ++i) { round(); }
        const Counts last = m_program->count();
        switchBack();
        settle();
        const std::string text = print("GDI %lu to %lu, USER %lu to %lu, handles %lu to %lu, memory %zu to %zu KB", first.gdi, last.gdi, first.user, last.user,
                                       first.handles, last.handles, static_cast<size_t>(first.kilobytes), static_cast<size_t>(last.kilobytes));
        if (!first.gdi || !first.handles || !first.kilobytes) { m_report.skip(state + ": no leak check, this system does not count (Wine)"); return; }
        const bool good = last.gdi <= first.gdi + Rounds / 2 && last.user <= first.user + Rounds / 2 && last.handles <= first.handles + Rounds * 2
            && last.kilobytes <= first.kilobytes + 10 * 1024;
        m_report.check(good, state + print(": nothing grows in %d rounds of two modes", Rounds), text);
        m_report.note("    " + text);
        look(state + "-after-rounds", expect);
    }
    void fullLeaks() { if (session(Full)) { leaks("full", plain()); } }
    void dockLeaks() { if (session(Dock)) { leaks("dock-open", open()); } }

    // ------------------------------------------------------------ scales

    /** Percent, and how many steps from the recommended one. Empty when there is nothing to choose. */
    std::vector<std::pair<int, int>> offeredScales(const std::string& state)
    {
        std::vector<std::pair<int, int>> all;
        const auto range = Scale::read();
        if (!range) { m_report.skip(state + ": this Windows does not tell its scales"); return all; }
        if (range->lowest == range->highest) { m_report.skip(state + ": the screen offers one scale only"); return all; }
        for (int step = range->lowest; step <= range->highest; ++step)
        {
            const size_t place = static_cast<size_t>(step - range->lowest);
            if (place < std::size(Scale::Percent)) { all.push_back({ Scale::Percent[place], step }); }
        }
        return all;
    }
    bool scaleTo(int percent, int step, const std::string& state)
    {
        m_screensChanged = true;
        if (!Scale::write(step)) { m_report.skip(state + print(": Windows refused %d percent", percent)); return false; }
        const bool is = until([&]
        {
            const auto some = m_program->windows();
            return !some.empty() && static_cast<int>(GetDpiForWindow(some.front().handle)) == percent * 96 / 100;
        }, 10000);
        if (!is) { m_report.skip(state + print(": the scale did not change to %d percent", percent)); }
        return is;
    }
    void scaleBack()
    {
        if (homeScale) { Scale::write(*homeScale); }
        m_screensChanged = true;
    }

    void scales(const std::string& state, const Expect& expect, const std::function<void(int)>& also = {})
    {
        const std::vector<std::pair<int, int>> all = offeredScales(state);
        if (all.empty()) { return; }
        const std::map<HWND, RECT> before = placesOf(*m_program);
        for (const auto& [percent, step] : all)
        {
            if (!scaleTo(percent, step, state)) { break; }
            look(state + print("-scale-%d", percent), expect);
            if (also) { also(percent); }
        }
        scaleBack();
        look(state + "-scale-back", expect);
        checkHome(before, state + ": and as large as before the changes of the scale");
    }
    void dockModes() { if (session(Dock)) { modes("dock-open", open(), true); } }
    void dockScales() { if (session(Dock)) { scales("dock-open", open()); } }

    void everyScale()
    {
        if (!session(Full)) { return; }
        scales("full", plain());
        // The page is given whole pixels, but it lays itself out in units of its own. Where these are not whole pixels, it is
        // larger or smaller than its place. Five sizes in a row show Edge's rule.
        const HWND main = mainWindow();
        for (const auto& [percent, step] : offeredScales("sizes of a page"))
        {
            if (!main || percent == 100 || !scaleTo(percent, step, "sizes of a page")) { continue; }
            settle();
            const RECT place = placeOf(main);
            std::string table;
            int larger = 0, smaller = 0;
            for (int more = 0; more < 5; ++more)
            {
                SetWindowPos(main, nullptr, place.left, place.top, widthOf(place) + more, heightOf(place) + more, SWP_NOZORDER | SWP_NOACTIVATE);
                settle();
                const HWND page = pageIn(main);
                if (!page) { break; }
                const RECT given = placeOf(page);
                const Said said = m_pages.last("main");
                table += print("%s%ldx%ld gives %dx%d (%dx%d of its own)", more ? ", " : "", widthOf(given), heightOf(given), said.width, said.height, said.ownWidth, said.ownHeight);
                larger += said.width > widthOf(given) || said.height > heightOf(given);
                smaller += said.width < widthOf(given) || said.height < heightOf(given);
            }
            m_report.decides(print("a page at %d percent: ", percent) + table + (larger ? ". Larger than its place: Edge rounds up, and the last row or column is cut off" : "")
                             + (smaller ? ". Smaller than its place: a line of the ground shows" : "") + (larger || smaller ? "" : ". Always as large as its place"));
        }
        scaleBack();
        if (main) { settle(); }
    }

    // ------------------------------------------------------------ the full window

    /** Whoever maximised the window, Windows or the program, both buttons have to know it. */
    void start()
    {
        endSession();
        if (!begin(Full, plain(), "start-maximised", true)) { endSession(); return; }
        const HWND main = mainWindow();
        if (!check(main && IsZoomed(main), "start-maximised: the window is maximised")) { endSession(); return; }
        front(main);
        const double scale = GetDpiForWindow(main) / 96.0;
        const RECT saved { std::lround(Saved.x * scale), std::lround(Saved.y * scale), std::lround((Saved.x + Saved.width) * scale), std::lround((Saved.y + Saved.height) * scale) };
        for (const char* step : { "start-maximised-restored", "start-maximised-again-restored" })
        {
            if (!pressButton(main, L"Restore", step)) { break; }
            look(step, plain());
            check(!IsZoomed(main) && same(saved, frameOf(main), 1), std::string(step) + ": the saved place is back", print(frameOf(main)) + " instead of " + print(saved));
            if (!pressButton(main, L"Maximise", step) || !comes(std::string(step) + ": the Maximise button works", [&] { return IsZoomed(main); })) { break; }
            settle();
        }
        // The next group starts anew, with a window that was never maximised.
        postQuit();
        waitForEnd("start-maximised");
    }

    static std::string hex(COLORREF c) { return print("#%02x%02x%02x", GetRValue(c), GetGValue(c), GetBValue(c)); }
    static int brightness(COLORREF c) { return (GetRValue(c) * 3 + GetGValue(c) * 6 + GetBValue(c)) / 10; }

    static constexpr COLORREF Behind = RGB(0, 200, 0);

    struct Moment
    {
        double ms = 0;                   ///< Since the window was there.
        Picture picture;                 ///< Empty: it was as the one before.
        COLORREF middle = 0;
        int black = 0;                   ///< How many of a hundred points of the window are.
        int light = 0;                   ///< The same. In the dark look none is, also not while Windows lets `Behind` shine through.
    };

    /** From the moment on when the main window is there, as many pictures of it as Windows gives in a second and a half. */
    static std::vector<Moment> firstMoments(const std::atomic<bool>& over)
    {
        const auto shown = []
        {
            HWND found = nullptr;
            EnumWindows([](HWND window, LPARAM to) -> BOOL
            {
                if (!IsWindowVisible(window) || titleOf(window) != "Comms Hub" || !nameOfProcess(processOf(window)).starts_with("comms-hub.exe")) { return TRUE; }
                *reinterpret_cast<HWND*>(to) = window;
                return FALSE;
            }, reinterpret_cast<LPARAM>(&found));
            return found;
        };
        HWND window = nullptr;
        while (!over && !(window = shown())) { Sleep(2); }
        LARGE_INTEGER start, now, second;
        QueryPerformanceFrequency(&second);
        QueryPerformanceCounter(&start);
        std::vector<Moment> all;
        while (window && !over)
        {
            QueryPerformanceCounter(&now);
            Moment moment;
            moment.ms = static_cast<double>(now.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(second.QuadPart);
            if (moment.ms > 1500) { break; }
            const RECT place = frameOf(window);
            if (IsRectEmpty(&place)) { Sleep(1); continue; }
            moment.picture = photograph(place);
            moment.middle = moment.picture.at((place.left + place.right) / 2, (place.top + place.bottom) / 2).value_or(0);
            for (int i = 0; i < 100; ++i)
            {
                const auto colour = moment.picture.at(place.left + widthOf(place) * (2 * (i % 10) + 1) / 20, place.top + heightOf(place) * (2 * (i / 10) + 1) / 20);
                if (colour && GetRValue(*colour) < 60 && GetBValue(*colour) < 60 && GetGValue(*colour) < 150) { ++moment.black; }
                if (colour && GetRValue(*colour) > 80 && GetBValue(*colour) > 80) { ++moment.light; }
            }
            if (!all.empty() && moment.middle == all.back().middle && moment.black == all.back().black && moment.light == all.back().light) { moment.picture = {}; }
            all.push_back(std::move(moment));
        }
        return all;
    }

    /**
     * Windows lets a window appear little by little, and what is behind shines through: a light window is never darker than this.
     * It lies above all other windows. Below them the console of GitHub's machine was what shone through, and that is nearly black.
     */
    static std::unique_ptr<Stranger> layBehind()
    {
        auto behind = std::make_unique<Stranger>(L"Behind", primary().rcWork, WS_EX_TOOLWINDOW, Behind);
        for (const HWND above : { HWND_TOPMOST, HWND_NOTOPMOST })
        {
            SetWindowPos(behind->handle(), above, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        pause(500);
        return behind;
    }

    /** The pictures of the window while something makes it appear. Empty: there are none, which has been reported then. */
    std::vector<Moment> watched(const std::string& step, const std::function<void()>& appear)
    {
        const auto behind = layBehind();
        std::atomic<bool> over = false;
        std::vector<Moment> moments;
        std::thread eye([&] { moments = firstMoments(over); });
        appear();
        over = true;
        eye.join();
        if (moments.empty()) { m_report.skip(step + ": no picture was taken"); }
        return moments;
    }

    /** Takes pictures while something makes the window appear, and says which colours came one after the other. */
    void watchAppearing(const std::string& step, const std::function<void()>& appear, bool mayBeBlack)
    {
        const std::vector<Moment> moments = watched(step, appear);
        if (moments.empty()) { return; }
        std::string colours;
        const Moment* worst = &moments.front();
        const Moment* told = nullptr;
        int kept = 0;
        for (const Moment& one : moments)
        {
            if (one.picture.pixels.empty()) { continue; }
            if (++kept <= 12) { save(one.picture, m_report.folder() + wide(print("\\%02d-", m_step) + step + print("-after-%04.0f-ms.png", one.ms))); }
            if (one.black > worst->black) { worst = &one; }
            if (colours.size() > 700 || (told && one.middle == told->middle && std::abs(one.black - told->black) < 10)) { continue; }
            told = &one;
            colours += print("; after %.0f ms ", one.ms) + hex(one.middle) + (one.black ? print(" and %d %% of the window black", one.black) : "");
        }
        m_report.decides(step + print(": %zu pictures in %.0f ms. The middle of the window", moments.size(), moments.back().ms) + colours);
        m_report.show(step + print(", the darkest picture, after %.0f ms", worst->ms), worst->picture, Album::Why::Chosen);
        m_report.check(moments.back().middle != Behind, step + ": the window comes before what was there", "its middle is still " + hex(Behind));
        if (!mayBeBlack) { m_report.check(worst->black < 25, step + ": the window is never black", print("%d %% of it were, after %.0f ms", worst->black, worst->ms)); }
    }

    /** A window that is there before it has drawn itself is black, and in the light look one sees that at every start. */
    void firstPictures()
    {
        if (m_wine) { m_report.skip("first-pictures: Wine shows windows in its own way"); return; }
        m_looks = R"(,"appearance":"light")";
        for (int round = 1; round <= 3; ++round)
        {
            endSession();
            const std::string step = print("first-pictures-%d", round);
            watchAppearing(step, [&] { begin(Full, plain(), step); }, false);
        }
        // Out of the tray it has been drawn before. Whether Windows still has that picture is not written anywhere.
        if (const HWND main = mainWindow())
        {
            PostMessageW(main, WM_CLOSE, 0, 0);
            if (comes("first-pictures-tray: the window goes to the tray", [&] { return !IsWindowVisible(main); }))
            {
                watchAppearing("first-pictures-tray", [&] { m_program->startAgain(); m_program->waitFor(Kind::Main); pause(1600); }, true);
            }
        }
        m_looks.clear();
        endSession();
    }

    /** The one of the system, between the title and the buttons. Nothing: it is not there. */
    std::optional<COLORREF> titleBarOf(HWND window, const Picture& picture) const
    {
        const RECT frame = frameOf(window), client = clientOf(window);
        if (client.top - frame.top < 20) { return {}; }
        return picture.at((frame.left + frame.right) / 2, frame.top + (client.top - frame.top) / 2);
    }

    void checkTitleBar(const std::string& step, bool dark)
    {
        const HWND main = mainWindow();
        front(main);
        settle();
        const Picture picture = snap(step);
        const auto colour = titleBarOf(main, picture);
        if (!check(colour.has_value(), step + ": the system's title bar is there", measuresOf(main))) { return; }
        const RECT client = clientOf(main);
        const auto ours = picture.at((client.left + client.right) / 2, client.top + 3);
        m_report.decides(step + ": the system's title bar is " + hex(*colour) + ", and what we draw below it " + (ours ? hex(*ours) : std::string("not in the picture")));
        check(dark ? brightness(*colour) < 90 : brightness(*colour) > 165, step + (dark ? ": it is dark" : ": it is light"), hex(*colour));
    }

    /** The system's title bar goes with the look: from the start, after the setting was switched, and when the look changes. */
    void titleBar()
    {
        if (m_wine) { m_report.skip("title-bar: Wine has its own"); return; }
        for (const bool dark : { false, true })
        {
            const std::string look = dark ? "dark" : "light";
            const std::string settings = print(R"(,"appearance":"%s","systemTitleBar":)", look.c_str());
            endSession();
            m_looks = settings + "true";
            if (begin(Full, plain(), "title-bar-start-" + look)) { checkTitleBar("title-bar-" + look, dark); }
            endSession();
            m_looks = settings + "false";
            if (!begin(Full, plain(), "title-bar-own-" + look)) { break; }
            const HWND main = mainWindow();
            const std::string step = "title-bar-switched-" + look;
            front(main);
            if (!pressButton(main, L"Settings", step)) { break; }
            settle();
            if (!check(m_fingers.invoke(main, L"Use the system's title bar"), step + ": the setting is there", m_fingers.names(main))) { break; }
            if (!comes(step + ": the title bar comes", [&] { return clientOf(main).top - frameOf(main).top >= 20; })) { break; }
            checkTitleBar(step, dark);
            const wchar_t* const other = dark ? L"Light" : L"Dark";
            const std::string then = "title-bar-then-" + narrow(other);
            if (m_fingers.invoke(main, other)) { checkTitleBar(then, !dark); }
            else { m_report.skip(then + ": there is no such word in the settings"); }
        }
        m_looks.clear();
        endSession();
    }

    // ------------------------------------------------------------ what flashes

    static constexpr COLORREF PlainOne = RGB(0x10, 0x60, 0xa0), PlainTwo = RGB(0xa0, 0x30, 0x10); ///< Two pages. Nothing of ours has such a colour.

    /** Of a place where a page lies, in percent. */
    struct Glance
    {
        double ms = 0;                   ///< Since the click.
        double one = 0, two = 0;         ///< How much of it the two pages have.
        double white = 0;                ///< What is neither of them and nearly white,
        double written = 0;              ///< or has another colour than most of what is neither: words and signs.
        COLORREF most = 0;
        double neither() const { return 100 - one - two; }
    };

    static bool isAbout(COLORREF a, COLORREF b, int apart)
    {
        return std::abs(GetRValue(a) - GetRValue(b)) <= apart && std::abs(GetGValue(a) - GetGValue(b)) <= apart
            && std::abs(GetBValue(a) - GetBValue(b)) <= apart;
    }

    static Glance glanceAt(const Picture& picture)
    {
        Glance glance;
        std::map<COLORREF, int> others;
        int all = 0, one = 0, two = 0, white = 0, like = 0, rest = 0;
        for (long y = picture.area.top + 1; y < picture.area.bottom; y += 3)
        {
            for (long x = picture.area.left + 1; x < picture.area.right; x += 3)
            {
                const COLORREF colour = picture.at(x, y).value_or(0);
                ++all;
                if (isAbout(colour, PlainOne, 16)) { ++one; }
                else if (isAbout(colour, PlainTwo, 16)) { ++two; }
                else
                {
                    ++others[colour];
                    if (std::min({ GetRValue(colour), GetGValue(colour), GetBValue(colour) }) > 225) { ++white; }
                }
            }
        }
        if (all == 0) { return glance; }
        const auto most = std::ranges::max_element(others, {}, &std::pair<const COLORREF, int>::second);
        if (most != others.end()) { glance.most = most->first; }
        for (const auto& [colour, times] : others) { (isAbout(colour, glance.most, 12) ? like : rest) += times; }
        const auto percent = [all](int count) { return 100.0 * count / all; };
        glance.one = percent(one);
        glance.two = percent(two);
        glance.white = percent(white);
        glance.written = percent(rest);
        return glance;
    }

    static double clockMs()
    {
        LARGE_INTEGER now, second;
        QueryPerformanceFrequency(&second);
        QueryPerformanceCounter(&now);
        return static_cast<double>(now.QuadPart) * 1000.0 / static_cast<double>(second.QuadPart);
    }

    /** What one saw of a change between the two pages. */
    struct Seam
    {
        int pictures = 0;
        double apart = 0;                ///< The longest time between two of them: nothing here is more exact than that.
        double there = -1;               ///< After how long the new page was there, and nothing else. -1: never.
        double neither = 0, white = 0, written = 0; ///< For how long there was something else, in milliseconds.
        double from = 0;                 ///< When that began.
        std::string colours;             ///< What it was.
    };

    /** As many pictures of a part of the screen as Windows gives, while `act` changes the page and for `length` after that. `act` returns the time of its click. */
    Seam filmChange(const std::string& step, const RECT& area, bool toTwo, int length, const std::function<double()>& act)
    {
        std::atomic<bool> over = false;
        std::vector<Glance> glances;
        std::vector<std::pair<double, Picture>> kept;
        std::thread eye([&]
        {
            while (!over)
            {
                const double at = clockMs();
                Picture picture = photograph(area);
                glances.push_back(glanceAt(picture));
                glances.back().ms = at;
                const bool isNew = glances.size() == 1 || !isAbout(glances.back().most, glances[glances.size() - 2].most, 12);
                if (glances.back().neither() > 1 && isNew && kept.size() < 4) { kept.emplace_back(at, std::move(picture)); }
            }
        });
        pause(60);                                          // What lies there before the change is known then.
        const double clicked = act();
        pause(length);
        over = true;
        eye.join();
        Seam seam;
        seam.pictures = static_cast<int>(glances.size());
        for (size_t i = 0; i < glances.size(); ++i)
        {
            Glance& now = glances[i];
            now.ms -= clicked;
            const double lasts = i + 1 < glances.size() ? glances[i + 1].ms - clicked - now.ms : 0;
            seam.apart = std::max(seam.apart, lasts);
            const bool isThere = (toTwo ? now.two : now.one) > 99;
            if (!isThere) { seam.there = -1; }
            else if (seam.there < 0) { seam.there = now.ms; }
            if (now.neither() <= 1) { continue; }
            if (seam.colours.empty()) { seam.from = now.ms; }
            seam.neither += lasts;
            if (now.white > 1) { seam.white += lasts; }
            if (now.written > 0.05) { seam.written += lasts; }
            const Glance before = i > 0 ? glances[i - 1] : Glance { .one = 100 };
            const bool goesOn = before.neither() > 1 && isAbout(before.most, now.most, 12) && (before.written > 0.05) == (now.written > 0.05);
            if (goesOn || seam.colours.size() > 400) { continue; }
            seam.colours += print("; after %.0f ms ", now.ms) + hex(now.most) + print(" on %.0f %%", now.neither()) + (now.written > 0.05 ? ", with words or signs" : "");
        }
        for (const auto& [at, picture] : kept)
        {
            save(picture, m_report.folder() + wide(print("\\%02d-", m_step) + step + print("-after-%04.0f-ms.png", std::max(0.0, at - clicked))));
        }
        if (!kept.empty())
        {
            m_report.show(step + print(", what is no page, after %.0f ms", kept.front().first - clicked), kept.front().second, Album::Why::Chosen);
        }
        m_report.note(print("    %s: %d pictures, at most %.0f ms apart. The new page ", step.c_str(), seam.pictures, seam.apart)
                      + (seam.there < 0 ? std::string("never came") : print("was there after %.0f ms", seam.there))
                      + (seam.neither > 0 ? print(". Neither page for %.0f ms", seam.neither) + seam.colours : std::string(", and nothing else was seen")));
        return seam;
    }

    static constexpr double Patience = 400;                 ///< The program's own is 500 ms.

    /** One page after the other. Only after a while without a picture of the new one there may be the plain ground, but never white and never words. */
    void checkSeam(const std::string& step, const Seam& seam)
    {
        m_report.check(seam.colours.empty() || (seam.white <= 0 && seam.written <= 0 && seam.from > Patience), step + ": between two pages there is nothing else",
                       print("neither of them for %.0f ms", seam.neither) + seam.colours);
    }

    /** The button of an app in the rail or in the strip, also of one that was never opened. */
    std::optional<POINT> tileOf(const std::wstring& app)
    {
        const auto strip = m_program->window(Kind::Strip);
        const HWND holder = strip ? strip->handle : mainWindow();
        std::optional<RECT> place;
        until([&]
        {
            place = m_fingers.find(holder, app.c_str());
            if (!place) { place = m_fingers.find(holder, (app + L": not opened yet, no alerts").c_str()); }
            return place.has_value();
        }, 8000);
        if (place) { return POINT { (place->left + place->right) / 2, (place->top + place->bottom) / 2 }; }
        check(false, m_mode + ": there is a button for " + narrow(app), m_fingers.names(holder));
        return {};
    }

    static double clickAt(POINT p)
    {
        click(p.x, p.y);
        return clockMs();
    }
    /** At once, and nothing waits for the pointer to come to rest. */
    static double clickNow(POINT p)
    {
        SetCursorPos(p.x, p.y);
        button(MOUSEEVENTF_LEFTDOWN);
        button(MOUSEEVENTF_LEFTUP);
        return clockMs();
    }

    /** False: its page did not come, which has been reported then. */
    bool opensApp(const std::string& where, POINT tile, const std::string& page)
    {
        click(tile.x, tile.y);
        const auto isSeen = [&] { const Said said = m_pages.last(page); return said.visible && said.times > 2; };
        if (!comes(where + ": the page " + page + " opens", isSeen)) { return false; }
        pause(1500);                                        // Its words have gone, and the tip of the button with them.
        return true;
    }

    /** What lies where the page is while one open app takes the place of another, in the window or in the dock. */
    void changes(const std::string& where)
    {
        const Kind kind = m_mode == Full ? Kind::Main : Kind::Bubble;
        const auto one = tileOf(L"Plain one"), two = tileOf(L"Plain two");
        if (!one || !two) { return; }
        if (!opensApp(where, *one, "one") || !opensApp(where, *two, "two")) { return; }
        const auto holder = m_program->window(kind);
        const std::vector<HWND> shown = holder ? pagesIn(holder->handle) : std::vector<HWND>();
        if (!check(shown.size() == 1, where + ": one page is shown", print("%zu are", shown.size()))) { return; }
        std::string drawn;
        EnumChildWindows(shown.front(), [](HWND child, LPARAM to) -> BOOL
        {
            *reinterpret_cast<std::string*>(to) += " " + classOf(child) + (IsWindowVisible(child) ? "" : " (hidden)");
            return TRUE;
        }, reinterpret_cast<LPARAM>(&drawn));
        m_report.note("    " + where + ": the page's own windows are" + drawn);
        // Without the edges: the tip of a button may lie over them.
        RECT area = placeOf(shown.front());
        InflateRect(&area, -widthOf(area) / 5, 0);

        std::string times, came;
        int clean = 0;
        double white = 0, written = 0, soonest = -1;
        constexpr int Changes = 6;
        for (int i = 1; i <= Changes; ++i)
        {
            const bool toTwo = i % 2 == 0;
            const Seam seam = filmChange(print("%s-%d", where.c_str(), i), area, toTwo, 900, [&] { return clickAt(toTwo ? *two : *one); });
            times += print("%s%.0f", i == 1 ? "" : ", ", seam.neither);
            if (seam.colours.empty()) { ++clean; }
            checkSeam(print("%s-%d", where.c_str(), i), seam);
            white += seam.white;
            written += seam.written;
            came += (i == 1 ? "" : ", ") + (seam.there < 0 ? std::string("never") : print("%.0f", seam.there));
            if (seam.there >= 0 && (soonest < 0 || seam.there < soonest)) { soonest = seam.there; }
        }
        m_report.decides(where + print(": of %d changes between two open pages %d showed nothing but the two. Something else was there, in order: ", Changes, clean) + times
                         + print(" ms. Of that it was white for %.0f ms, and had words or signs for %.0f ms", white, written)
                         + ". The new page was there, and nothing else, after " + came + print(" ms, at best %.0f", soonest));
        // After its patience the program shows the new page in any case. If that were the rule, nobody would hear that it has drawn.
        m_report.check(soonest >= 0 && soonest < Patience, where + ": a page is seen as soon as it has drawn", "it was there after " + came + " ms");

        // Nobody waits until the last page is there.
        const Seam quick = filmChange(where + "-quick", area, false, 1200, [&]
        {
            double last = 0;
            for (int i = 1; i <= 5; ++i) { last = clickNow(i % 2 ? *one : *two); pause(70); }
            return last;
        });
        m_report.decides(where + print(": five changes, one every 70 ms. Neither page for %.0f ms, white for %.0f, words or signs for %.0f",
                                       quick.neither, quick.white, quick.written) + quick.colours);
        checkSeam(where + "-quick", quick);

        // A page that is busy with itself draws nothing when it is shown again.
        m_pages.order("two", "hang");
        if (until([&] { return m_pages.last("two").holds; }, 10000))
        {
            const Seam hangs = filmChange(where + "-hangs", area, true, 1500, [&] { return clickAt(*two); });
            m_report.decides(where + print(": a page that hangs is shown. Neither page for %.0f ms, white for %.0f, words or signs for %.0f",
                                           hangs.neither, hangs.white, hangs.written) + hangs.colours);
            checkSeam(where + "-hangs", hangs);
            until([&] { return !m_pages.last("two").holds; }, 10000);
        }
        else
        {
            m_report.skip(where + ": a page that hangs, it never did");
            click(two->x, two->y);
            pause(1000);
        }
        hands(where, *one, area);
        if (kind == Kind::Main)
        {
            busy(where + "-busy", *one, area);
            locked(where + "-locked", area);
            outOfTheTray(where);
        }
        else
        {
            unfolds(where, area);
            lockedUnderFilm(where + "-locked");
        }
    }

    /** Twenty changes to a page that has much to do when it is shown: its third frame may begin before its first picture is on the screen. */
    void busy(const std::string& where, POINT one, const RECT& area)
    {
        const auto tile = tileOf(L"Plain busy");
        if (!tile || !opensApp(where, *tile, "busy")) { return; }
        constexpr int Changes = 20;
        int clean = 0;
        double longest = 0, white = 0;
        std::string came;
        for (int i = 1; i <= Changes; ++i)
        {
            click(one.x, one.y);
            pause(600);
            const Seam seam = filmChange(where + print("-%d", i), area, true, 900, [&] { return clickAt(*tile); });
            checkSeam(where + print("-%d", i), seam);
            clean += seam.colours.empty();
            longest = std::max(longest, seam.neither);
            white += seam.white;
            came += (i == 1 ? "" : ", ") + (seam.there < 0 ? std::string("never") : print("%.0f", seam.there));
        }
        m_report.decides(where + print(": of %d changes to a page that is busy when it is shown %d showed nothing but the two. Something else was "
                                       "there for at most %.0f ms, white for %.0f ms in all", Changes, clean, longest, white)
                         + ". The new page was there, and nothing else, after " + came + " ms");
    }

    std::optional<Window> questionBox() const { return m_program->window(Kind::Question); }

    /** The server of this page asks for a name and a password, and the program asks the user. Not more often than three times a minute. */
    bool asksForPassword(const std::string& where)
    {
        if (!comes(where + ": the question for a password comes", [&] { return questionBox().has_value(); })) { return false; }
        pause(1000);
        return true;
    }
    bool refusePassword(const std::string& where)
    {
        const ULONGLONG then = GetTickCount64();
        if (const auto box = questionBox()) { PostMessageW(box->handle, WM_CLOSE, 0, 0); }
        const auto isOver = [&] { const Said said = m_pages.last("locked"); return !questionBox() && said.when > then && said.visible; };
        // Edge has to ask the server once more for it.
        const auto asked = [&]
        {
            std::string when;
            for (const ULONGLONG at : m_pages.lockedAsked()) { when += print(" %+.1f", (static_cast<double>(at) - static_cast<double>(then)) / 1000); }
            const Said said = m_pages.last("locked");
            return "seconds from the no, the server was asked at" + when + print("; the page spoke last at %+.1f, %s", (static_cast<double>(said.when)
                   - static_cast<double>(then)) / 1000, said.visible ? "visible" : "hidden") + (questionBox() ? "; the question is still there" : "");
        };
        if (!comes(where + ": after a no the server's own page comes", isOver, asked)) { return false; }
        pause(1000);
        return true;
    }

    /** Without a look at what comes: a question that has been open for some seconds may leave the place empty, for Edge does not ask the server again. */
    void dismissPassword(const std::string& where)
    {
        if (const auto box = questionBox()) { PostMessageW(box->handle, WM_CLOSE, 0, 0); }
        comes(where + ": and goes with a no", [&] { return !questionBox(); });
    }

    /** While the question is open Edge has an empty page below it. */
    void locked(const std::string& where, const RECT& area)
    {
        const HWND main = mainWindow();
        const auto tile = tileOf(L"Plain locked");
        if (!tile) { return; }
        const RECT below { area.left, area.bottom - heightOf(area) / 4, area.right, area.bottom }; // Where the question does not reach.
        click(tile->x, tile->y);
        if (!asksForPassword(where) || !refusePassword(where)) { return; }
        const auto reload = m_fingers.find(main, L"Reload");
        if (!check(reload.has_value(), where + ": there is a button to reload with", m_fingers.names(main))) { return; }
        const Seam again = filmChange(where + "-reload", below, true, 1500, [&]
        {
            return clickAt({ (reload->left + reload->right) / 2, (reload->top + reload->bottom) / 2 });
        });
        m_report.decides(where + print(": loaded again. Below the question it was white for %.0f ms", again.white) + again.colours);
        m_report.check(again.white <= 0, where + ": nothing is white before the question", print("for %.0f ms", again.white) + again.colours);
        if (!asksForPassword(where)) { return; }
        ShowWindow(main, SW_MINIMIZE);
        comes(where + ": the window is minimised", [&] { return IsIconic(main) && !questionBox(); });
        const auto behind = layBehind();
        const Seam back = filmChange(where + "-restored", below, true, 1500, [&]
        {
            const double at = clockMs();
            ShowWindow(main, SW_RESTORE);
            front(main);
            return at;
        });
        m_report.decides(where + print(": minimised and brought back. Below the question it was white for %.0f ms", back.white) + back.colours);
        m_report.check(back.white <= 0, where + ": nothing is white below the question", print("for %.0f ms", back.white) + back.colours);
        comes(where + ": the question comes back with the window", [&] { return questionBox().has_value(); });
        dismissPassword(where);
    }

    /** The dock makes way for a window that fills the screen, with everything that belongs to it. */
    void lockedUnderFilm(const std::string& where)
    {
        const auto tile = tileOf(L"Plain locked");
        if (!tile) { return; }
        click(tile->x, tile->y);
        if (!asksForPassword(where)) { return; }
        {
            const Stranger film(L"A film", primary().rcMonitor, 0, RGB(10, 90, 40));
            ShowWindow(film.handle(), SW_SHOW);
            front(film.handle());
            if (!comes(where + ": the dock makes way for a film", [&] { return !m_program->window(Kind::Strip) && !questionBox(); })) { return; }
            pause(1000);
        }
        if (!comes(where + ": and is back after it", [&] { return m_program->window(Kind::Bubble).has_value(); })) { return; }
        pause(1000);
        m_report.decides(where + ": a film came while the question for a password was open. After it that is " + (questionBox() ? "back" : "gone"));
        if (check(questionBox().has_value(), where + ": the question comes back with the dock")) { dismissPassword(where); }
    }

    /** Page two is open. Whoever clicks and types at the moment when page one comes means page one. */
    void hands(const std::string& where, POINT one, const RECT& area)
    {
        const auto holder = m_program->window(m_mode == Full ? Kind::Main : Kind::Bubble);
        const auto shown = holder ? pagesIn(holder->handle) : std::vector<HWND>();
        if (!check(!shown.empty(), where + ": a page is shown")) { return; }
        const POINT middle { (area.left + area.right) / 2, (area.top + area.bottom) / 2 };
        click(middle.x, middle.y);                          // The keyboard is the old page's.
        pause(600);
        const Said oldBefore = m_pages.last("two"), newBefore = m_pages.last("one");
        click(one.x, one.y);
        const double from = clockMs();
        const auto isThere = [&]
        {
            const auto now = pagesIn(holder->handle);
            return std::ranges::any_of(now, [&](HWND page) { return page != shown.front(); });
        };
        while (!isThere() && clockMs() - from < 3000) { Sleep(1); }
        const double came = clockMs() - from;
        clickNow(middle);
        press({ 'A' });
        pause(300);
        press({ 'A' });                                     // Edge may need a moment to take the keyboard. It must not take long.
        pause(1500);
        const ULONGLONG then = GetTickCount64();
        const bool both = until([&] { return m_pages.last("one").when > then && m_pages.last("two").when > then; }, 15000);
        const Said oldAfter = m_pages.last("two"), newAfter = m_pages.last("one");
        m_report.decides(where + print(": a click and a key %.0f ms after the click on the other app, as soon as its page is shown, and a second key 0.3 s later. "
                                       "The new page got %d clicks and %d keys, the old one %d and %d", came,
                                       newAfter.clicks - newBefore.clicks, newAfter.keys - newBefore.keys, oldAfter.clicks - oldBefore.clicks, oldAfter.keys - oldBefore.keys)
                         + (both ? "" : ". One of them has said nothing since"));
        check(oldAfter.clicks == oldBefore.clicks && oldAfter.keys == oldBefore.keys, where + ": the page that goes gets no click and no key any more");
        check(newAfter.clicks > newBefore.clicks && newAfter.keys > newBefore.keys, where + ": the page that comes gets them");
    }

    /** Windows forgets what was in a window that is hidden, and the dock's page is hidden each time it is folded. Page one is open. */
    void unfolds(const std::string& where, const RECT& area)
    {
        if (!fold()) { return; }
        const auto trigger = m_program->window(Kind::Trigger);
        if (!check(trigger.has_value(), where + ": there is a handle to click")) { return; }
        const auto behind = layBehind();
        const POINT handle { (trigger->frame.left + trigger->frame.right) / 2, (trigger->frame.top + trigger->frame.bottom) / 2 };
        const Seam opens = filmChange(where + "-unfolds", area, false, 1500, [&] { return clickAt(handle); });
        m_report.decides(where + print(": folded and opened again. Where the page belongs it was white for %.0f ms. Besides the page there was", opens.white) + opens.colours);
        m_report.check(opens.white <= 0, where + ": the dock is not white when it opens again", print("white for %.0f ms", opens.white) + opens.colours);
    }

    /** The same for the main window. */
    void outOfTheTray(const std::string& where)
    {
        const HWND main = mainWindow();
        PostMessageW(main, WM_CLOSE, 0, 0);
        if (!comes(where + ": the window goes to the tray", [&] { return !IsWindowVisible(main); })) { return; }
        darkAppearing(where + "-tray", [&] { m_program->startAgain(); m_program->waitFor(Kind::Main); pause(1600); });
    }

    void darkStart(const std::string& step, const char* mode)
    {
        endSession();
        darkAppearing(step, [&] { begin(mode, mode == std::string(Full) ? plain() : open(), step); });
    }

    /** The window appears in the dark look, where nothing of it is light. */
    void darkAppearing(const std::string& step, const std::function<void()>& appear)
    {
        const std::vector<Moment> moments = watched(step, appear);
        if (moments.empty()) { return; }
        constexpr int Many = 10;                            // Of a hundred points. Words have fewer.
        double light = 0;
        const Moment* worst = &moments.front();
        std::string when;
        for (size_t i = 0; i < moments.size(); ++i)
        {
            const Moment& now = moments[i];
            if (now.light > worst->light && !now.picture.pixels.empty()) { worst = &now; }
            if (now.light < Many) { continue; }
            light += i + 1 < moments.size() ? moments[i + 1].ms - now.ms : 0;
            if (when.size() > 300 || (i > 0 && moments[i - 1].light == now.light)) { continue; }
            when += print("; after %.0f ms %d %% of it, the middle ", now.ms, now.light) + hex(now.middle);
        }
        m_report.decides(step + print(": %zu pictures in %.0f ms. The window was light for %.0f ms", moments.size(), moments.back().ms, light) + when);
        if (worst->light >= Many) { m_report.show(step + print(", the lightest picture, after %.0f ms", worst->ms), worst->picture, Album::Why::Chosen); }
        m_report.check(worst->light < Many, step + ": the window is never light", print("%d %% of it were, after %.0f ms", worst->light, worst->ms));
    }

    /** What nobody is meant to see: an old notice or white between two pages, and a window that is white before it is dark, at a start or later. */
    void flashes()
    {
        if (m_wine) { m_report.skip("flashes: Wine shows windows in its own way"); return; }
        endSession();
        const auto app = [&](const char* name, COLORREF c, const char* page = "plain?")
        {
            return print(R"(,{"id":"%s","name":"Plain %s","url":"http://127.0.0.1:%d/%sn=%s&c=%02x%02x%02x","icon":"builtin:globe","enabled":true})",
                         name, name, m_pages.port(), page, name, GetRValue(c), GetGValue(c), GetBValue(c));
        };
        m_looks = R"(,"appearance":"dark")";
        m_apps = app("one", PlainOne) + app("two", PlainTwo) + app("busy", PlainTwo, "plain?busy=1&") + app("locked", PlainTwo, "locked?");
        if (session(Full)) { changes("flashes-window"); }
        endSession();
        darkStart("flashes-start-dock", Dock);
        if (m_program) { changes("flashes-dock"); }
        m_apps.clear();
        darkStart("flashes-start-own-title-bar", Full);
        m_looks += R"(,"systemTitleBar":true)";
        for (int round = 1; round <= 3; ++round) { darkStart(print("flashes-start-system-title-bar-%d", round), Full); }
        m_looks.clear();
        endSession();
    }

    void everyMode()
    {
        if (!session(Full)) { return; }
        comes("full: the page knows that it is seen", [&] { return m_pages.last("main").visible; });
        modes("full", plain(), true);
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

    /** A mode in which the settings panel and two halves have room. The way back is switchBack(). */
    void roomyMode(const Mode& needed)
    {
        if (currentMode().width >= needed.width) { return; }
        for (const Mode& mode : offeredModes()) { if (mode.width >= needed.width) { switchTo(mode, 0); return; } }
    }

    /** Win and the arrows, one after the other. A window whose minimum is larger than the place that Windows has for it stands out of it. */
    void snapTo(const std::string& step, std::initializer_list<WORD> arrows)
    {
        const HWND main = mainWindow();
        ShowWindow(main, SW_RESTORE);
        settle();
        const RECT work = monitorOf(frameOf(main)).rcWork;
        const long across = (work.left + work.right) / 2, along = (work.top + work.bottom) / 2;
        RECT place = work;
        for (const WORD arrow : arrows)
        {
            front(main);
            press({ VK_LWIN, arrow });
            settle();
            press({ VK_ESCAPE }); // Closes Windows' offer of what to put beside it.
            (arrow == VK_LEFT ? place.right : arrow == VK_RIGHT ? place.left : arrow == VK_UP ? place.bottom : place.top) = arrow == VK_LEFT || arrow == VK_RIGHT ? across : along;
        }
        const RECT now = frameOf(main);
        const auto isAt = [](long is, long wanted, long edge) { return std::abs(is - wanted) <= (wanted == edge ? 1 : 2); };
        check(isAt(now.left, place.left, work.left) && isAt(now.top, place.top, work.top) && isAt(now.right, place.right, work.right) && isAt(now.bottom, place.bottom, work.bottom),
              step + ": it is where Windows puts it", print(now) + " instead of " + print(place) + " in " + print(work));
        front(main);
        look(step, plain());
    }

    void states()
    {
        if (!session(Full)) { return; }
        const HWND main = mainWindow();
        const RECT before = frameOf(main), place = placeOf(main);
        // The panel slides in and out beside the page, and the page has to follow it to the pixel.
        const Mode was = currentMode();
        roomyMode({ 1280, 1024 });
        if (monitorOf(before).rcWork.right - before.left >= 1100)
        {
            SetWindowPos(main, nullptr, place.left, place.top, 1100, 620, SWP_NOZORDER | SWP_NOACTIVATE);
            look("panel-beside-page", plain());
            for (const char* step : { "panel-switched", "panel-switched-back" })
            {
                if (!pressButton(main, L"Settings", step)) { break; }
                look(step, plain());
            }
            SetWindowPos(main, nullptr, place.left, place.top, widthOf(place), heightOf(place), SWP_NOZORDER | SWP_NOACTIVATE);
            look("panel-narrow-again", plain());
        }
        else { m_report.skip("states: the screen is too narrow for the settings panel"); }
        if (!(currentMode() == was)) { switchBack(); settle(); }

        ShowWindow(main, SW_MINIMIZE);
        comes("states: minimises", [&] { return IsIconic(main); });
        comes("states: the page knows that it is minimised", [&] { return !m_pages.last("main").visible; });
        look("minimised", { { Kind::Main }, false });
        // The mode changes while the window is minimised: it must come back on the screen.
        if (const auto list = someModes(); list.size() > 1)
        {
            switchTo(list[0], 0);
            pause(500);
            ShowWindow(main, SW_RESTORE);
            look("restored-in-" + print(list[0]), plain());
            ShowWindow(main, SW_MINIMIZE);
            switchBack();
        }
        ShowWindow(main, SW_RESTORE);
        look("restored", plain());

        if (m_wine || !FindWindowW(L"Shell_TrayWnd", nullptr)) { m_report.skip("states: snapping needs Windows' own shell"); return; }
        roomyMode({ 1920, 1080 });
        snapTo("snapped-left", { VK_LEFT });
        snapTo("snapped-right", { VK_RIGHT });
        // At 150 percent half of 1920 is 640 for a program and a quarter 640 x 336, as on many a laptop.
        for (const auto& [percent, step] : offeredScales("snapped"))
        {
            if ((percent != 125 && percent != 150) || !scaleTo(percent, step, "snapped")) { continue; }
            snapTo(print("snapped-left-at-%d", percent), { VK_LEFT });
            snapTo(print("snapped-quarter-at-%d", percent), { VK_LEFT, VK_UP });
        }
        scaleBack();
        settle();
        ShowWindow(main, SW_RESTORE);
        if (!(currentMode() == was)) { switchBack(); }
        settle();
        // Snapping leaves the window's normal size alone; a plain move puts it back for the next part.
        SetWindowPos(main, nullptr, place.left, place.top, widthOf(place), heightOf(place), SWP_NOZORDER | SWP_NOACTIVATE);
        look("unsnapped", plain());
    }

    // ------------------------------------------------------------ maximised

    /** A point of our own title bar with nothing on it. */
    std::optional<POINT> captionOf(HWND window) const
    {
        const RECT client = clientOf(window);
        const long y = client.top + std::lround(16 * GetDpiForWindow(window) / 96.0);
        for (long x = (client.left + client.right) / 2; x < client.right; x += 12)
        {
            DWORD_PTR what = 0;
            if (SendMessageTimeoutW(window, WM_NCHITTEST, 0, MAKELPARAM(x, y), SMTO_ABORTIFHUNG, 2000, &what) && what == HTCAPTION) { return POINT { x, y }; }
        }
        return {};
    }

    /** Where the program has written down that its main window belongs, in real pixels. */
    std::optional<RECT> savedPlace() const
    {
        FILE* const file = _wfopen((m_profile + L"\\hub-config.json").c_str(), L"rb");
        if (!file) { return {}; }
        std::string text(1 << 20, '\0');
        text.resize(fread(text.data(), 1, text.size(), file));
        fclose(file);
        const size_t start = text.find("\"mainWindow\"");
        const double scale = GetDpiForWindow(mainWindow()) / 96.0;
        const auto number = [&](const std::string& name) -> std::optional<long>
        {
            const std::string key = '"' + name + "\":";
            const size_t at = start == std::string::npos ? start : text.find(key, start);
            if (at == std::string::npos) { return {}; }
            return std::lround(std::strtol(text.c_str() + at + key.size(), nullptr, 10) * scale);
        };
        const auto x = number("x"), y = number("y"), width = number("width"), height = number("height");
        if (!x || !y || !width || !height) { return {}; }
        return RECT { *x, *y, *x + *width, *y + *height };
    }

    /**
     * The screen has changed under the maximised window, and then the user pulls it off or snaps it. Before, that was taken for
     * something that Windows had done: the window went back, or its new place was forgotten.
     */
    void takenOff()
    {
        const HWND main = mainWindow();
        const RECT before = placeOf(main);
        const std::vector<Mode> list = someModes();
        if (list.size() < 2) { m_report.skip("taken-off: the screen has only one mode"); return; }
        const auto maximisedThroughAChange = [&]
        {
            ShowWindow(main, SW_MAXIMIZE);
            until([&] { return IsZoomed(main); }, 5000);
            settle();
            switchTo(list.front() == m_native ? list.back() : list.front(), 0);
            settle();
            switchBack();
            settle();
            front(main);
        };
        const auto stays = [&](const std::string& what)
        {
            if (!comes("taken-off: " + what + " ends the maximised state", [&] { return !IsZoomed(main); })) { return; }
            pause(100);                                     // Shorter than the program's own rest.
            const RECT dropped = placeOf(main);
            pause(ScreenCalmMs);
            settle();
            check(same(dropped, placeOf(main), 1), "taken-off: " + what + " is the last word", "it was " + print(dropped) + " and is " + print(placeOf(main)));
            comes("taken-off: " + what + " is kept for the next start", [&] { const auto kept = savedPlace(); return kept && same(*kept, placeOf(main), 2); },
                  [&] { const auto kept = savedPlace(); return "it is " + print(placeOf(main)) + ", and written down is " + (kept ? print(*kept) : std::string("nothing")); });
        };

        maximisedThroughAChange();
        const RECT work = monitorOf(placeOf(main)).rcWork;
        if (m_wine)                                         // It does not let anybody pull a maximised window. These are the messages of it.
        {
            SendMessageW(main, WM_ENTERSIZEMOVE, 0, 0);
            ShowWindow(main, SW_RESTORE);
            SetWindowPos(main, nullptr, before.left + 200, before.top + 90, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            SendMessageW(main, WM_EXITSIZEMOVE, 0, 0);
            stays("a drag");
        }
        else if (const auto caption = captionOf(main))
        {
            drag(*caption, { caption->x, work.top + heightOf(work) / 5 });
            stays("a drag");
            snap("taken-off-by-drag");
            maximisedThroughAChange();
            press({ VK_LWIN, VK_LEFT });
            stays("Win+Left");
            using Function = BOOL(WINAPI*)(HWND);
            const auto isArranged = reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "IsWindowArranged")));
            m_report.decides("IsWindowArranged says " + std::string(!isArranged ? "nothing here" : isArranged(main) ? "yes" : "NO")
                             + " of the window after Win+Left at " + print(placeOf(main)) + ". WindowHome believes a snap only with a yes: with anything else 'Win+Left is the last word' fails");
            press({ VK_ESCAPE });                           // Closes Windows' offer of what to put in the other half.
            snap("taken-off-by-keys");
        }
        else { m_report.skip("taken-off: no empty place in the title bar to pull at"); }
        ShowWindow(main, SW_RESTORE);
        SetWindowPos(main, nullptr, before.left, before.top, widthOf(before), heightOf(before), SWP_NOZORDER | SWP_NOACTIVATE);
        settle();
        front(main);
    }

    /** Where Windows puts a maximised window with a frame of its own, beside where ours has come to be. */
    void compareMaximised(const std::string& when)
    {
        const HWND main = mainWindow();
        if (!main) { return; }
        const RECT work = monitorOf(frameOf(main)).rcWork, ours = placeOf(main);
        Stranger ordinary(L"An ordinary window", { 100, 100, 700, 500 }, 0, RGB(200, 200, 210), WS_OVERLAPPEDWINDOW);
        ShowWindow(ordinary.handle(), SW_SHOWMAXIMIZED);
        until([&] { return IsZoomed(ordinary.handle()); }, 3000);
        pause(500);
        RECT usual = work;
        InflateRect(&usual, sizingFrame(main), sizingFrame(main));
        const std::string meaning = same(ours, placeOf(ordinary.handle()), 1) ? "Windows gives ours the same place as every program, and what lies outside of the work area is the sizing frame. Our content has to keep clear of it"
            : same(ours, usual, 1) ? "Ours is the work area with a sizing frame around it, which here is not what an ordinary window gets"
            : same(ours, work, 1)  ? "Ours is the work area itself: somebody was stronger than Windows. Good as well, if the step before has passed"
                                   : "Ours is neither the work area nor that with a frame around it: the lines 'commshub.frame' of the program say who asked for it";
        m_report.decides(when + ": work area " + print(work) + "; an ordinary window: " + measuresOf(ordinary.handle()) + "; ours: " + measuresOf(main) + ". " + meaning);
    }

    void maximised()
    {
        if (!session(Full)) { return; }
        const HWND main = mainWindow();
        const RECT before = frameOf(main);
        const auto restore = [&]
        {
            ShowWindow(main, SW_RESTORE);
            until([&] { return !IsZoomed(main); }, 5000);
            settle();
            front(main);
        };
        const auto arrived = [&](const std::string& step)
        {
            if (comes("maximised: " + step, [&] { return IsZoomed(main); })) { look(step, plain()); }
        };

        ShowWindow(main, SW_MAXIMIZE);
        arrived("maximised");
        compareMaximised("maximised");
        front(main);
        ShowWindow(main, SW_MINIMIZE);
        until([&] { return IsIconic(main); }, 5000);
        ShowWindow(main, SW_RESTORE);
        arrived("maximised-after-minimised");
        modes("maximised", plain(), false);
        scales("maximised", plain(), [&](int percent) { compareMaximised(print("maximised at %d percent", percent)); });
        front(main);
        hidingTaskbar();
        restore();
        look("maximised-restored", plain());
        check(same(before, frameOf(main), 1), "maximised: the window is where it was before", print(frameOf(main)) + " instead of " + print(before));
        takenOff();

        // The title bar is our own, so it is used as a user uses it.
        if (pressButton(main, L"Maximise", "maximised-by-button"))
        {
            arrived("maximised-by-button");
            if (pressButton(main, L"Restore", "maximised-by-button")) { comes("maximised: our own Restore button works", [&] { return !IsZoomed(main); }); }
            settle();
            check(same(before, frameOf(main), 1), "maximised: Restore brings the old place back", print(frameOf(main)) + " instead of " + print(before));
        }
        if (IsZoomed(main)) { restore(); }
        if (const auto caption = captionOf(main))
        {
            click(caption->x, caption->y);
            click(caption->x, caption->y, false);
            arrived("maximised-by-double-click");
            restore();
        }
        else { m_report.skip("maximised: no empty place in the title bar for a double click"); }
        if (m_wine) { m_report.skip("maximised: Win+Up and a drag to the upper edge need Windows' own shell"); return; }
        press({ VK_LWIN, VK_UP });
        arrived("maximised-by-win-up");
        restore();
        if (const auto caption = captionOf(main))
        {
            const RECT all = monitorOf(frameOf(main)).rcMonitor;
            drag(*caption, { (all.left + all.right) / 2, all.top });
            arrived("maximised-by-drag");
            restore();
        }
        if (!same(before, frameOf(main), 1)) { m_report.note("    it is at " + print(frameOf(main)) + " now and was at " + print(before)); }
    }

    /** Whether a taskbar that hides itself comes out when the pointer is thrown against the edge, twice: Windows wants to see it move. */
    bool taskbarComes(HWND bar)
    {
        const RECT all = primary().rcMonitor;
        INPUT down {};
        down.type = INPUT_MOUSE;
        down.mi.dwFlags = MOUSEEVENTF_MOVE;
        down.mi.dy = 200;
        SetCursorPos((all.left + all.right) / 2, all.bottom - 60);
        pause(1500);
        SendInput(1, &down, sizeof down);
        pause(200);
        SendInput(1, &down, sizeof down);
        const bool out = until([&] { return placeOf(bar).bottom <= all.bottom + 2; }, 4000);
        const HWND seen = GetAncestor(WindowFromPoint({ (all.left + all.right) / 2, all.bottom - 10 }), GA_ROOT);
        m_report.note("    the taskbar is " + print(placeOf(bar)) + ", and its place belongs to " + (seen == bar ? "itself" : seen == mainWindow() ? "OUR WINDOW" : nameOf(seen)));
        snap("taskbar-called");
        SetCursorPos(all.left + 200, all.top + 200);
        return out && seen == bar;
    }

    /** A maximised window that draws its own frame looks to Windows like a film, and a taskbar does not come out over one. */
    void hidingTaskbar()
    {
        const HWND main = mainWindow(), bar = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (m_wine || !bar || taskbarHides()) { m_report.skip("hiding-taskbar: needs Windows' own, one that does not hide yet"); return; }
        hideTaskbar(true);
        m_screensChanged = true;
        if (until([&] { return primary().rcWork.bottom == primary().rcMonitor.bottom; }, 10000))
        {
            look("hiding-taskbar-maximised", plain());
            compareMaximised("maximised with a taskbar that hides itself");
            front(main);
            const bool over = taskbarComes(bar);
            ShowWindow(main, SW_RESTORE);
            settle();
            front(main);
            const bool beside = taskbarComes(bar);
            ShowWindow(main, SW_MAXIMIZE);
            settle();
            front(main);
            bool asked = over;
            if (beside && !over)
            {
                isNoFilm(main);
                asked = taskbarComes(bar);
            }
            if (!beside) { m_report.skip("hiding-taskbar: here it does not come out at a normal window either, so this says nothing"); }
            else
            {
                check(over, "hiding-taskbar: comes out over the maximised window");
                m_report.decides(over    ? "the property NonRudeHWND is enough: Windows does not take the maximised window for a film"
                                 : asked ? "the property NonRudeHWND is NOT enough, but ITaskbarList2::MarkFullscreenWindow(window, FALSE) is, which the test has just called: WindowFrame has to"
                                         : "neither the property NonRudeHWND nor MarkFullscreenWindow(window, FALSE) is enough: what is left is a client area that is two pixels short");
            }
        }
        else { m_report.skip("hiding-taskbar: Windows did not hide it"); }
        hideTaskbar(false);
        m_screensChanged = true;
        until([&] { return primary().rcWork.bottom < primary().rcMonitor.bottom; }, 10000);
        front(main);
        look("hiding-taskbar-back", plain());
    }

    // ------------------------------------------------------------ pop-out, dialog, film

    void popout()
    {
        if (!session(Full)) { return; }
        m_pages.order("main", "popup");
        if (!comes("popout: a page's own pop-out opens", [&] { return m_program->window(Kind::Popup).has_value(); })) { return; }
        const HWND popup = m_program->window(Kind::Popup)->handle;
        until([&] { return m_pages.last("popup").width > 0; });
        const Expect both { { Kind::Main, Kind::Popup } };
        look("popout", both);
        modes("popout", both, false);
        scales("popout", both);
        PostMessageW(popup, WM_CLOSE, 0, 0);
        comes("popout: it closes", [&] { return !m_program->window(Kind::Popup); });
    }

    void dialog()
    {
        if (!session(Full)) { return; }
        const HWND main = mainWindow();
        if (!pressButton(main, L"Add an app", "dialog")) { return; }
        if (!comes("dialog: it opens", [&] { return m_program->window(Kind::Dialog).has_value(); })) { return; }
        const HWND box = m_program->window(Kind::Dialog)->handle;
        comes("dialog: it has the keyboard", [&] { return GetForegroundWindow() == box; }, &inFrontIs);
        const Expect both { { Kind::Main, Kind::Dialog } };
        look("dialog", both);
        modes("dialog", both, false);
        front(box);
        press({ VK_ESCAPE });
        comes("dialog: Escape closes it", [&] { return !m_program->window(Kind::Dialog); });
        comes("dialog: the main window has the keyboard again", [&] { return GetForegroundWindow() == main; }, &inFrontIs);
    }

    /** What the program has saved. */
    std::string settingsFile() const
    {
        std::string all;
        if (FILE* const file = _wfopen((m_profile + L"\\hub-config.json").c_str(), L"rb"))
        {
            char part[4096];
            for (size_t read = 0; (read = fread(part, 1, sizeof part, file)) > 0;) { all.append(part, read); }
            fclose(file);
        }
        return all;
    }

    /**
     * The settings without mouse and keyboard, pressed as Narrator, NVDA and voice control do it. What a control says must be what
     * the program has saved, and a question comes as it does after a click.
     */
    void access()
    {
        using Way = Fingers::Way;
        if (!session(Full)) { return; }
        if (m_wine) { m_report.skip("access: Wine does not find any button by its name"); return; }
        const HWND main = mainWindow();
        const wchar_t* const Idle = L"Put idle apps to sleep";
        const auto state = [&](const wchar_t* name) { return m_fingers.stateOf(main, name); };
        const auto is = [&](const std::string& what, const wchar_t* name, const std::string& wanted)
        {
            return comes("access: " + what + " \"" + narrow(name) + "\" says \"" + wanted + "\"", [&] { return state(name) == wanted; }, [&] { return "it says \"" + state(name) + "\""; });
        };
        const auto saved = [&](const std::string& what, const std::string& wanted)
        {
            return comes("access: " + what + " the settings file has " + wanted, [&] { return settingsFile().find(wanted) != std::string::npos; }, [&]
            {
                const std::string all = settingsFile(), key = wanted.substr(0, wanted.find(':'));
                const size_t at = all.find(key);
                return at == std::string::npos ? std::string("it says nothing of it") : "it has " + all.substr(at, all.find('\n', at) - at);
            });
        };
        const auto takes = [&](const wchar_t* name, Way way, const char* how)
        {
            pause(700);                                     // For half a second after a row has moved, the panel takes a click for a mistake.
            return check(m_fingers.press(main, name, way), "access: \"" + narrow(name) + "\" takes " + how, m_fingers.names(main));
        };

        const bool wasClosed = state(Idle).empty();
        if (wasClosed && !takes(L"Settings", Way::Invoke, "Invoke")) { return; }
        if (!comes("access: the settings open", [&] { return !state(Idle).empty(); }, [&] { return m_fingers.names(main); })) { return; }
        settle();

        // A switch, there and back.
        if (!is("before,", Idle, "on")) { return; }
        for (const bool on : { false, true })
        {
            const std::string step = on ? "turned on," : "turned off,";
            if (!takes(Idle, Way::Toggle, "Toggle")) { return; }
            saved(step, on ? "\"memorySaver\": true" : "\"memorySaver\": false");
            is(step, Idle, on ? "on" : "off");
            if (on) { continue; }
            // What it switches off does nothing, whoever presses it.
            is(step, L"30 min", "not chosen, disabled");
            m_fingers.press(main, L"30 min", Way::Select);
            pause(1500);
            saved(step, "\"sleepAfterMinutes\": 10");
        }

        // Of several values one holds, by both ways that Windows offers.
        const std::array<std::pair<const wchar_t*, const char*>, 3> looks { { { L"Light", "light" }, { L"Dark", "dark" }, { L"System", "system" } } };
        const Ear ear(main);
        if (!ear.isListening()) { m_report.skip("access: whether Windows tells of a choice can't be heard here"); }
        for (const auto& [name, word] : looks)
        {
            const bool toggles = name == looks[1].first;
            if (!takes(name, toggles ? Way::Toggle : Way::Select, toggles ? "Toggle" : "SelectionItem.Select")) { continue; }
            const std::string step = narrow(name) + ":";
            saved(step, print("\"appearance\": \"%s\"", word));
            if (ear.isListening()) { comes("access: " + step + " Windows tells who listens that it was chosen", [&, chosen = name] { return ear.hasHeard(chosen); }); }
            settle();
            for (const auto& one : looks) { is(step, one.first, one.first == name ? "chosen" : "not chosen"); }
        }

        // The one that asks first. Until the answer, and after a "no", nothing has changed.
        const wchar_t* const Encrypt = L"Encrypt sign-ins (trial)";
        const std::string before = state(Encrypt);
        if (before == "on" || before == "off")
        {
            if (!takes(Encrypt, Way::Toggle, "Toggle")) { return; }
            if (!comes("access: \"" + narrow(Encrypt) + "\" asks first", [&] { return m_program->window(Kind::Question).has_value(); }, [&] { return "it says \"" + state(Encrypt) + "\""; })) { return; }
            is("while the question is open,", Encrypt, before);
            const HWND question = m_program->window(Kind::Question)->handle;
            // The window behind it waits, as it does for the mouse.
            m_fingers.press(main, Idle, Way::Toggle);
            pause(1500);
            is("while the question is open,", Idle, "on");
            check(m_fingers.press(question, L"Cancel", Way::Invoke), "access: the question can be answered", m_fingers.names(question));
            comes("access: the question goes", [&] { return !m_program->window(Kind::Question); });
            pause(1500);
            is("after a no,", Encrypt, before);
        }
        else { m_report.skip("access: whether the sign-ins are encrypted can't be chosen here: \"" + before + "\""); }
        if (wasClosed && takes(L"Close the settings", Way::Invoke, "Invoke")) { comes("access: the settings close", [&] { return state(Idle).empty(); }); }
        look("access", plain());
    }

    /** A page in full screen fills the screen, also after the screen has changed under it. */
    void film()
    {
        if (!session(Full)) { return; }
        const HWND main = mainWindow();
        if (!check(pageIn(main) != nullptr, "film: there is a page")) { return; }
        const std::map<HWND, RECT> before = placesOf(*m_program);
        const auto opens = [&](const std::string& what)
        {
            const RECT r = placeOf(pageIn(main));
            click((r.left + r.right) / 2, (r.top + r.bottom) / 2);
            return comes("film: " + what, [&] { return m_program->window(Kind::Film).has_value(); });
        };
        if (!opens("a page can go to full screen")) { return; }
        const auto fills = [&](const std::string& when)
        {
            settle();
            snap("film-" + when);
            const auto w = m_program->window(Kind::Film);
            const HWND shown = w ? pageIn(w->handle) : nullptr;
            const RECT inside = shown ? placeOf(shown) : RECT {}, all = primary().rcMonitor;
            const Said said = m_pages.last("main");
            // At 175 % no whole number of the page's own pixels is as wide as the screen, and Edge rounds up. A film cannot give way.
            const long slack = std::abs(said.ratio - std::round(said.ratio)) > 0.01 ? 2 : 0;
            const auto fits = [slack](long its, long screen) { return its >= screen && its - screen <= slack; };
            check(w && same(w->frame, all) && same(inside, all) && fits(said.width, widthOf(all)) && fits(said.height, heightOf(all)), "film: fills the screen " + when,
                  w ? "the window is " + print(w->frame) + ", the page " + print(inside) + print(", it thinks it is %dx%d", said.width, said.height) + ", and the screen " + print(all) : "it is gone");
            // As large as the screen is not enough: Explorer decides by itself whether its bar goes behind.
            const HWND bar = m_wine ? nullptr : FindWindowW(L"Shell_TrayWnd", nullptr);
            if (w && bar)
            {
                const RECT place = placeOf(bar);
                const HWND seen = GetAncestor(WindowFromPoint({ (place.left + place.right) / 2, (place.top + place.bottom) / 2 }), GA_ROOT);
                check(seen == w->handle, "film: lies over the taskbar " + when, "at " + print(place) + " is " + nameOf(seen));
            }
            newStep();
        };
        m_report.note("    film: in the program's own words, 'commshub.film: asked to ..., stays at ...' is somebody's attempt to move it. With a failure and without such a line "
                      "it was moved past WM_WINDOWPOSCHANGING. With the right size and the taskbar in front, Explorer does not take it for a full screen");
        fills("at once");
        const auto list = someModes();
        for (const Mode& mode : list)
        {
            if (mode == m_native) { continue; }
            switchTo(mode, 0);
            fills("in " + print(mode));
        }
        if (list.size() > 1)
        {
            switchBack();
            fills("after the way back");
        }
        const std::vector<std::pair<int, int>> offered = offeredScales("film");
        for (const auto& [percent, step] : offered)
        {
            if (percent != 100 && scaleTo(percent, step, "film")) { fills(print("at %d percent", percent)); }
        }
        scaleBack();
        fills("at the old scale");
        const auto ends = [&]
        {
            if (const auto w = m_program->window(Kind::Film)) { front(w->handle); }
            press({ VK_ESCAPE });
            comes("film: Escape ends it", [&] { return !m_program->window(Kind::Film); });
        };
        ends();
        look("film-over", plain());
        // At a scale that does not go into the screen, Qt itself opens it a pixel off.
        const auto uneven = std::ranges::find_if(offered, [](const auto& one) { return one.first == 175 || one.first == 150; });
        if (uneven != offered.end() && scaleTo(uneven->first, uneven->second, "film"))
        {
            settle();
            front(main);
            if (opens(print("opens at %d percent", uneven->first)))
            {
                fills(print("opened at %d percent", uneven->first));
                ends();
            }
            scaleBack();
            look("film-over-again", plain());
        }
        checkHome(before, "film: the main window is where it was before the film");
    }

    /**
     * A page that objects to being left. Edge listens to that only after a real click, which the program's self-test cannot
     * make, so the whole way of "Leave this page?" is walked here.
     */
    void leaving()
    {
        if (!session(Full)) { return; }
        if (m_wine) { m_report.skip("leaving: needs Edge itself"); return; }
        const HWND main = mainWindow();
        const auto said = [this] { return m_pages.last("main"); };
        const auto box = [this] { const auto w = m_program->window(Kind::Question); return w ? w->handle : nullptr; };
        const auto hold = [&](const std::string& step)
        {
            m_pages.order("main", "hold");
            const HWND page = until([&] { return said().holds; }) ? pageIn(main) : nullptr;
            const RECT r = page ? placeOf(page) : RECT {};
            front(main);
            if (page) { click((r.left + r.right) / 2, (r.top + r.bottom) / 2); }
            return comes(step + ": the page objects, and somebody has clicked in it", [&] { return said().holds && said().clicked; });
        };
        const auto reload = [&](const std::string& step)
        {
            front(main);
            press({ VK_CONTROL, 'R' });
            const bool asks = comes(step + ": Ctrl+R brings up \"Leave this page?\"", [&] { return box() != nullptr; }, &inFrontIs);
            snap(step);
            pause(1000);                                    // What is clicked while such a box comes does not count.
            return asks ? box() : nullptr;
        };

        if (!hold("leaving")) { return; }
        const double first = said().born;
        if (const HWND asks = reload("leaving-stay"))
        {
            pause(3000);                                    // The program gives a page that hangs 2 s. This one only waits for an answer.
            check(box() == asks, "leaving: the box waits");
            if (pressButton(asks, L"Stay", "leaving")) { comes("leaving: Stay closes it", [&] { return !box(); }); }
            const ULONGLONG now = GetTickCount64();
            check(until([&] { return said().when > now + 1000; }) && said().born == first && said().holds, "leaving: after Stay the page is as it was and goes on");
        }
        if (const HWND asks = reload("leaving-leave"); asks && pressButton(asks, L"Leave", "leaving"))
        {
            comes("leaving: after Leave the page is a new one", [&] { return said().born != first; });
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
            check(!box() && goesOn && said().born == second, "leaving-unseen: a minimised page stays, goes on and shows no box");
            ShowWindow(main, SW_RESTORE);
        }
        m_pages.order("main", "let go");                    // Or the program would ask before it quits.
        comes("leaving: the page has let go", [&] { return !said().holds; });
        look("leaving-over", plain());
    }

    // ------------------------------------------------------------ tray, Explorer, the end

    /** Another program's window over the whole work area. */
    static Stranger anotherProgram() { return { L"Another program", primary().rcWork, WS_EX_TOOLWINDOW, RGB(200, 200, 210) }; }

    void toTray()
    {
        if (!session(Full)) { return; }
        const HWND main = mainWindow();
        if (!check(trayWindow(*m_program) != nullptr, "tray: the icon was made")) { return; }
        if (m_wine) { m_report.skip("tray: where the icon is"); } else { comes("tray: Windows shows the icon", [&] { return trayIconShown(*m_program); }); }
        const RECT before = frameOf(main);
        PostMessageW(main, WM_CLOSE, 0, 0);
        comes("tray: closing hides the window", [&] { return !m_program->window(Kind::Main); });
        comes("tray: the hidden page knows it", [&] { return !m_pages.last("main").visible || GetTickCount64() - m_pages.last("main").when > 3000; });
        look("tray", { {}, false });
        if (const auto list = someModes(); list.size() > 1)
        {
            // The screen shrinks while the window is away.
            switchTo(list[0], 0);
            check(m_program->startAgain(), "tray: a second start ends by itself");
            m_program->waitFor(Kind::Main);
            look("tray-shown-in-" + print(list[0]), plain());
            switchBack();
        }
        else { check(m_program->startAgain(), "tray: a second start ends by itself"); }
        comes("tray: a second start shows the window", [&] { return m_program->window(Kind::Main).has_value(); });
        comes("tray: and in front", [&] { return GetForegroundWindow() == main; }, &inFrontIs);
        settle();
        if (!same(before, frameOf(main), 1)) { m_report.note("    the window came back at " + print(frameOf(main)) + " and was at " + print(before)); }
        look("tray-back", plain());

        // The page has the keyboard first, as it has in daily use. Qt does not learn of its going afterwards.
        m_wineDraws = false;
        const Stranger other = anotherProgram();
        ShowWindow(other.handle(), SW_SHOW);
        if (const HWND menu = openTrayMenu("tray", other.handle()))
        {
            press({ VK_ESCAPE });
            comes("tray: Escape closes the menu", [&] { return !IsWindowVisible(menu); });
        }
        if (const HWND menu = openTrayMenu("tray, again", other.handle()))
        {
            const RECT work = primary().rcWork;
            click(work.left + 20, work.top + 20);
            comes("tray: a click elsewhere closes the menu", [&] { return !IsWindowVisible(menu); });
        }
        front(main);
    }

    void withoutExplorer() { if (session(Full)) { explorer("full", plain()); } }

    void explorer(const std::string& state, const Expect& expect)
    {
        const HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
        const DWORD id = processOf(bar);
        if (m_wine || !id) { m_report.skip(state + ": there is no Explorer to restart"); return; }
        const HANDLE shell = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
        if (!shell) { m_report.skip(state + ": Explorer cannot be ended"); return; }
        TerminateProcess(shell, 1); // Any code but 0 makes Windows start it again.
        WaitForSingleObject(shell, 5000);
        CloseHandle(shell);
        look(state + "-without-explorer", { expect.windows, expect.page, false });
        const auto back = [&] { const HWND now = FindWindowW(L"Shell_TrayWnd", nullptr); return now && now != bar && IsWindowVisible(now); };
        if (!until(back, 10000)) { startExplorer(); }
        if (!comes(state + ": Explorer is back", back)) { return; }
        comes(state + ": the tray icon is back after Explorer's restart", [&] { return trayIconShown(*m_program); });
        m_screensChanged = true;                            // The taskbar takes its place.
        look(state + "-explorer-back", expect);
    }

    /**
     * Quit in the tray's menu, in the four ways it can go. Something would be lost: the question has to be seen, over whatever
     * is in front, and with the window hidden. Nothing would be: the program ends, by the mouse and by the keys.
     */
    void quitting()
    {
        if (!session(Full)) { return; }
        m_wineDraws = false;
        {
            const Stranger other = anotherProgram();
            ShowWindow(other.handle(), SW_SHOW);
            holdPage();
            HWND question = quitAndSee("quit, the window covered", other.handle(), true);
            if (question)
            {
                look("quit-question", { { Kind::Main, Kind::Question }, true });
                press({ VK_ESCAPE });
                comes("quit: Escape answers it with Cancel", [&] { return !m_program->window(Kind::Question); });
                pause(1000);
                check(m_program->alive(), "quit: the program stays then");
            }
            if (!m_program->alive()) { waitForEnd("quit, after Cancel"); return; }

            PostMessageW(mainWindow(), WM_CLOSE, 0, 0);
            until([&] { return !m_program->window(Kind::Main); });
            question = quitAndSee("quit, hidden in the tray", other.handle(), false);
            if (question)
            {
                newStep();
                if (!m_fingers.click(question, L"Quit"))
                {
                    m_report.note("    no button called \"Quit\" in the question, so by the keys. " + m_fingers.names(question));
                    press({ VK_TAB });
                    press({ VK_SPACE });                    // Enter is "Cancel" there, wherever the focus is.
                }
                comes("quit: the question is answered", [&] { return !m_program->window(Kind::Question); });
                // Told apart from an end that never comes.
                until([&] { return !m_program->alive() || m_program->words().saidSinceMark("The answer is button"); }, 2000);
                if (m_program->words().saidSinceMark("The answer is button 0")) { check(false, "quit: the answer is \"Quit\"", "the program has heard \"Cancel\" and stays"); }
                else { waitForEnd("quit, after the question"); }
            }
        }
        if (m_program) { endSession(); }

        for (const char* mode : { Full, Dock })
        {
            const bool byMouse = mode == std::string(Full);
            const std::string step = byMouse ? "quit by the mouse" : "quit by the keys, from the dock";
            if (!session(mode)) { continue; }
            const Stranger other = anotherProgram();
            ShowWindow(other.handle(), SW_SHOW);
            if (chooseQuit(step, other.handle(), byMouse)) { waitForEnd(step); }
        }
    }

    /** The page says from now on that something would be lost. */
    void holdPage()
    {
        m_pages.order("main", "hold");
        const int times = m_pages.last("main").times;
        until([&] { return m_pages.last("main").times > times + 2; });
    }

    /** Quits through the tray's menu and waits for the question. Null: none came, which has been reported. */
    HWND quitAndSee(const std::string& step, HWND other, bool byMouse)
    {
        if (!chooseQuit(step, other, byMouse)) { return nullptr; }
        const auto question = [&] { const auto w = m_program->window(Kind::Question); return w ? w->handle : nullptr; };
        if (!comes(step + ": the question comes", [&] { return question() != nullptr || !m_program->alive(); })) { return nullptr; }
        if (!check(question() != nullptr, step + ": the program asks before it ends")) { return nullptr; }
        // Wine's list of the windows differs now and then from what its screen shows.
        const auto isAbove = [&] { return m_wine || inFront(question(), other); };
        comes(step + ": the question is in front of everything", [&] { return GetForegroundWindow() == question() && isAbove(); },
              [&] { return inFrontIs() + (isAbove() ? "" : ", and the other program's window lies above the question"); });
        pause(1000);                                        // What is clicked or typed while such a box comes does not count.
        return question();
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
        if (!session(Dock)) { return; }
        look("dock", open());
        staysOnTop();
        besideOthers();
        behindFullScreen("dock-open");
        if (!fold()) { return; }
        look("dock-folded", folded());
        behindFullScreen("dock-folded");
        unfold();
    }
    void dockFolded()
    {
        if (!session(Dock) || !fold()) { return; }
        modes("dock-folded", folded(), false);
        scales("dock-folded", folded());
        explorer("dock-folded", folded());
        unfold();
    }

    bool fold()
    {
        const auto bubble = m_program->window(Kind::Bubble);
        if (!check(bubble.has_value(), "dock: there is a page to fold up")) { return false; }
        return pressButton(bubble->handle, L"Collapse", "dock") && comes("dock: folds up", [&] { return m_program->window(Kind::Trigger) && !m_program->window(Kind::Bubble); });
    }
    void unfold()
    {
        const auto trigger = m_program->window(Kind::Trigger);
        if (!check(trigger.has_value(), "dock: there is something to click")) { return; }
        click((trigger->frame.left + trigger->frame.right) / 2, (trigger->frame.top + trigger->frame.bottom) / 2);
        comes("dock: a click opens it again", [&] { return m_program->window(Kind::Bubble).has_value(); });
        look("dock-open-again", open());
    }

    /** Windows and other programs can take the place on top away. It is asked for again when the dock is placed anyway. */
    void staysOnTop()
    {
        for (const Window& w : m_program->windows()) { SetWindowPos(w.handle, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER); }
        const auto list = someModes();
        if (list.size() < 2) { m_report.skip("dock: on top again after a change of the screen"); return; }
        switchTo(list[0] == m_native ? list[1] : list[0], 0);
        look("dock-on-top-again", open());
        switchBack();
        look("dock-on-top-back", open());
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

    void besideOthers()
    {
        const Program& program = *m_program;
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
            look("dock-beside-rival", open());
            check(peace.swaps == 0 && peace.rivalInFront && peace.focusChanges == 0, "dock: leaves another window that is always on top alone",
                           print("%d swaps, the other one %s, %d changes of focus", peace.swaps, peace.rivalInFront ? "in front" : "behind", peace.focusChanges));
            // One that insists, twenty times a second: we must not answer, so the processor stays idle.
            peace = watch(program, rival.handle(), strip->handle, 4000, [&]
            {
                SetWindowPos(rival.handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            });
            check(peace.swaps == 0 && peace.focusChanges == 0, "dock: does not fight one that insists", print("%d swaps, %d changes of focus", peace.swaps, peace.focusChanges));
            m_report.note(print("    our program used %.0f ms of processor time in those 4 s", peace.cpu * 1000));
        }
        // An ordinary window in front must not cover the dock.
        m_wineDraws = false;
        const RECT work = primary().rcWork;
        Stranger ordinary(L"An ordinary window", work, WS_EX_TOOLWINDOW, RGB(200, 200, 210));
        ShowWindow(ordinary.handle(), SW_SHOW);
        front(ordinary.handle());
        look("dock-over-ordinary", open());
        check(inFront(strip->handle, ordinary.handle()), "dock: stays in front of an ordinary window");
        check(GetForegroundWindow() == ordinary.handle(), "dock: leaves the keyboard to it");
    }

    /**
     * A borderless window over the whole main screen, as games and players have it. The dock gets out of its way without
     * taking the keyboard, and is in its place, on top and usable afterwards. Wine tells nobody of such windows, so there it is
     * only written down whether the dock was seen.
     */
    void behindFullScreen(const std::string& state)
    {
        const Program& program = *m_program;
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
            if (!m_wine) { check(!covers, state + ": makes way for a full-screen window"); }
            check(peace.focusChanges == 0 && GetForegroundWindow() == game.handle(), state + ": a full-screen window keeps the keyboard");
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
                    check(GetForegroundWindow() == game.handle(), state + ": and still has it after its own change of the mode");
                    switchBack();
                }
            }
        }
        look(state + "-after-full-screen", { kinds, state != "dock-folded" });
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

        if (!begin(Full, plain(), "two-full")) { endSession(); return; }
        const HWND main = mainWindow();
        for (const auto& place : places)
        {
            const std::string step = print("two-%s", place.name);
            if (!attach(device, true, place.x, place.y, size.width, size.height)) { m_report.skip(step + ": Windows refused the arrangement"); continue; }
            wait(2);
            settle();
            SetWindowPos(main, nullptr, static_cast<int>(place.x) + 60, static_cast<int>(place.y) + 40, 900, 620, SWP_NOZORDER | SWP_NOACTIVATE);
            look(step, plain());
            const RECT there = monitorOf(frameOf(main)).rcMonitor;
            check(there.left == place.x && there.top == place.y, step + ": the window is on the second monitor", print(there));
            m_report.note(print("    at %u dpi, the main screen has %u", GetDpiForWindow(main), GetDpiForSystem()));
            ShowWindow(main, SW_MAXIMIZE);
            look(step + "-maximised", plain());
            ShowWindow(main, SW_RESTORE);
            settle();
            const std::map<HWND, RECT> before = placesOf(*m_program);
            attach(device, false, 0, 0, 0, 0); // Pulled out while the window is on it.
            wait(1);
            look(step + "-unplugged", plain());
            attach(device, true, place.x, place.y, size.width, size.height);
            wait(2);
            look(step + "-plugged-in", plain());
            checkHome(before, step + ": the window is back on its monitor");
        }
        endSession();

        if (!begin(Dock, open(), "two-dock")) { endSession(); return; }
        attach(device, false, 0, 0, 0, 0);
        wait(1);
        look("two-dock-unplugged", open());
        attach(device, true, static_cast<long>(m_native.width), 0, size.width, size.height);
        wait(2);
        look("two-dock-plugged-in", open());
        endSession();
    }

    Report& m_report;
    std::wstring m_file, m_profile;
    std::unique_ptr<Program> m_program;
    std::string m_mode;                ///< Of the running program: Full or Dock.
    std::string m_looks;               ///< More settings for the programs that are started next.
    std::string m_apps;                ///< And more apps, each after a comma.
    RECT m_place {};                   ///< Of the main window when the group began.
    bool m_displays = false, m_wine = false;
    bool m_wineDraws = true;           ///< Until the mode changes or a foreign window comes, Wine's pictures are right.
    bool m_screensChanged = false;     ///< Since the last time everything was calm.
    Mode m_native;
    Pages m_pages;
    Fingers m_fingers;
    Diary m_diary;
    int m_step = 0, m_starts = 0, m_told = 0;
    bool m_toldOfMenu = false;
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
    const bool yes = take(L"--yes"), displays = take(L"--displays"), picturesInLog = take(L"--pictures-in-log");
    std::vector<std::string> wanted;
    if (const auto at = std::ranges::find(words, L"--only"); at != words.end() && at + 1 != words.end())
    {
        const std::string all = narrow(*(at + 1)) + ",";
        for (size_t from = 0, to; (to = all.find_first_of(", ", from)) != std::string::npos; from = to + 1)
        {
            if (to == from) { continue; }
            wanted.push_back(all.substr(from, to - from));
            if (Test::groupCalled(wanted.back())) { continue; }
            fprintf(stderr, "There is no group \"%s\". There are:", wanted.back().c_str());
            for (const Test::Group& one : Test::groups()) { fprintf(stderr, " %s", one.name); }
            fputs("\n", stderr);
            return 2;
        }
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
        fputs("desktop-test <comms-hub.exe> <folder for pictures and report> --yes [--screen 1920x1080] [--only <group>,<group>] [--pictures-in-log] [--displays]\n"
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
    Report report(folder, picturesInLog);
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
        Test test(report, program, displays);
        test.run(wanted);
    }
    putBack();
    over = true;
    guard.join();
    const int code = report.end();
    Gdiplus::GdiplusShutdown(drawing);
    CoUninitialize();
    return code;
}
