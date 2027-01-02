/**
 * @file closing_lab.cpp
 * @brief Whether Edge's main process lives on when a page is closed that was out of sight for two minutes. Many browsers side by side, with the
 *        program's own Runtime and View and the program's own switches.
 *
 * WHY. Edge 159 gives each page a new kind of window, the "minimal" one. On a real PC its main process ended one to two seconds after such a page
 * had been closed, in 6 of 25 tries with Gmail's public page that nobody had seen. The program now turns that window off, see BrowserArguments in
 * WebView2Runtime.cpp. This shows the fault and the remedy on one machine, in turns: one browser with the window forced on, one as the program
 * starts it, and so on.
 *
 * A BROWSER has a folder of its own, one page that is always in view, and beside it pages that nobody ever sees, as those of a five-minute check,
 * and pages that were in view for five seconds. All are left alone for two minutes, with the word to save memory that the program gives every page
 * out of sight, and then closed one after the other, as the program does it: into the parking window, the cookies are read over DevTools, Close().
 * At last the one in view is closed too, and the browser has to end by itself.
 * A page is plain, or it has what real ones have (see RichPage), or it is Gmail's as it is for somebody who has not signed in. That one is opened as
 * any browser opens it, nobody types there, and it is opened 40 times at the most in the whole run, some seconds apart.
 *
 *     closing_lab.exe [minutes] [browsers at the same time]
 *
 * THE LINES
 *  PAGE   what a page says it has, where Gmail's address has led to, and what did not load, each of them once.
 *  SHOWS  whether the new window is really on or off: the switches that Edge has got, its windows, and the names of its own counters.
 *  END    Edge's main process has ended, and nobody had told it to. Which way, which page was closed last, and how long before. With
 *         the code 0xE0000008 it had no memory left, and that does not count.
 *  WAY    at the end, for each way: so many pages closed, and so often Edge ended after that. A browser that has ended is not used again.
 *  SAYS   what that means. 0 of n says that it happens in fewer than 3 of n cases, and not that it never does.
 *
 * Exit code 1: Edge has ended with the program's own switches. In any other case 0, also if nothing could be learned, which the last line says then.
 */
#include "../stress/Wait.h"

#include "core/ConfigStore.h"
#include "engine/Engine.h"
#include "engine/common/BrowserLife.h"
#include "engine/webview2/WebView2View.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QStackedLayout>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>
#include <QWidget>

#include <winternl.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using namespace Qt::StringLiterals;
using namespace hub;
using namespace hub::webview2;
using stress::Pause;
using stress::Task;

namespace
{

constexpr int OpenMs = 125'000;                             ///< Before a page is closed.
constexpr int SeenMs = 5'000;
constexpr int AfterMs = 6'000;                              ///< Between two closings. Edge ended one to two seconds after one.
constexpr int LoadMs = 30'000;
constexpr int CloseMs = 20'000;                             ///< The program gives the cookies ten seconds.
constexpr int EndMs = 30'000;                               ///< For a browser without a page. Mostly it takes a few seconds.
constexpr DWORD FirstCrashCode = 0x80000000;
constexpr DWORD NoMemoryCode = 0xE0000008;
constexpr int DumpMs = 20'000;                              ///< A dump is from the end of its process, or from so long before at the most.
constexpr int HouseMs = 200'000;                            ///< What all of this takes for one browser.
constexpr int LaneMs = 15'000;                              ///< From the start of one browser to that of the next.
constexpr int GmailMs = 8'000;                              ///< From one opening to the next,
constexpr int MaxGmail = 40;                                ///< and no more than that in all.
constexpr double LeastGigabytes = 3.0;                      ///< With less memory left no browser is started.

constexpr auto Feature = "msWebView2EnableMinimalWindow";

// ---- The lines ---------------------------------------------------------------------------------------------------------

QElapsedTimer s_clock;
/** The processes of which the program itself has said that they broke. */
QSet<quint32> s_told;

void print(const QString& line)
{
    const QByteArray text = u"%1  %2\n"_s.arg(static_cast<double>(s_clock.elapsed()) / 1000.0, 7, 'f', 1).arg(line).toUtf8();
    std::fwrite(text.constData(), 1, static_cast<std::size_t>(text.size()), stdout);
    std::fflush(stdout);
}

void hear(QtMsgType, const QMessageLogContext&, const QString& message)
{
    static const QRegularExpression process(u"\\(process (\\d+)\\)"_s);
    if (message.startsWith(QLatin1StringView(BrowserBroke))) { s_told.insert(process.match(message).captured(1).toUInt()); }
    print(u"       the program: "_s + message);
}

// ---- What is tried -----------------------------------------------------------------------------------------------------

enum class Kind { Plain, Rich, Gmail };
enum class Sight { Never, Once, Always };
struct Way
{
    Kind kind;
    Sight sight;
    const char* words;
    bool operator==(const Way& other) const { return kind == other.kind && sight == other.sight; }
};
constexpr std::array Ways {
    Way { Kind::Plain, Sight::Never, "a plain page, never seen" },
    Way { Kind::Plain, Sight::Once, "a plain page, seen for 5 s" },
    Way { Kind::Rich, Sight::Never, "a page with what real ones have, never seen" },
    Way { Kind::Rich, Sight::Once, "a page with what real ones have, seen for 5 s" },
    Way { Kind::Gmail, Sight::Never, "Gmail's public page, never seen" },
    Way { Kind::Gmail, Sight::Once, "Gmail's public page, seen for 5 s" },
    Way { Kind::Plain, Sight::Always, "the last page of a browser, in view until then" } };
std::size_t placeOf(Kind kind, Sight sight)
{
    return static_cast<std::size_t>(std::ranges::find(Ways, Way { kind, sight, "" }) - Ways.begin());
}

struct Tally
{
    int tries = 0;
    int ends = 0;
};
/** Of the browsers with the new window forced on, and of those with the program's own switches. */
struct Side
{
    const char* words;
    std::array<Tally, Ways.size()> ways {};
    int browsers = 0;
    int endsBefore = 0;                                     ///< Before any page was closed.
    int named = 0;                                          ///< Ends whose dump names the new window.
    int counted = 0;                                        ///< Edge's own counters have a name for the new window,
    int looked = 0;                                         ///< in so many that could be read.
    int endedWell = 0;
    bool isShown = false;

    int tries() const { int sum = 0; for (const Tally& one : ways) { sum += one.tries; } return sum; }
    int ends() const { int sum = endsBefore; for (const Tally& one : ways) { sum += one.ends; } return sum; }
};
Side s_forced { .words = "the new window forced on" };
Side s_ours { .words = "the program's own switches" };
int s_falseAlarms = 0;                                      ///< The program said that a browser broke that ended in good order.
int s_running = 0;
int s_dumps = 0;
QStringList s_folders;

// ---- The pages ---------------------------------------------------------------------------------------------------------

constexpr char PlainPage[] = "<!doctype html><meta charset=\"utf-8\"><title>plain</title><p>A plain page.";

constexpr char RichPage[] = R"html(<!doctype html><meta charset="utf-8"><title>rich</title>
<form><input name="user" autocomplete="username webauthn" autofocus><input type="password" name="word" autocomplete="current-password"></form>
<video width="160" height="90" muted autoplay playsinline></video>
<script>
"use strict";
const has = [], port = location.port;
const late = (ms) => new Promise((yes, no) => setTimeout(() => no("late"), ms));
const done = (request) => new Promise((yes, no) => { request.onsuccess = () => yes(request.result); request.onerror = () => no(request.error); });
const add = async (name, work) => {
  try { await Promise.race([work(), late(15000)]); has.push(name); } catch (why) { has.push("NO " + name + " (" + why + ")"); }
};
const all = [
  add("frames of three other origins", () => Promise.all(["127.0.0.1", "a.localhost", "b.localhost"].map((host) => new Promise((yes) => {
    const frame = document.createElement("iframe");
    frame.onload = yes;
    frame.src = `http://${host}:${port}/frame`;
    document.body.append(frame);
  })))),
  add("a service worker", async () => { await navigator.serviceWorker.register("/worker.js"); await navigator.serviceWorker.ready; }),
  add("a passkey that waits for a click", async () => {
    if (!await PublicKeyCredential.isConditionalMediationAvailable()) { throw "not there"; }
    const asked = navigator.credentials.get({ mediation: "conditional", publicKey: { challenge: new Uint8Array(32), rpId: "localhost" } });
    const answer = await Promise.race([asked.then(() => "answered", (why) => String(why)), new Promise((yes) => setTimeout(yes, 2000))]);
    if (answer) { throw answer; }
  }),
  add("a video", async () => {
    const canvas = document.createElement("canvas"), pen = canvas.getContext("2d"), video = document.querySelector("video");
    setInterval(() => { pen.fillStyle = `hsl(${Date.now() / 20 % 360} 80% 50%)`; pen.fillRect(0, 0, 300, 150); }, 100);
    video.srcObject = canvas.captureStream(10);
    await video.play();
  }),
  add("all storages", async () => {
    localStorage.setItem("kept", "x".repeat(20000));
    sessionStorage.setItem("kept", "x".repeat(2000));
    document.cookie = "kept=1; max-age=86400";
    await (await caches.open("kept")).put("/kept", new Response("kept"));
    const opening = indexedDB.open("kept", 1);
    opening.onupgradeneeded = () => opening.result.createObjectStore("kept");
    const base = await done(opening);
    await done(base.transaction("kept", "readwrite").objectStore("kept").put("x".repeat(50000), "kept"));
  }),
  add("a field that took the focus", async () => {
    await new Promise((yes) => setTimeout(yes, 500));
    if (document.activeElement.name !== "user") { throw "it has not"; }
  })
];
Promise.all(all).then(() => fetch("/has?" + new URLSearchParams({ what: has.join(", ") })));
setInterval(() => fetch("/beat"), 30000);
</script>)html";

constexpr char FramePage[] = R"html(<!doctype html><meta charset="utf-8"><p>A frame.<script>
"use strict";
try { localStorage.setItem("frame", "1"); } catch { }
setInterval(() => parent.postMessage("frame", "*"), 1000);
</script>)html";

constexpr char Worker[] = R"js("use strict";
addEventListener("install", () => skipWaiting());
addEventListener("activate", (event) => event.waitUntil(clients.claim()));
addEventListener("fetch", () => { });
)js";

/** On this computer only, one request for each connection. */
class Site
{
public:
    Site()
    {
        QObject::connect(&m_server, &QTcpServer::newConnection, &m_server, [this]
        {
            while (QTcpSocket* const socket = m_server.nextPendingConnection())
            {
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket]
                {
                    if (socket->peek(MaxRequestBytes).contains("\r\n\r\n")) { answer(*socket, QUrl::fromEncoded(socket->readLine().split(' ').value(1))); }
                });
            }
        });
    }
    bool listen() { return m_server.listen(QHostAddress::LocalHost); }
    /** By its name, and not by its number: a passkey needs one. */
    QUrl page(Kind kind) const { return QUrl(u"http://localhost:%1/%2"_s.arg(m_server.serverPort()).arg(kind == Kind::Plain ? u"plain"_s : u"rich"_s)); }

private:
    static constexpr qint64 MaxRequestBytes = 32 * 1024;

    void answer(QTcpSocket& socket, const QUrl& target)
    {
        socket.readAll();
        const QString path = target.path();
        QByteArray body;
        QByteArray type = "text/html; charset=utf-8";
        if (path == "/plain"_L1) { body = PlainPage; }
        else if (path == "/rich"_L1) { body = RichPage; }
        else if (path == "/frame"_L1) { body = FramePage; }
        else if (path == "/worker.js"_L1)
        {
            body = Worker;
            type = "text/javascript";
        }
        else if (path == "/has"_L1)
        {
            // One that lacks something is worth a line of its own.
            const QString what = QUrlQuery(target).queryItemValue(u"what"_s, QUrl::FullyDecoded).replace(u'+', u' ');
            if (!m_said.contains(what))
            {
                m_said.insert(what);
                print(u"PAGE   the page with what real ones have: "_s + what);
            }
        }
        socket.write("HTTP/1.1 200 OK\r\nContent-Type: " + type + "\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: "
                     + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket.disconnectFromHost();
    }

    QTcpServer m_server;
    QSet<QString> m_said;
};

/** Nobody is there to answer a page. */
class Nobody final : public WebViewDelegate
{
public:
    void newWindow(WebView&, std::shared_ptr<NewWindowRequest>) override {}
    void permission(WebView&, const QUrl&, Permission, std::function<void(bool)> answer) override { answer(false); }
    QString screenAsker(WebView&, const QUrl&) override { return {}; }
    void screenChosen(WebView&) override {}
    void notification(WebView&, WebNotification) override {}
    void externalLink(WebView&, const QUrl&, bool) override {}
    bool allowNavigation(WebView&, const QUrl&, bool) override { return true; }
    QString downloadPath(WebView&, const QString&, const DownloadOrigin&) override { return {}; }
    void moreDownloads(WebView&, const QUrl&, std::function<void(bool)> answer) override { answer(false); }
    void downloadFinished(WebView&, const QString&, bool, DownloadProblem) override {}
    void closeRequested(WebView&) override {}
    bool keyPressed(WebView&, int, Qt::KeyboardModifiers, bool) override { return false; }
};

// ---- What Windows knows ------------------------------------------------------------------------------------------------

double gigabytesLeft()
{
    MEMORYSTATUSEX memory {};
    memory.dwLength = sizeof(memory);
    return GlobalMemoryStatusEx(&memory) ? static_cast<double>(memory.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0) : 0.0;
}

/** With which a process was started. Windows has had this question since 8.1, but no function of its own for it. */
QString commandLineOf(HANDLE process)
{
    using Query = NTSTATUS(NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);
    constexpr int CommandLine = 60;                         // ProcessCommandLineInformation.
    const HMODULE library = GetModuleHandleW(L"ntdll.dll");
    const auto query = library ? reinterpret_cast<Query>(reinterpret_cast<void*>(GetProcAddress(library, "NtQueryInformationProcess"))) : nullptr;
    alignas(UNICODE_STRING) std::array<char, 16 * 1024> room {};
    ULONG used = 0;
    if (!query || query(process, CommandLine, room.data(), static_cast<ULONG>(room.size()), &used) < 0) { return {}; }
    const auto* const text = reinterpret_cast<const UNICODE_STRING*>(room.data());
    return QString::fromWCharArray(text->Buffer, text->Length / static_cast<int>(sizeof(wchar_t)));
}

/** Whether the new window is among the features of this switch. */
bool isIn(const QString& line, const char* which)
{
    return line.contains(QRegularExpression(QLatin1StringView(which) + u"\\S*"_s + QLatin1StringView(Feature)));
}

QString describe(HWND window, DWORD browser)
{
    std::array<wchar_t, 200> name {};
    std::array<wchar_t, 200> title {};
    DWORD process = 0;
    GetClassNameW(window, name.data(), static_cast<int>(name.size()));
    GetWindowTextW(window, title.data(), static_cast<int>(title.size()));
    GetWindowThreadProcessId(window, &process);
    const QString owner = process == GetCurrentProcessId() ? u"ours"_s : process == browser ? u"of Edge's main process"_s : u"of another process of Edge"_s;
    return u"%1 \"%2\" %3"_s.arg(QString::fromWCharArray(name.data()), QString::fromWCharArray(title.data()), owner);
}

/** Every window below this one. */
QStringList windowsIn(HWND top, DWORD browser)
{
    struct Search
    {
        DWORD browser;
        QStringList found;
    } search { browser, {} };
    EnumChildWindows(top, [](HWND window, LPARAM to) -> BOOL
    {
        auto& s = *reinterpret_cast<Search*>(to);
        s.found.append(describe(window, s.browser) + u" in "_s + describe(GetParent(window), s.browser));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    search.found.removeDuplicates();
    return search.found;
}

/** What Edge counts has names, and they are in a file that it has open. Nothing: it can't be read. */
std::optional<QStringList> countersOfTheNewWindow(const QString& folder)
{
    const auto isOfAName = [](char letter)
    {
        return (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') || (letter >= '0' && letter <= '9') || letter == '.' || letter == '_';
    };
    QStringList found;
    bool isRead = false;
    const QDir place(folder + u"/EBWebView/BrowserMetrics"_s);
    for (const QString& one : place.entryList({ u"*.pma"_s }, QDir::Files))
    {
        const QString path = QDir::toNativeSeparators(place.filePath(one));
        const HANDLE file = CreateFileW(wide(path), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) { continue; }
        const auto close = qScopeGuard([file] { CloseHandle(file); });
        LARGE_INTEGER size {};
        if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 64 * 1024 * 1024) { continue; }
        QByteArray bytes(static_cast<qsizetype>(size.QuadPart), '\0');
        DWORD got = 0;
        if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) || got == 0) { continue; }
        isRead = true;
        for (qsizetype at = bytes.indexOf("Minimal"); at >= 0; at = bytes.indexOf("Minimal", at + 1))
        {
            qsizetype from = at;
            qsizetype to = at;
            while (from > 0 && isOfAName(bytes.at(from - 1))) { --from; }
            while (to < bytes.size() && isOfAName(bytes.at(to))) { ++to; }
            const QByteArray word = bytes.sliced(from, to - from);
            if (word.contains(".MinimalWindow")) { found.append(QString::fromLatin1(word)); } // The name of the feature alone would say nothing.
        }
    }
    found.removeDuplicates();
    return isRead ? std::optional(found) : std::nullopt;
}

// ---- One browser -------------------------------------------------------------------------------------------------------

/** What all browsers share. */
struct World
{
    LoaderApi loader;
    Site site;
    Nobody nobody;
    Service gmail;
    int minutes = 18;
    int lanes = 10;
    int begun = 0;                                          ///< Browsers.
    int gmails = 0;
    qint64 lastGmail = -GmailMs;
    QSet<QString> told;                                     ///< The lines about pages.
    bool isStarting = false;                                ///< Each gets its switches from the environment, so one after the other.

    bool isOver() const { return s_clock.elapsed() + HouseMs > minutes * 60'000LL; }
};

class House
{
public:
    House(World& world, QRect place) : m_world(world), m_number(world.begun++), m_side(m_number % 2 == 0 ? s_forced : s_ours)
    {
        // One in four pages of Gmail is seen first, as often on one side as on the other.
        const int round = m_number / 2;
        m_ways = { Ways.at(0), Ways.at(1), Ways.at(2), Ways.at(3), Ways.at(round % 4 == 3 ? 5 : 4) };
        // Each of them is the first to be closed in turn.
        std::ranges::rotate(m_ways, m_ways.begin() + round % static_cast<int>(m_ways.size()));
        m_folder = QDir::tempPath() + u"/webview2-lab-closes-%1-%2"_s.arg(GetCurrentProcessId()).arg(m_number);
        s_folders.append(m_folder);
        m_window.setAttribute(Qt::WA_ShowWithoutActivating);
        m_window.setWindowFlag(Qt::WindowStaysOnTopHint);   // A page under another program's window counts as out of sight.
        m_window.setWindowTitle(u"browser %1"_s.arg(m_number + 1));
        m_window.setGeometry(place.adjusted(8, 32, -8, -8));
        m_window.show();
        ++s_running;
    }
    ~House()
    {
        m_pages.clear();
        m_runtime.reset();
        // What is left of it would take memory from the others.
        if (m_process)
        {
            if (!hasEnded()) { TerminateProcess(m_process, 9); }
            CloseHandle(m_process);
        }
        --s_running;
    }
    House(const House&) = delete;
    House& operator=(const House&) = delete;

    Task live()
    {
        co_await begin();
        if (!m_process)
        {
            co_await Pause { LaneMs };                      // The next one may fail as quickly.
            co_return;
        }
        for (const Way& way : m_ways)
        {
            if (way.kind == Kind::Gmail && m_world.gmails >= MaxGmail) { continue; }
            co_await open(way);
        }
        for (std::size_t index = 1; index < m_pages.size() && !hasEnded(); ++index)
        {
            while (!hasEnded() && s_clock.elapsed() < m_pages.at(index)->openedAt + OpenMs) { co_await Pause { 50 }; }
            if (index == 1) { show(); }
            if (!hasEnded()) { co_await close(*m_pages.at(index)); }
        }
        // With the one in view its browser has to end as well, and in good order.
        const bool isToEnd = !hasEnded();
        if (isToEnd) { co_await close(*m_pages.front()); }
        for (const qint64 start = s_clock.elapsed(); isToEnd && !hasEnded() && s_clock.elapsed() - start < EndMs;) { co_await Pause { 50 }; }
        if (!hasEnded()) { print(u"       browser %1 is still there %2 s after its last page"_s.arg(m_number + 1).arg(EndMs / 1000)); }
        else if (!isToEnd || code() >= FirstCrashCode) { co_await tellEnd(); }
        else
        {
            ++m_side.endedWell;
            co_await Pause { 1000 };                        // The environment tells of it when Edge's helpers have gone as well.
            if (s_told.contains(m_id))
            {
                ++s_falseAlarms;
                print(u"       WRONG: browser %1 ended in good order, with the code %2, and the program took it for broken"_s.arg(m_number + 1).arg(code()));
            }
        }
    }

private:
    struct Page
    {
        Way way;
        QString profile;
        qint64 openedAt = 0;
        bool isLoaded = false;                              ///< Or there is nothing to wait for any more,
        QString problem = {};                               ///< because of this.
        std::unique_ptr<View> view;                         ///< Last, for it writes to the others.
    };

    bool hasEnded() const { return WaitForSingleObject(m_process, 0) == WAIT_OBJECT_0; }
    DWORD code() const
    {
        DWORD value = 0;
        GetExitCodeProcess(m_process, &value);
        return value;
    }
    /** How long ago. */
    qint64 endedAgo() const
    {
        FILETIME began {};
        FILETIME ended {};
        FILETIME kernel {};
        FILETIME user {};
        FILETIME now {};
        if (!GetProcessTimes(m_process, &began, &ended, &kernel, &user)) { return 0; }
        GetSystemTimeAsFileTime(&now);
        const auto ticks = [](const FILETIME& time) { return static_cast<qint64>((static_cast<quint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime); };
        return (ticks(now) - ticks(ended)) / 10'000;
    }

    Page& add(const Way& way)
    {
        const bool isGmail = way.kind == Kind::Gmail;
        const int number = static_cast<int>(m_pages.size());
        m_pages.push_back(std::make_unique<Page>(Page { .way = way, .profile = u"app-%1"_s.arg(number), .view = nullptr }));
        Page& page = *m_pages.back();
        Service service = isGmail ? m_world.gmail : Service {};
        if (!isGmail) { service.name = page.profile; }
        page.view = std::make_unique<View>(m_runtime, page.profile, service, m_world.nobody);
        QObject::connect(page.view.get(), &WebView::loadingChanged, page.view.get(), [&page](bool isLoading) { page.isLoaded = page.isLoaded || !isLoading; });
        QObject::connect(page.view.get(), &WebView::loadFailed, page.view.get(), [this, &page](LoadFailure, const QString& message)
        {
            page.problem = message;
            tellOnce(u"%1 did not load: %2"_s.arg(QLatin1StringView(page.way.words), message));
        });
        // As the program's PaceKeeper: Edge saves memory in a page out of sight. And a check makes no sound.
        page.view->setPace(way.sight == Sight::Always ? Pace::Full : Pace::Hidden);
        page.view->setMuted(way.sight == Sight::Never);
        page.view->load(isGmail ? service.url : m_world.site.page(way.kind));
        page.openedAt = s_clock.elapsed();
        return page;
    }

    void tellOnce(const QString& line)
    {
        if (m_world.told.contains(line)) { return; }
        m_world.told.insert(line);
        print(u"PAGE   "_s + line);
    }

    /** The browser, with the page that stays in view. */
    Task begin()
    {
        for (bool isToldOf = false; m_world.isStarting || gigabytesLeft() < LeastGigabytes;)
        {
            if (!m_world.isStarting && !std::exchange(isToldOf, true))
            {
                print(u"       browser %1 waits for memory, %2 GB are left"_s.arg(m_number + 1).arg(gigabytesLeft(), 0, 'f', 1));
            }
            if (m_world.isOver()) { co_return; }
            co_await Pause { 250 };
        }
        m_world.isStarting = true;
        const auto over = qScopeGuard([this] { m_world.isStarting = false; });
        const bool isForced = &m_side == &s_forced;
        // See EnvironmentOptions in WebView2Runtime.cpp. Edge takes a feature for off that is both on and off, so the program's word goes.
        qputenv("COMMSHUB_TEST_WITHOUT", isForced ? QByteArray("--disable-features=") + Feature : QByteArray());
        qputenv("COMMSHUB_TEST_SWITCHES", isForced ? QByteArray(" --enable-features=") + Feature : QByteArray());
        m_runtime = std::make_shared<Runtime>(m_world.loader, m_folder);
        Page& first = add(Ways.back());
        m_layout.addWidget(first.view->widget());
        const qint64 start = s_clock.elapsed();
        while (!first.isLoaded && s_clock.elapsed() - start < LoadMs) { co_await Pause { 50 }; }
        const auto browser = m_runtime->browser();
        m_id = browser ? browser->life.process() : 0;
        m_process = m_id ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE, m_id) : nullptr;
        if (!m_process)
        {
            print(u"       browser %1 did not start. %2"_s.arg(m_number + 1).arg(first.problem));
            co_return;
        }
        s_told.remove(m_id);                                // Windows gives such a number again.
        // What Edge has really been given.
        const QString line = commandLineOf(m_process);
        m_isAsAsked = line.isEmpty() || (isIn(line, "--enable-features=") == isForced && (!isForced || !isIn(line, "--disable-features=")));
        if (!std::exchange(m_side.isShown, true))
        {
            print(u"SHOWS  %1: %2, started with %3"_s
                      .arg(QLatin1StringView(m_side.words), m_runtime->version(), line.isEmpty() ? u"? Windows does not say"_s : line));
            m_isToShowWindows = true;
        }
        if (!m_isAsAsked)
        {
            print(u"SHOWS  WRONG: browser %1 was to have %2, and does not count: %3"_s.arg(m_number + 1).arg(QLatin1StringView(m_side.words), line));
        }
        ++m_side.browsers;
    }

    Task open(Way way)
    {
        if (way.kind == Kind::Gmail)
        {
            while (!hasEnded() && s_clock.elapsed() - m_world.lastGmail < GmailMs) { co_await Pause { 100 }; }
            if (hasEnded() || m_world.gmails >= MaxGmail) { co_return; }
            m_world.lastGmail = s_clock.elapsed();
            ++m_world.gmails;
        }
        if (hasEnded()) { co_return; }
        Page& page = add(way);
        while (!hasEnded() && !page.isLoaded && s_clock.elapsed() - page.openedAt < LoadMs) { co_await Pause { 50 }; }
        if (!page.isLoaded && !hasEnded()) { tellOnce(u"%1 did not load within half a minute"_s.arg(QLatin1StringView(way.words))); }
        else if (way.kind == Kind::Gmail && page.problem.isEmpty() && !hasEnded())
        {
            tellOnce(u"Gmail's address leads to %1%2, \"%3\""_s.arg(page.view->url().host(), page.view->url().path(), page.view->title()));
        }
        if (way.sight != Sight::Once || hasEnded()) { co_return; }
        // As when somebody looks at the app and goes back to another one.
        m_layout.addWidget(page.view->widget());
        m_layout.setCurrentWidget(page.view->widget());
        page.view->setPace(Pace::Full);
        const qint64 start = s_clock.elapsed();
        while (!hasEnded() && s_clock.elapsed() - start < SeenMs) { co_await Pause { 50 }; }
        if (hasEnded()) { co_return; }
        m_layout.setCurrentWidget(m_pages.front()->view->widget());
        page.view->setPace(Pace::Hidden);
        page.openedAt = s_clock.elapsed() - SeenMs;         // It is to be out of sight for as long as the others.
    }

    /** Before anything is closed: whether the new window is there. */
    void show()
    {
        if (hasEnded()) { return; }
        const std::optional<QStringList> names = countersOfTheNewWindow(m_folder);
        if (names)
        {
            ++m_side.looked;
            if (!names->isEmpty()) { ++m_side.counted; }
        }
        if (!m_isToShowWindows) { return; }
        const QString words = QLatin1StringView(m_side.words);
        const QString counted = !names ? u"? They can't be read"_s : names->isEmpty() ? u"nothing"_s : names->join(u", "_s);
        print(u"SHOWS  %1: of the new window, Edge's own counters name %2"_s.arg(words, counted));
        for (const QString& one : windowsIn(m_runtime->parkingWindow(), m_id)) { print(u"SHOWS  %1, out of sight: %2"_s.arg(words, one)); }
        for (const QString& one : windowsIn(reinterpret_cast<HWND>(m_window.winId()), m_id)) { print(u"SHOWS  %1, in view: %2"_s.arg(words, one)); }
    }

    /** As the program closes one that goes to sleep. */
    Task close(Page& page)
    {
        const qint64 start = s_clock.elapsed();
        const qint64 age = start - page.openedAt;
        page.view.reset();
        // The real Close() comes once the cookies have been read. One of before is an attempt to open it. The two clocks are not quite the same.
        const auto isClosed = [&]
        {
            const auto last = m_runtime->profiles().lastClosed();
            return last && last->profile == page.profile && last->agoMs <= s_clock.elapsed() - start + 100;
        };
        while (!isClosed() && !hasEnded() && s_clock.elapsed() - start < CloseMs) { co_await Pause { 10 }; }
        if (!isClosed())
        {
            const QString words = QLatin1StringView(page.way.words);
            if (!hasEnded()) { print(u"       browser %1: %2 was not closed within %3 s"_s.arg(m_number + 1).arg(words).arg(CloseMs / 1000)); }
            co_return;
        }
        if (m_isAsAsked) { ++m_side.ways.at(placeOf(page.way.kind, page.way.sight)).tries; }
        m_lastClosed = page.way;
        m_lastAge = age;
        const qint64 closed = s_clock.elapsed();
        while (!hasEnded() && s_clock.elapsed() - closed < AfterMs) { co_await Pause { 50 }; }
    }

    /** Of the main process. Those of pages that broke lie there as well, so an old one is none of its. */
    QFileInfo dump() const
    {
        const QFileInfo newest = QDir(m_folder + u"/EBWebView/Crashpad/reports"_s).entryInfoList({ u"*.dmp"_s }, QDir::Files, QDir::Time).value(0);
        return newest.exists() && newest.lastModified().msecsTo(QDateTime::currentDateTime()) < endedAgo() + DumpMs ? newest : QFileInfo();
    }

    /** At once what is known, and then what it has left. */
    Task tellEnd()
    {
        const auto last = m_runtime->profiles().lastClosed();
        QString words = u"no page had been closed"_s;
        QString after;
        if (m_lastClosed && last)
        {
            words = u"%1, open for %2 s"_s.arg(QLatin1StringView(m_lastClosed->words)).arg(m_lastAge / 1000);
            after = u" %1 ms after Close()"_s.arg(last->agoMs - endedAgo());
        }
        const bool isToCount = m_isAsAsked && code() != NoMemoryCode;
        if (isToCount) { ++(m_lastClosed ? m_side.ways.at(placeOf(m_lastClosed->kind, m_lastClosed->sight)).ends : m_side.endsBefore); }
        print(u"END    %1: %2. Edge's main process %3 ended%4, with the code 0x%5"_s
                  .arg(QLatin1StringView(m_side.words), words, QString::number(m_id), after, QString::number(code(), 16).toUpper()));
        // The program hears of it a moment later, and the dump is written by another process.
        QFileInfo found;
        for (int tries = 0; tries < 40 && (!found.exists() || !s_told.contains(m_id)); ++tries)
        {
            co_await Pause { 250 };
            found = dump();
        }
        if (!s_told.contains(m_id)) { print(u"       WRONG: the program has not said that its browser broke"_s); }
        if (!found.exists())
        {
            print(u"       It has left no dump"_s);
            co_return;
        }
        co_await Pause { 1000 };                            // All of it.
        QFile file(found.filePath());
        const bool isNamed = file.open(QIODevice::ReadOnly) && file.readAll().contains("WebView2MinimalFrame");
        const QDir kept(qEnvironmentVariable("RUNNER_TEMP", QDir::tempPath()) + u"/crashes"_s);
        const QString name = u"edge-%1.dmp"_s.arg(++s_dumps, 2, 10, u'0');
        if (isNamed && isToCount) { ++m_side.named; }
        kept.mkpath(u"."_s);
        file.close();
        const bool isKept = QFile::copy(found.filePath(), kept.filePath(name));
        print(u"       Its dump, %1 KB, %2 the new window WebView2MinimalFrame%3"_s
                  .arg(QString::number(found.size() / 1024), isNamed ? u"names"_s : u"does not name"_s, isKept ? u", and is kept as "_s + name : QString()));
    }

    World& m_world;
    const int m_number;
    Side& m_side;
    std::vector<Way> m_ways;
    QString m_folder;
    QWidget m_window;
    QStackedLayout m_layout { &m_window };
    std::shared_ptr<Runtime> m_runtime;
    std::vector<std::unique_ptr<Page>> m_pages;             ///< The first is the one in view.
    DWORD m_id = 0;
    HANDLE m_process = nullptr;
    bool m_isAsAsked = false;                               ///< It has the switches that it was to have. Else it counts for nothing.
    bool m_isToShowWindows = false;
    std::optional<Way> m_lastClosed;
    qint64 m_lastAge = 0;
};

/** One browser after the other, in the same place of the screen. */
Task lane(World& world, int number, QRect place)
{
    co_await Pause { number * LaneMs };
    while (!world.isOver())
    {
        House house(world, place);
        co_await house.live();
        co_await Pause { 500 };
    }
}

// ---- The result --------------------------------------------------------------------------------------------------------

/** The exit code. */
int conclude()
{
    for (const Side* const side : { &s_forced, &s_ours })
    {
        for (std::size_t index = 0; index < Ways.size(); ++index)
        {
            const Tally& tally = side->ways.at(index);
            print(u"WAY    %1 | %2 : %3 closed, %4 ends"_s
                      .arg(QLatin1StringView(side->words), -26).arg(QLatin1StringView(Ways.at(index).words), -46).arg(tally.tries, 3).arg(tally.ends));
        }
        print(u"WAY    %1 | %2 : %3 closed, %4 ends, and %5 more before any page was closed. %6 browsers, %7 of them ended in good order"_s
                  .arg(QLatin1StringView(side->words), -26).arg(u"all of them"_s, -46).arg(side->tries(), 3).arg(side->ends() - side->endsBefore)
                  .arg(side->endsBefore).arg(side->browsers).arg(side->endedWell));
    }
    for (const Side* const side : { &s_forced, &s_ours })
    {
        print(u"SHOWS  %1: Edge's own counters name the new window in %2 of %3 browsers"_s
                  .arg(QLatin1StringView(side->words)).arg(side->counted).arg(side->looked));
    }
    if (s_falseAlarms > 0) { print(u"SAYS   WRONG: the program took %1 browsers for broken that had ended in good order"_s.arg(s_falseAlarms)); }

    if (s_ours.counted > 0) { print(u"SAYS   THE PROGRAM'S SWITCH DOES NOT TURN THE NEW WINDOW OFF: Edge's own counters still name it"_s); }
    if (s_ours.ends() > 0)
    {
        print(u"SAYS   EDGE ENDED %1 TIMES WITH THE PROGRAM'S OWN SWITCHES, and %2 times with the new window forced on. The dumps name that window "
              "%3 and %4 times"_s.arg(s_ours.ends()).arg(s_forced.ends()).arg(s_ours.named).arg(s_forced.named));
        return 1;
    }
    const int ends = s_forced.ends() - s_forced.endsBefore;
    if (ends == 0)
    {
        print(u"SAYS   THIS RUN PROVES NOTHING: EDGE DID NOT END ONCE AFTER A CLOSING WITH THE NEW WINDOW FORCED ON EITHER"_s);
        return 0;
    }
    if (s_ours.tries() == 0)
    {
        print(u"SAYS   THIS RUN PROVES NOTHING: NO PAGE WAS CLOSED WITH THE PROGRAM'S OWN SWITCHES"_s);
        return 0;
    }
    // How likely it is that every one of them falls on this side, if the switch makes no difference.
    double luck = 1.0;
    for (int one = 0; one < ends; ++one) { luck *= static_cast<double>(s_forced.tries() - one) / (s_forced.tries() + s_ours.tries() - one); }
    print(u"SAYS   With the new window forced on Edge ended after %1 of %2 closings, and with the program's own switches after none of %3. "
          "If the switch made no difference, that would be so in %4 of 100 runs"_s
              .arg(ends).arg(s_forced.tries()).arg(s_ours.tries()).arg(luck * 100.0, 0, 'f', 1));
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    Engine::prepareProcess(argc, argv);
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    s_clock.start();
    qInstallMessageHandler(hear);

    World world;
    world.minutes = argc > 1 ? std::max(1, std::atoi(argv[1])) : world.minutes;
    world.lanes = argc > 2 ? std::clamp(std::atoi(argv[2]), 1, 20) : world.lanes;
    QString problem;
    const std::optional<LoaderApi> loader = loadLoader(&problem);
    const auto gmail = std::ranges::find(builtInServices(), u"gmail"_s, &Service::id);
    if (!loader || !world.site.listen() || gmail == builtInServices().end())
    {
        print(u"SAYS   THIS RUN PROVES NOTHING: %1"_s.arg(problem.isEmpty() ? u"THERE IS NO SERVER FOR ITS PAGES, OR NO GMAIL IN THE PROGRAM"_s : problem));
        return 0;
    }
    world.loader = *loader;
    world.gmail = *gmail;
    print(u"%1 minutes, %2 browsers at the same time, %3 GB of memory left"_s.arg(world.minutes).arg(world.lanes).arg(gigabytesLeft(), 0, 'f', 1));

    const QRect screen = QApplication::primaryScreen()->availableGeometry();
    const int columns = std::max(1, (world.lanes + 1) / 2);
    const QSize size(screen.width() / columns, screen.height() / 2);
    std::vector<Task> lanes;
    lanes.reserve(static_cast<std::size_t>(world.lanes));
    for (int number = 0; number < world.lanes; ++number)
    {
        lanes.push_back(lane(world, number, QRect(screen.topLeft() + QPoint(number % columns * size.width(), number / columns * size.height()), size)));
    }
    for (Task& one : lanes) { one.start(); }

    double least = gigabytesLeft();
    QTimer minute;
    QObject::connect(&minute, &QTimer::timeout, &app, [&least]
    {
        least = std::min(least, gigabytesLeft());
        if (s_clock.elapsed() / 1000 % 60 >= 5) { return; }
        print(u"       %1 browsers, %2 GB of memory left, %3 at the least. Forced on: %4 closed, %5 ends. The program's: %6 closed, %7 ends"_s
                  .arg(s_running).arg(gigabytesLeft(), 0, 'f', 1).arg(least, 0, 'f', 1)
                  .arg(s_forced.tries()).arg(s_forced.ends()).arg(s_ours.tries()).arg(s_ours.ends()));
    });
    minute.start(5'000);
    QTimer over;
    QObject::connect(&over, &QTimer::timeout, &app, [&world]
    {
        const bool isLate = s_clock.elapsed() > world.minutes * 60'000LL + 30'000;
        if (isLate && s_running > 0) { print(u"       %1 browsers are not done in time"_s.arg(s_running)); }
        if (isLate || (s_running == 0 && world.isOver())) { QCoreApplication::quit(); }
    });
    over.start(1'000);
    QApplication::exec();

    print(u"%1 browsers in all, %2 openings of Gmail's page, %3 GB of memory left at the least"_s
              .arg(s_forced.browsers + s_ours.browsers).arg(world.gmails).arg(least, 0, 'f', 1));
    const int code = conclude();
    // A build machine is thrown away.
    const bool isToTidy = s_running == 0 && !qEnvironmentVariableIsSet("GITHUB_ACTIONS");
    for (const QString& folder : std::as_const(s_folders)) { if (isToTidy) { QDir(folder).removeRecursively(); } }
    std::fflush(stdout);
    std::_Exit(code);                                       // Some browsers may still be there, each in the middle of something.
}
