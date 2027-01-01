/**
 * @file webview2_lab.cpp
 * @brief Measures how the installed Edge WebView2 behaves where its documentation is silent. It talks to Edge directly, not
 *        through the app, and nothing in it can pass or fail: the log is the result.
 *
 * QUESTIONS
 *  A. A profile's last page is closed and a new one opened. How often is a cookie, localStorage or IndexedDB entry lost, and
 *     how does that depend on the time in between, on the age of the entry and on other pages in the same browser process?
 *  B. Which way of closing and opening prevents it, and what does it cost?
 *  C. How long after the close does Edge still write to the profile's files and hold them? Which call writes cookies at once?
 *  D. alert, confirm, prompt and an objecting beforeunload in a page that is visible, hidden or minimised: does it stand still?
 *  E. Under which name does Edge start a second download of the same file?
 *  F. What counts as a click for a page: which of the ways to ask a page something, or to tell it something, gives it what
 *     only a click may give (new windows, the clipboard, full screen)? And which of them does the page notice?
 *  G. Session cookies end with their profile's last page. Which of them come back exactly when they are read before the close
 *     and written back before the first navigation, and with which calls?
 *  H. The knock. A lasting cookie of a site that does not exist is looked up before the first navigation. Does it say
 *     whether the profile has its cookies this time?
 *  I. All of the repair together: wait until nobody has the cookie file open, knock, write the session cookies back. Also what
 *     the question about the file does to Edge if it comes at the very moment in which Edge opens it.
 *  J. A frame of another site that hangs when its page is to go elsewhere. Edge lets such a page go after a moment. Does it
 *     still do so once the program has asked the page something over DevTools? And does a new page help?
 *  K. What stops the program. Edge's library ends the whole program when one of its own checks fails. Which calls hit one? Does
 *     it matter how the page was treated before? And does what the app does now stay clear of them?
 *  L. Session cookies while the pages of a profile change. An app that hung, and had a window open, was closed and opened again
 *     in the same moment, and its new page had lost all of them. Which step drops them: the close of the page, that of its
 *     window, or the making of the new page? Does it take the window, the hanging, or that the page itself opened the window?
 *  M. The short checks. A mail that sleeps is opened for a moment every few minutes, gets new cookies and closes again, and another
 *     app's page stays open all the time. Is there ever an old cookie after 300 of these? And how much does Edge itself grow?
 *
 * WHICH OF THEM
 *  webview2_lab.exe [letters] [--quick]. Without letters F to J. A case that another one is compared with runs as well,
 *  whatever its letter. "all" takes 19 minutes, F to J take 7. K takes 4 of its own, when all others are done. L alone takes 5,
 *  and should run alone, or the times between its steps are those of a busy PC. M takes up to 7.
 *
 * THE LOG
 *  "CASE <letter> <words> : <count> of <rounds> | details", once per case, all together at the end (and once before that, in
 *  case the program does not get there). The count is
 *    A, B, C  rounds in which the new page had lost a cookie that was meant to last (session cookies count separately);
 *    D        pages that stood still;
 *    E        downloads that did not start;
 *    G        rounds in which a session cookie did not come back exactly as it had been;
 *    H, I     as A, B and C, but a missing session cookie is a loss wherever the way is meant to keep it;
 *    J        rounds in which the page was still there when nobody waited any longer;
 *    K        rounds in which the program was stopped. "stopped" comes with the exit code and the call or event it was in, "hung"
 *             with what it was doing. "0x..." behind the name of a call is what that call returned;
 *    L        rounds in which a session cookie was gone at the end that the first page had. Then come, in words, the step after
 *             which it was missed first, and what else was gone. "the lasting one still there": Edge has only ended the session,
 *             and the profile lived on. "gone as well": the profile itself went, and the next page got a new one;
 *    M        openings in which the page came back without one of the cookies of the time before, or with an older one. The details say
 *             which. Its "COST" lines give the memory of a browser process with all its children: one page of another app is open in it,
 *             and that of the mail has just been closed;
 *    any      where the words of a case make a statement ("the profile died", "counts as clicked"), rounds in which it was true.
 *  "TIME" lines count from the close and give median, smallest and largest; "seen in" says how often it happened at all.
 *  "COST" lines give memory and processes, "LOSS" lines describe the first few losses of each case as they happen.
 *  "stuck" rounds count as none: Edge gave no page, or did not even take the cookie.
 *
 * WHAT A NUMBER PROVES
 *  - "control: the same page loaded again" must lose nothing. If it does, the lab is wrong and so is all the rest.
 *  - "browser killed right after the cookie was set" must lose the younger cookies. If it does not, Edge writes at once, and
 *    a flush can prove nothing.
 *  - A remedy (B) that loses nothing proves something only if "new page at once" loses a lot in the same setting. The
 *    SUMMARY works that out: "KEPT ALL" is proof, "NO PROOF" could be luck. "kept all" in small letters has no control.
 *  - "old profile still in use": the session cookie was there again, so the old profile had never ended. Such a round says
 *    nothing about profiles that end and start again. It is the aim of the ways that keep the profile, and of no other. The
 *    sign itself is worthless if "browser killed after flush" shows it too: then Edge brings session cookies back.
 *  - F: "nothing at all" must never count as clicked, and "a real click" always must. "no answer" is neither.
 *  - G: "nothing written back" must bring none of them back. "http" and "https" are pages of this PC under names that Edge is
 *    told to look for here. Chromium trusts localhost like https, so Secure cookies work on both; only the https names show
 *    what a real address has as well: port 443, a site made of two parts, and cookies that know they came by https. No real
 *    server, no account and no tracking protection is part of it. On http the cookie "written by the page" is refused, and with
 *    it all others of the same call: it claims to be secure and came by http, which happens on localhost only.
 *  - H: a round in which the marker was there and cookies were lost all the same is one that a repair would miss.
 *  - I: "held by this program" must lose, or Edge does not mind that somebody has its file open, and the rest proves nothing.
 *    "held for the first ... ms" is where a marker may be there and other cookies not: H's lines on the marker say how often. The
 *    app looks in the whole list. "lock file of localStorage": read the localStorage figures; the count is of cookies only.
 *  - C: "browser killed 6 s" and "35 s after the cookie was set": cookies and localStorage that are gone then were lost to a power
 *    cut. The app has cookies written; for localStorage there is no such call.
 *  - J: "its frame lets it go" must never be held, or it is not the frame that holds the page. The frame hangs for 10 s, and
 *    after 5 s the page counts as held.
 *  - K: the child that stops on purpose must be stopped every time and the one that hangs must be hung, or nothing else would have
 *    been noticed either. "as in the crash" is what the app's self-test did when it was stopped: a page that was put away, was
 *    asked everything over DevTools, objects to being left, may not open Edge's own boxes, and gets a Reload(). "as before the
 *    crash" is how the app had treated a page until then, though no self-test had ever had a frame in one: on screen, asked by
 *    ExecuteScript, as its frame was, without an objection, with Edge's own boxes, and with DevTools' Page.reload. The words
 *    after that name what is different. If "as in the crash" is never stopped, the lab lacks what matters, and the cases beside
 *    it say nothing about the reason. "page closed in the answer to a DevTools command" has stopped the self-test as well.
 *  - K: "the app now" takes no handler off anything, and makes no call to a page after its browser. These may never be stopped.
 *    Such a case proves something only when the old way beside it is stopped. When both go on, the old way was no danger there.
 *    A page whose process goes has a frame, a notification and a question open.
 *  - K: "no result" means that the event of the case never came, or that Edge gave no page in time. Neither says anything.
 *  - L: "nothing is closed" must never lose them, and "everything is closed" always must, or the lab cannot see what it is to
 *    see. "as the app did it" is what was seen on Windows once. If that one loses none in 30 rounds and more, the moment is so
 *    short that this lab does not hit it, and L says nothing about the reason. The LOSS lines and the first words behind the
 *    count name the step. The lines "L SAYS" at the end put the cases side by side and draw the conclusions.
 *  - L: "nobody looks before the end" is the same without the questions in between, should these make a difference.
 *  - L: "our cookie" is the session cookie by which the app notices that Edge has dropped the others. If it is ever there while
 *    they are gone, or gone while they are there, the app's repair does not work, and "L SAYS" tells so.
 *  - M: "nothing written back" must lose the session cookies every time and the lasting one never, or the lab can't see a loss. An old
 *    cookie in "as the app does it" is a lost sign-in, and one is too many. It opens once in about a second what the app opens once in
 *    five minutes, and the page is a small one. So its memory is what Edge keeps of a profile that came and went, and not what
 *    a real mail leaves behind in it. "M SAYS" holds the growth against 60 MB, which is what an open mail costs: a check that has cost more
 *    than that within a day saves nothing. Look at the COST lines as well. What grows in the first openings and then no more is no leak.
 *  - A newest cookie "with an earlier value" means that the file was read before the last write; the old cookie missing as
 *    well means that the file could not be opened at all.
 *
 * HOW IT WORKS
 *  Every lane is a thread with its own apartment, message loop and profile, so a lane that hangs stops no other. Lanes with
 *  the same data folder share one browser process, as the apps of Comms Hub do. A lane goes through all its cases in turn and
 *  then starts over, and each lane starts at another case. So a slow minute of the PC spoils no single case, and when time
 *  runs out every case has about the same number of rounds. A round stores new values, so it cannot find those of the last one.
 *  The lanes are plain threads and create no QObject: Qt never hears of them, and COM and their message loop are their own.
 *  Each wait has a limit. If a thread still hangs at the end, a job object ends this program and every Edge process it started.
 *  K starts this program again for each round, with a folder and so a browser process of its own, four at a time. Such a child
 *  writes down each step before it takes it. When it has ended, or its time is up, its parent reads how far it came.
 */
#include "engine/webview2/ComSupport.h"

#include <psapi.h>
#include <timeapi.h>
#include <tlhelp32.h>

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QHostAddress>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QStringList>
#include <QSysInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace Qt::StringLiterals;

namespace hub::webview2
{

// Interfaces that the app itself does not use.
#define LAB_IID(Interface) \
    template <> \
    inline const IID& iidOf<Interface>() \
    { \
        return IID_##Interface; \
    }

LAB_IID(ICoreWebView2_2)
LAB_IID(ICoreWebView2_3)
LAB_IID(ICoreWebView2_11)
LAB_IID(ICoreWebView2GetCookiesCompletedHandler)
LAB_IID(ICoreWebView2TrySuspendCompletedHandler)
LAB_IID(ICoreWebView2WebMessageReceivedEventHandler)

#undef LAB_IID

namespace
{

// ------------------------------------------------------------------------------------------------------------- the plan

/** The same two values as in WebView2Runtime.cpp. */
constexpr auto OldestRuntime = L"110.0.1587.40";
constexpr auto AppSwitches = L"--autoplay-policy=no-user-gesture-required --disk-cache-size=67108864";
/** Chromium then keeps a profile loaded until the browser process ends. Undocumented: an experiment, not advice. */
constexpr auto KeepProfilesSwitch = " --disable-features=DestroyProfileOnBrowserClose"_L1;

constexpr int SharedLanes = 8;
constexpr int LongLanes = 2;
constexpr int SwitchLanes = 2;
constexpr int AloneLanes = 5;
constexpr int CostProfiles = 5;
constexpr int ChangeLanes = 3;

constexpr int StartMs = 60000;    ///< For an environment or a controller; the first one starts the browser process.
constexpr int LoadMs = 15000;
constexpr int AnswerMs = 8000;
constexpr int StillMs = 3000;     ///< A page that is silent for this long stands still.
constexpr int HoldLimitMs = 5000; ///< The longest wait for the cookie file.
constexpr int WatchMs = 8000;     ///< How long files are watched after a close.
constexpr int KnockAgainMs = 100;
constexpr int MaxPictures = 12;
constexpr int MaxPictureBytes = 60 * 1024;
constexpr qint64 OthersMs = 60000; ///< How long after their end the lanes that share a browser process are waited for.
constexpr int MaxLossesTold = 4;  ///< Rounds with a loss that are described, per case.
constexpr int MaxStuck = 5;       ///< A case that got stuck this often is not tried again: it would eat the time of the others.

/** Times of the whole run, in milliseconds since its start, and the number of rounds. */
struct Plan
{
    int settle = 2000;            ///< Between the cookie "seconds before" and the close.
    int longSettle = 12000;       ///< The same for the lanes that repeat what the app's self-test did when it lost a cookie.
    int oldAge = 33000;           ///< Chromium writes new cookies to disk after 30 s at the latest.
    int sharedRotations = 5;
    int pairRotations = 40;
    int longRotations = 40;
    int switchRotations = 10;
    int aloneRotations = 6;
    int watches = 2;
    int boxRounds = 2;
    int touchRounds = 3;
    int jarRounds = 4;
    int heldRounds = 3;
    int stopRounds = 3;
    int changeRounds = 1000;
    int openings = 300;
    qint64 sharedEnd = 420000;    ///< No lane that shares a browser process starts a round after this.
    qint64 boxEnd = 560000;
    qint64 aloneEnd = 770000;
    qint64 changeEnd = 270000;    ///< L begins no round after this.
    qint64 openEnd = 400000;      ///< M opens nothing after this.
    qint64 limit = 860000;        ///< Everything but K ends here, whatever hangs.
    qint64 stopTime = 210000;     ///< Counted from the start of K. No child begins after this.
};

constexpr Plan FullPlan {};
/** For F to M alone. Old and new cookies have always been lost together, so there is no need to let them grow old. */
constexpr Plan ShortPlan { .settle = 300, .oldAge = 2000, .sharedRotations = 100, .aloneRotations = 100, .watches = 0, .sharedEnd = 280000,
                           .boxEnd = 280000, .aloneEnd = 375000, .limit = 450000 };
/** For trying out the program itself: one turn of everything. */
constexpr Plan QuickPlan { .settle = 300, .longSettle = 1000, .oldAge = 1500, .sharedRotations = 1, .pairRotations = 2, .longRotations = 1,
                           .switchRotations = 1, .aloneRotations = 1, .watches = 1, .boxRounds = 1, .touchRounds = 1, .jarRounds = 1,
                           .heldRounds = 1, .stopRounds = 1, .changeRounds = 1, .openings = 10, .sharedEnd = 90000, .boxEnd = 90000,
                           .aloneEnd = 150000, .changeEnd = 90000, .openEnd = 90000, .limit = 180000 };

// ------------------------------------------------------------------------------------------------------- pages and server

/** Reports through Edge's message channel, so that neither a script call nor a server stands between a page and its lane. */
constexpr char PageHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Lab</title>
<body style="font: 24px sans-serif; background: #bfe3ff">Lab page
<script>
"use strict";
const ages = ["now", "two", "old"];
const bridge = window.chrome.webview;
const say = (kind, more) => bridge.postMessage({ kind, active: navigator.userActivation.hasBeenActive, ...more });
const settled = (request) => new Promise((resolve, reject) => {
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
});
// A database that never answers may not keep the page from saying what became of the cookies.
const inTime = (work) => Promise.race([work, new Promise((resolve, reject) => setTimeout(() => reject("no answer in 4 s"), 4000))]);
const opening = (() => {
    const request = indexedDB.open("lab", 1);
    request.onupgradeneeded = () => request.result.createObjectStore("marks");
    return settled(request);
})();
const state = async (sent) => {
    const local = {}, base = {};
    try {
        for (const age of ages) { local[age] = localStorage.getItem(age) ?? ""; }
    } catch (error) { local.error = String(error); }
    try {
        const database = await inTime(opening);
        for (const age of ages) { base[age] = (await inTime(settled(database.transaction("marks").objectStore("marks").get(age)))) ?? ""; }
    } catch (error) { base.error = String(error); }
    return { sent, own: document.cookie, local, base };
};
const orders = {
    mark: async ({ age, value }) => {
        let problem = "";
        try {
            const change = (await inTime(opening)).transaction("marks", "readwrite");
            change.objectStore("marks").put(value, age);
            await inTime(new Promise((resolve, reject) => { change.oncomplete = resolve; change.onerror = () => reject(change.error); }));
        } catch (error) { problem = "IndexedDB did not store: " + error; }
        await fetch("/mark?name=server-" + age + "&value=" + value, { cache: "no-store" });
        localStorage.setItem(age, value);
        document.cookie = "page-" + age + "=" + value + "; Max-Age=86400; Path=/; SameSite=Lax";
        if (age === "two") { document.cookie = "session=" + value + "; Path=/; SameSite=Lax"; }
        // What Edge does not send back now it never had, and that is no loss.
        const sent = (await (await fetch("/cookies", { cache: "no-store" })).text()).split("; ");
        say("marked", { problem, stored: sent.includes("page-" + age + "=" + value) && sent.includes("server-" + age + "=" + value) });
    },
    cookie: ({ name }) => {
        document.cookie = name + "=1; Max-Age=86400; Path=/; SameSite=Lax";
        say("marked", { stored: document.cookie.includes(name + "=1") });
    },
    read: async () => { say("marks", await state(await (await fetch("/cookies", { cache: "no-store" })).text())); },
    ping: ({ id }) => say("pong", { id }),
    arm: () => {
        addEventListener("beforeunload", (event) => event.preventDefault());
        say("armed");
    },
    alert: () => { alert("Lab"); say("answer", { value: "nothing, as always" }); },
    confirm: () => say("answer", { value: String(confirm("Lab")) }),
    prompt: () => say("answer", { value: String(prompt("Lab", "suggested")) }),
    leave: () => { location.href = "mailto:?subject=Lab"; },
    download: ({ name }) => {
        const link = document.createElement("a");
        link.href = "/file?name=" + name;
        link.download = "";
        document.body.append(link);
        link.click();
        link.remove();
    }
};
bridge.addEventListener("message", (event) => orders[event.data.order](event.data));
state(atob("%COOKIES%")).then((now) => say("loaded", now));
</script>
)html";

/** F: a page with two frames. Each of the three says on its own what it may do, once the program has let it go on. */
constexpr char TouchHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Lab</title>
<style>
    body { margin: 0; font: 16px sans-serif; background: #bfe3ff; }
    iframe { position: absolute; top: 140px; width: 200px; height: 120px; border: 0; background: #fff; }
</style>
<body>Lab page
<script>
"use strict";
const here = new URLSearchParams(location.search);
const id = here.get("id"), role = here.get("role"), tries = here.get("tries");
const say = (kind, more) => fetch("/say?" + new URLSearchParams({ id, text: JSON.stringify({ kind, role, ...more }) }), { cache: "no-store" });
const rest = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const inTime = (work) => Promise.race([work, rest(2000).then(() => { throw new Error("no answer in 2 s"); })]);
const state = () => ({ active: navigator.userActivation.isActive, been: navigator.userActivation.hasBeenActive });
const outcomeOf = async (work, done) => {
    try { await inTime(work()); return done; } catch (error) { return "refused, " + error.name + " (" + error.message + ")"; }
};
const names = (object) => object ? Object.getOwnPropertyNames(object).sort().join(" ") : "";
const signs = () => {
    // With "Runtime.enable" DevTools reads what a page writes to its console, and a page can see that.
    let read = false;
    const bait = new Error("Lab");
    Object.defineProperty(bait, "stack", { get() { read = true; return ""; } });
    console.debug(bait);
    return { bridge: typeof window.chrome?.webview, bridgeHas: names(window.chrome?.webview), chromeHas: names(window.chrome),
             driver: String(navigator.webdriver), agent: navigator.userAgent, consoleRead: read, globals: names(window),
             brands: (navigator.userAgentData?.brands ?? []).map((one) => one.brand).join(", ") };
};
if (role === "main") {
    for (const [name, host, left] of [["same", location.hostname, 10], ["other", "localhost", 230]]) {
        const frame = document.createElement("iframe");
        frame.name = name;
        frame.allow = "clipboard-write";
        frame.style.left = left + "px";
        frame.src = "http://" + host + ":" + location.port + "/touch?" + new URLSearchParams({ id, role: name, tries });
        document.body.append(frame);
    }
}
(async () => {
    await say("ready", state());
    while (await (await fetch("/go?id=" + id, { cache: "no-store" })).text() !== "go") { await rest(50); }
    const now = state();
    const more = { focus: document.hasFocus() };
    if (role === tries) {
        more.clipboard = await outcomeOf(() => navigator.clipboard.writeText("Lab"), "written");
        // Last, because opening a window uses the click up.
        more.window = window.open("/blank?from=" + role, "_blank") ? "gave a window" : "gave null";
    }
    if (tries === "full" && role === "main") {
        more.full = await outcomeOf(() => document.documentElement.requestFullscreen(), "granted");
    }
    if (tries === "signs") { more.signs = signs(); }
    await say("done", { ...now, ...more });
})();
</script>
)html";

/** G: sets cookies and asks for them from several places. The orders come by Edge's message channel. */
constexpr char JarHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Lab</title>
<body style="font: 24px sans-serif; background: #bfe3ff">Lab page
<script>
"use strict";
const bridge = window.chrome.webview;
const say = (kind, more) => bridge.postMessage({ kind, ...more });
const ask = async (address) => (await fetch(address, { cache: "no-store", credentials: "include" })).text();
const orders = {
    bake: async ({ address, script }) => {
        await ask(address);
        // As the sign-in library of Outlook and Teams keeps its key.
        if (script) { document.cookie = script; }
        say("baked");
    },
    look: async ({ places }) => {
        const seen = {};
        for (const [name, address] of Object.entries(places)) {
            try { seen[name] = await ask(address); } catch (error) { seen[name] = String(error); }
        }
        say("seen", { seen });
    },
    go: ({ address }) => { location.href = address; }
};
bridge.addEventListener("message", (event) => orders[event.data.order](event.data));
say("loaded", { sent: atob("%COOKIES%"), own: document.cookie });
</script>
)html";

/** A page with a frame of another site, which is asked before the page may go. That needs no click: only a box does. */
constexpr char HeldHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Lab: held</title>
<body>
<script>
"use strict";
const query = new URLSearchParams(location.search);
if (query.get("role") === "frame") {
    addEventListener("beforeunload", () => { for (const end = Date.now() + Number(query.get("busy")); Date.now() < end;) { } });
    parent.postMessage("armed", "*");
} else {
    const bridge = window.chrome.webview;
    if (query.has("frame")) {
        addEventListener("message", () => bridge.postMessage({ kind: "armed" }));
        bridge.addEventListener("message", (event) => { location.href = event.data.to; });
        document.body.append(Object.assign(document.createElement("iframe"), { src: query.get("frame") }));
    }
    bridge.postMessage({ kind: "loaded" });
}
</script>
)html";

/** L and M: opens a window when it is told to, and hangs when it is told to, but not for ever: its process may outlive it. */
constexpr char ChangeHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Lab: change</title>
<body>Lab page
<script>
"use strict";
const bridge = window.chrome.webview;
const round = new URLSearchParams(location.search).get("round");
if (round) {
    document.cookie = "by-page=" + round + "; Path=/; SameSite=Lax";
    localStorage.setItem("round", round);
}
bridge.addEventListener("message", (event) => {
    if (event.data.order === "window") { window.open(event.data.address, "_blank", "width=420,height=320"); }
    if (event.data.order !== "hang") { return; }
    bridge.postMessage({ kind: "hanging" });
    const next = new MessageChannel(); // No timer: those of a page that nobody sees are late.
    next.port1.onmessage = () => { for (const end = Date.now() + 20000; Date.now() < end;) { } };
    next.port2.postMessage("");
});
bridge.postMessage({ kind: "loaded", sent: atob("%COOKIES%"), local: localStorage.getItem("round") ?? "" });
</script>
)html";

/** K: a page with frames, or one that does a single thing by itself, a moment after it has loaded. */
constexpr char StopsHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Lab: stops</title>
<body>Lab page
%FRAMES%
<script>
"use strict";
const query = new URLSearchParams(location.search);
const deeds = {
    notify: async () => {
        await Notification.requestPermission();
        const shown = new Notification("Lab");
        setTimeout(() => shown.close(), 500);
    },
    tell: async () => {
        await Notification.requestPermission();
        window.shown = new Notification("Lab");
    },
    download: () => {
        const link = Object.assign(document.createElement("a"), { href: "/file?name=plain", download: "" });
        document.body.append(link);
        link.click();
    },
    close: () => window.close()
};
if (query.has("objects")) { addEventListener("beforeunload", (event) => event.preventDefault()); }
if (query.has("does")) { addEventListener("load", () => setTimeout(deeds[query.get("does")], 300)); }
</script>
)html";

/** The https addresses are this PC as well. Nobody vouches for this identity, so its key need not be a secret. */
constexpr char CertificateDer[] =
    "MIIDajCCAlKgAwIBAgIUBwljfc0muJzzhVHM/e46nme+CFYwDQYJKoZIhvcNAQELBQAwGDEWMBQGA1UEAwwNQ29tbXMgSHViIGxhYjAgFw0yNjEyMjgw"
    "NDQ2MzlaGA8yMTI2MTIwNDA0NDYzOVowGDEWMBQGA1UEAwwNQ29tbXMgSHViIGxhYjCCASIwDQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEBAJuBvJzM"
    "EXGXBwKuYYKAXdZ6w1prMm/Nia4ZJrN9UeAQ1SQ79o97psMDgA3nCWBtaVTcGAJ9dZmyXTw3/+kC2e8+esb58lUS8LJqeZevss9m1+ucpavaj0ixnIR2"
    "YVAF0hmMoJX/9zA7Xx4iG3u20YHXpf4HA2v5OOwI88e6LuB4Mq8VOs0IhgLRi+NVV61ttI0F/YOiCgLWM4iTcGdKRMgY7uonAKqrHGX1I0ZUh0ci+gwk"
    "c9YaO4f4IMheYuLTg9ZDxXOz9EcaRll6hHDdYfmgPHDdpL/yjHjyx6llttwEDRC93kCkFDprDq+Dd47/h209ekI/esu9HpUML0Z9+FcCAwEAAaOBqTCB"
    "pjAdBgNVHQ4EFgQUKOETNxR3NOyBKLz4xVUACfYQtdUwHwYDVR0jBBgwFoAUKOETNxR3NOyBKLz4xVUACfYQtdUwDwYDVR0TAQH/BAUwAwEB/zBTBgNV"
    "HREETDBKgghsYWIudGVzdIIKKi5sYWIudGVzdIIMYXBwLmxhYi50ZXN0ghBzdWIuYXBwLmxhYi50ZXN0ghJ3d3cuZWxzZXdoZXJlLnRlc3QwDQYJKoZI"
    "hvcNAQELBQADggEBAHSO8/DqAUyAew/g2YN1qxijzd2fH/sIW3H6CJxRzgDdPn0z+0dksYo85WxHfT0Zfq/UPEdK2uXr4yrGw4d8JGEX8zehF2Ni+4TF"
    "z7RekfBW/rdrZ5yaLbQ+lF/2nkPk8gbkoh+/HLvApk7shj7oNveQJYsQFCNtyautviQKYfsfoLt0qb+CpQamQQK3iGXcBVg1QuswhyrYw8F7nd+yq5m9"
    "wdk4wmrV4tmqMy4+YMdcIGGM/bT5tcm1QAhNiGdA4NkPjRlsmKdDhWFjwg21WVlH+v6ENA3yq5Bgk6+u0YCCb3w08N2yldJAYp45AvxAnG7tT1e/kxQm"
    "0LQdDwNcnTE=";
constexpr char KeyDer[] =
    "MIIEpAIBAAKCAQEAm4G8nMwRcZcHAq5hgoBd1nrDWmsyb82Jrhkms31R4BDVJDv2j3umwwOADecJYG1pVNwYAn11mbJdPDf/6QLZ7z56xvnyVRLwsmp5"
    "l6+yz2bX65ylq9qPSLGchHZhUAXSGYyglf/3MDtfHiIbe7bRgdel/gcDa/k47Ajzx7ou4HgyrxU6zQiGAtGL41VXrW20jQX9g6IKAtYziJNwZ0pEyBju"
    "6icAqqscZfUjRlSHRyL6DCRz1ho7h/ggyF5i4tOD1kPFc7P0RxpGWXqEcN1h+aA8cN2kv/KMePLHqWW23AQNEL3eQKQUOmsOr4N3jv+HbT16Qj96y70e"
    "lQwvRn34VwIDAQABAoIBACGpIZSnL5dw45mW+ZBwDN/iTusBjTdaPFUtKI1tsQ1ZV2myeRpx35US6uMXgZYX2Nb/lUrksVIFo9znGkPr1BTPZ3Aupl/3"
    "65YTKiLFa2Utk8tyawIaGy3XFFQv87yIpgPVxuTxNSaBk4NISr6qwgrjDRFBn2H93m5pOaugB4ma5JBUIhlbjpanYS5O2rw+jV5avT+yxU/raujlFmuv"
    "Q/O8pyEbQ1k2Y1dewd3770nnKolfhZAkciKUYoBSXdfEkcX4+LcDgXDyFVcG2fqI540n683IrtGIeTAg6nTndxto/jce4CyLy7tp4Z1ep1XFvSXdae/9"
    "Ca33GkjftcyvNTECgYEA0euu0OX0Ew9ueqDbA235W1tMfGumsJMDP41wj0BUJXhZxBFJwV5uNvUOuQ8pyYZhGUg/cLln6vrtcdhSg6tvHQ6emadM8d3v"
    "evSb5f6jsH81oZvEQ8kXpawwp2C/hp0WDpWjRvmBIVcNstzf+w0SyASo+/P81wzfYYfQvapBOJ0CgYEAvaRP9PAb68hdsVU+uPXpeUN62xlaXHTBZbyy"
    "gGlyylVCBWNXhLrmhK7U/wuSTVRddltDVuxxBPS5dP9VbJ9B3qrd0rAQ9UPkjfIOyJOYLiy4VFmn7lUalz4MiX63XjYMm1WVrVcpcLgGd4TR0M+Ax7eA"
    "wTHf3K42s1foDy42AIMCgYEAiHrz6KtpGa9Rw/arDjrFAYmFW+tdr7WVSg96XBiV3Nq3egtHaaosfBytmtHp+DUfEiHv5SkWECdek0LyutqN3lVv9jRY"
    "iXQizE0WwtzgrdK3GsA8RVoLvtIJu/jh7PJasdbGFlIHi5aeuGh0UzP3vwWQnGbQPz0GStHTfEyiJN0CgYEAlkGYMIQGO1z4D0dxeO8u26vBrdN6qwK/"
    "MTK/Y8so7nN66fX6I+pKNxqnHKU4eBi+LMbGphqUuc6FGtQsBPJyKFDNjN9/sDTo5CbD29xFmWBJdFvNGKNJfEfnexFxjC3a80BuZXdIGE1WomAUNhQS"
    "/yq/01MHAjzujk66STzeAK0CgYAUGoSoq9WzIqmcp0HBjJXS5ijcj3BSaBlASy7jA0F914HJdxE7dQBJTg2eXijzTd9m70yluBjberu9E6eb4yWtdpzA"
    "OryCZmhvvmoGgPCPbYux5qPvcEWVtISMPy3LB6nNn4RkgUtV5suHaP/BI6lNcD7lAQ49CxsCP7K8sqBZ5g==";

/** One of the session cookies of G. */
struct Baked
{
    const char* key;
    const char* header;     ///< With VALUE, HOST and LONG to be filled in.
    bool elsewhere = false; ///< Set while another site shows the page, so it belongs to that pair.
};
constexpr std::array<Baked, 17> Jar
{{
    { "plain", "plain=VALUE; Path=/" },
    { "for subdomains", "wide=VALUE; Path=/; Domain=HOST" },
    { "HttpOnly", "hidden=VALUE; Path=/; HttpOnly" },
    { "Secure", "safe=VALUE; Path=/; Secure" },
    { "Lax", "lax=VALUE; Path=/; SameSite=Lax" },
    { "Strict", "strict=VALUE; Path=/; SameSite=Strict" },
    { "None", "none=VALUE; Path=/; SameSite=None; Secure" },
    { "__Host-", "__Host-lab=VALUE; Path=/; Secure; HttpOnly; SameSite=Lax" },
    { "__Secure-", "__Secure-lab=VALUE; Path=/; Secure; Domain=HOST" },
    { "partitioned", "own=VALUE; Path=/; Secure; SameSite=None; Partitioned" },
    { "partitioned, of another site's page", "theirs=VALUE; Path=/; Secure; SameSite=None; Partitioned", true },
    { "one name, path /", "twin=VALUE; Path=/" },
    { "one name, path /deep", "twin=VALUE; Path=/deep" },
    { "one name, for subdomains", "twin=VALUE; Path=/; Domain=HOST" },
    { "odd characters", "odd=\"VALUE a=b%20c,d\"; Path=/" },
    { "long", "long=VALUELONG; Path=/" },
    { "high priority", "first=VALUE; Path=/; Priority=High" },
}};
/** What a page writes itself, and one that lasts. That one has to come back without anybody's help. */
constexpr auto ScriptKey = "written by the page";
constexpr auto LastingKey = "lasting";

/** The value says which cookie it is, since several have one name. The dots keep one value from being a part of another. */
QString valueOf(QLatin1StringView key, int number)
{
    QString name(key);
    name.remove(QRegularExpression(u"[^A-Za-z/_-]"_s));
    return u".%1.%2."_s.arg(name).arg(number);
}

/** What pages without a message channel say, and which of them may go on. */
class Board
{
public:
    void write(const QString& id, const QJsonObject& saying)
    {
        const std::lock_guard lock(m_mutex);
        m_said[id].append(saying);
    }
    std::optional<QJsonObject> take(const QString& id, const QString& kind, const QString& role)
    {
        const std::lock_guard lock(m_mutex);
        QList<QJsonObject>& said = m_said[id];
        for (qsizetype index = 0; index < said.size(); ++index)
        {
            if (said.at(index).value("kind"_L1).toString() == kind && said.at(index).value("role"_L1).toString() == role) { return said.takeAt(index); }
        }
        return std::nullopt;
    }
    void release(const QString& id)
    {
        const std::lock_guard lock(m_mutex);
        m_released.insert(id);
    }
    bool isReleased(const QString& id)
    {
        const std::lock_guard lock(m_mutex);
        return m_released.contains(id);
    }

private:
    std::mutex m_mutex;
    QHash<QString, QList<QJsonObject>> m_said;
    QSet<QString> m_released;
};

/** A few fixed answers on this PC. Keeps nothing: a page learns from its own request which cookies Edge sent. */
class Server
{
public:
    /** 0 where nothing listens. */
    struct Ports
    {
        int plain = 0;
        int secure = 0;
    };

    explicit Server(Board& board) : m_board(board) {}

    Ports start()
    {
        std::promise<Ports> listening;
        std::future<Ports> ports = listening.get_future();
        m_thread.reset(QThread::create([this, &listening]
        {
            QTcpServer server;
            QTcpServer six;
            QSslServer secure;
            QSslConfiguration identity = QSslConfiguration::defaultConfiguration();
            identity.setLocalCertificate(QSslCertificate(QByteArray::fromBase64(CertificateDer), QSsl::Der));
            identity.setPrivateKey(QSslKey(QByteArray::fromBase64(KeyDer), QSsl::Rsa, QSsl::Der));
            secure.setSslConfiguration(identity);
            const auto serveAll = [this](QTcpServer& from) { while (QTcpSocket* socket = from.nextPendingConnection()) { serve(socket); } };
            for (QTcpServer* one : { &server, &six }) { QObject::connect(one, &QTcpServer::newConnection, one, [serveAll, one] { serveAll(*one); }); }
            QObject::connect(&secure, &QTcpServer::pendingConnectionAvailable, &secure, [serveAll, &secure] { serveAll(secure); });
            QEventLoop loop;
            m_loop = &loop;
            Ports found;
            if (server.listen(QHostAddress::LocalHost)) { found.plain = server.serverPort(); }
            // "localhost" is both. Without this one each connection to it would lose a third of a second first.
            if (found.plain > 0) { six.listen(QHostAddress::LocalHostIPv6, static_cast<quint16>(found.plain)); }
            if (QSslSocket::supportsSsl() && secure.listen(QHostAddress::LocalHost)) { found.secure = secure.serverPort(); }
            listening.set_value(found);
            loop.exec();
        }));
        m_thread->start();
        return ports.get();
    }

    ~Server()
    {
        if (!m_thread) { return; }
        QMetaObject::invokeMethod(m_loop, &QEventLoop::quit, Qt::QueuedConnection);
        m_thread->wait();
    }

private:
    struct Request
    {
        QUrl target;
        QByteArray cookies;
        QByteArray origin;
        QByteArray host;
    };

    void serve(QTcpSocket* socket)
    {
        constexpr qint64 MaxHead = 256 * 1024;
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket]
        {
            const QByteArray head = socket->peek(MaxHead);
            if (!head.contains("\r\n\r\n") && head.size() < MaxHead) { return; }
            socket->readAll();
            const QList<QByteArray> lines = head.split('\n');
            const QList<QByteArray> first = lines.first().split(' ');
            if (first.size() != 3) { socket->abort(); return; }
            Request request { QUrl::fromEncoded(first.at(1)), {}, {}, {} };
            for (const QByteArray& line : lines)
            {
                const QByteArray name = line.left(line.indexOf(':')).toLower();
                const QByteArray value = line.mid(name.size() + 1).trimmed();
                if (name == "cookie") { request.cookies = value; }
                else if (name == "origin") { request.origin = value; }
                else if (name == "host") { request.host = value.left(value.lastIndexOf(':') < 0 ? value.size() : value.lastIndexOf(':')); }
            }
            answer(*socket, request);
        });
    }

    void answer(QTcpSocket& socket, const Request& request)
    {
        const QUrlQuery query(request.target);
        const QByteArray name = query.queryItemValue(u"name"_s).toLatin1();
        const QString path = request.target.path();
        // For the questions of one site to another.
        const QByteArray open = request.origin.isEmpty() ? QByteArray() : "Access-Control-Allow-Origin: " + request.origin
                                                                          + "\r\nAccess-Control-Allow-Credentials: true\r\n";
        if (path == "/page"_L1) { reply(socket, "text/html", QByteArray(PageHtml).replace("%COOKIES%", request.cookies.toBase64())); }
        else if (path == "/jar"_L1) { reply(socket, "text/html", QByteArray(JarHtml).replace("%COOKIES%", request.cookies.toBase64())); }
        else if (path == "/touch"_L1) { reply(socket, "text/html", TouchHtml); }
        else if (path == "/held"_L1) { reply(socket, "text/html", HeldHtml); }
        else if (path == "/change"_L1)
        {
            // The same kinds as in the app's self-test, and one that lasts.
            const QByteArray round = query.queryItemValue(u"round"_s).toLatin1();
            QByteArray headers;
            for (const char* const rest : { "visit=%1; Path=/; HttpOnly; SameSite=Lax", "__Host-visit=%1; Path=/; Secure; HttpOnly; SameSite=None",
                                            "__Host-part=%1; Path=/; Secure; HttpOnly; SameSite=None; Partitioned", "lasting=%1; Path=/; Max-Age=86400" })
            {
                if (!round.isEmpty()) { headers += "Set-Cookie: " + QByteArray(rest).replace("%1", round) + "\r\n"; }
            }
            reply(socket, "text/html", QByteArray(ChangeHtml).replace("%COOKIES%", request.cookies.toBase64()), headers);
        }
        else if (path == "/stops"_L1)
        {
            QByteArray frames = QByteArray("<iframe src='/blank'></iframe>").repeated(query.queryItemValue(u"frames"_s).toInt());
            if (query.hasQueryItem(u"deep"_s)) { frames += "<iframe src='/stops?frames=1'></iframe>"; }
            reply(socket, "text/html", QByteArray(StopsHtml).replace("%FRAMES%", frames));
        }
        else if (path == "/blank"_L1) { reply(socket, "text/html", "<!doctype html><title>Lab</title>"); }
        else if (path == "/cookies"_L1 || path == "/deep/cookies"_L1) { reply(socket, "text/plain", request.cookies, open); }
        else if (path == "/say"_L1)
        {
            // URLSearchParams writes a space as "+".
            const QString text = query.queryItemValue(u"text"_s, QUrl::FullyEncoded).replace(u'+', u' ');
            m_board.write(query.queryItemValue(u"id"_s), QJsonDocument::fromJson(QByteArray::fromPercentEncoding(text.toLatin1())).object());
            reply(socket, "text/plain", "ok");
        }
        else if (path == "/go"_L1) { reply(socket, "text/plain", m_board.isReleased(query.queryItemValue(u"id"_s)) ? "go" : "wait"); }
        else if (path == "/bake"_L1) { reply(socket, "text/plain", "ok", open + bake(query, request.host)); }
        else if (path == "/mark"_L1)
        {
            reply(socket, "text/plain", "ok", "Set-Cookie: " + name + "=" + query.queryItemValue(u"value"_s).toLatin1()
                  + "; Max-Age=86400; Path=/; SameSite=Lax; HttpOnly\r\n");
        }
        else if (path == "/file"_L1)
        {
            const QByteArray proposed = name == "climbing" ? "../../self-test.txt" : "self-test.txt";
            reply(socket, "application/octet-stream", "Lab\n", "Content-Disposition: attachment; filename=\"" + proposed + "\"\r\n");
        }
        else { reply(socket, "text/plain", {}, {}, "404 Not Found"); }
    }

    static QByteArray bake(const QUrlQuery& query, const QByteArray& host)
    {
        const int number = query.queryItemValue(u"number"_s).toInt();
        const bool elsewhere = query.hasQueryItem(u"elsewhere"_s);
        QByteArray headers;
        for (const Baked& one : Jar)
        {
            if (one.elsewhere != elsewhere) { continue; }
            const QByteArray line = QByteArray(one.header).replace("VALUE", valueOf(QLatin1StringView(one.key), number).toLatin1())
                                        .replace("HOST", host).replace("LONG", QByteArray(3500, 'x'));
            headers += "Set-Cookie: " + line + "\r\n";
        }
        if (!elsewhere) { headers += "Set-Cookie: lasting=" + valueOf(QLatin1StringView(LastingKey), number).toLatin1() + "; Path=/; Max-Age=86400\r\n"; }
        return headers;
    }

    static void reply(QTcpSocket& socket, const QByteArray& type, const QByteArray& body, const QByteArray& headers = {},
                      const QByteArray& status = "200 OK")
    {
        socket.write("HTTP/1.1 " + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size())
                     + "\r\nCache-Control: no-store\r\nConnection: close\r\n" + headers + "\r\n" + body);
        socket.disconnectFromHost();
    }

    Board& m_board;
    std::unique_ptr<QThread> m_thread;
    QEventLoop* m_loop = nullptr;
};

// -------------------------------------------------------------------------------------------------------------- results

enum Store : std::size_t { PageCookie, ServerCookie, LocalStorage, IndexedDb, StoreCount };
enum Age : std::size_t { Now, Two, Old, AgeCount };
constexpr std::array<const char*, StoreCount> StoreWords { "cookie by page", "cookie by server", "localStorage", "IndexedDB" };
constexpr std::array<const char*, AgeCount> AgeWords { "just before", "seconds before", "old" };
constexpr std::array<const char*, AgeCount> AgeKeys { "now", "two", "old" };

/** What a new page did not find again. `stale`: it found the value of an earlier round, so something had read too early. */
struct Missing
{
    std::array<std::array<bool, AgeCount>, StoreCount> gone {};
    std::array<std::array<bool, AgeCount>, StoreCount> stale {};
    bool session = false;

    bool any(Store store) const { return std::ranges::any_of(gone.at(store), [](bool one) { return one; }); }
    bool cookies() const { return any(PageCookie) || any(ServerCookie); }
    bool oldCookie() const { return gone.at(PageCookie).at(Old) || gone.at(ServerCookie).at(Old); }
    bool oldMark() const { return oldCookie() || gone.at(LocalStorage).at(Old) || gone.at(IndexedDb).at(Old); }
    bool everythingElse() const { return any(LocalStorage) || any(IndexedDb); }
};

QString spread(std::vector<int> values)
{
    if (values.empty()) { return u"no figure"_s; }
    std::ranges::sort(values);
    return u"median %1, %2 to %3"_s.arg(values.at(values.size() / 2)).arg(values.front()).arg(values.back());
}

/** One case. Belongs to the Lab, which locks it. */
struct Case
{
    QString letter;
    QString words;
    int rounds = 0;
    int count = 0;
    int stuck = 0;
    QMap<QString, int> outcomes;   ///< In words, for whatever the numbers do not say.
    // For A, B and C only.
    std::array<std::array<int, AgeCount>, StoreCount> gone {};
    std::array<std::array<int, AgeCount>, StoreCount> stale {};
    QString control;               ///< The words of the case that this one must beat. Empty: it is compared with none.
    int told = 0;                  ///< Losses described so far.
    int withOld = 0;               ///< Rounds in which even the old cookie was missing: the store had not been opened.
    int tooEarly = 0;              ///< Rounds in which the newest cookie had an earlier value: the file had been read too early.
    bool keepsSession = false;     ///< The session cookie is meant to be there afterwards, so its loss counts.
    int withoutStore = 0;          ///< Rounds without a cookie that lasts.
    int sessions = 0;              ///< Rounds without the session cookie. It ends with the profile, so the others met the old one alive.
    int unheld = 0;                ///< New pages whose cookie file nobody had open.
    int unheldAndLost = 0;
    int unheldLater = 0;           ///< The same a second later, after a loss. The old profile may be what still held it before.
    int healed = 0;
    int repairs = 0;
    int repaired = 0;
    std::vector<int> openMs;
    std::vector<int> waitMs;

    QString line() const
    {
        QStringList parts { u"CASE %1 %2 : %3 of %4"_s.arg(letter, words).arg(count).arg(rounds) };
        if (stuck > 0) { parts.append(u"stuck %1, which count as no round%2"_s.arg(stuck).arg(stuck < MaxStuck ? QString() : u" (given up)"_s)); }
        if (!openMs.empty())
        {
            for (std::size_t store = 0; store < StoreCount; ++store)
            {
                QStringList ages;
                for (std::size_t age = 0; age < AgeCount; ++age)
                {
                    const int old = stale.at(store).at(age);
                    ages.append(QLatin1StringView(AgeWords.at(age)) + u' ' + QString::number(gone.at(store).at(age))
                                + (old > 0 ? u" (%1 with an earlier value)"_s.arg(old) : QString()));
                }
                parts.append(QLatin1StringView(StoreWords.at(store)) + u": "_s + ages.join(u", "_s));
            }
            parts.append(keepsSession ? u"session cookie gone %1, which counts as a loss here"_s.arg(sessions)
                                      : u"session cookie gone %1, so the old profile was still in use %2"_s.arg(sessions).arg(rounds - sessions));
            parts.append(u"nobody had the cookie file open when the new page had loaded %1, of these lost %2"_s.arg(unheld).arg(unheldAndLost));
            if (repairs > 0)
            {
                parts.append(u"nobody had it open 1 s after a loss %1 of %2"_s.arg(unheldLater).arg(repairs));
                parts.append(u"all cookies back by themselves after 1 s %1 of %2, after a clean reopening %3 of %2"_s.arg(healed)
                                 .arg(repairs).arg(repaired));
            }
            parts.append(u"ms from the close to the loaded page: "_s + spread(openMs));
            if (!waitMs.empty()) { parts.append(u"ms waited for the file: "_s + spread(waitMs)); }
        }
        for (auto outcome = outcomes.cbegin(); outcome != outcomes.cend(); ++outcome)
        {
            parts.append(u"%1x %2"_s.arg(outcome.value()).arg(outcome.key()));
        }
        return parts.join(u" | "_s);
    }
};

/** Edge processes below a browser process, itself included. */
std::vector<DWORD> treeOf(DWORD root)
{
    std::vector<DWORD> tree;
    if (root == 0) { return tree; }
    tree.push_back(root);
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) { return tree; }
    std::vector<std::pair<DWORD, DWORD>> all;
    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
    {
        // By name as well, because Windows reuses process numbers.
        if (_wcsicmp(entry.szExeFile, L"msedgewebview2.exe") == 0) { all.emplace_back(entry.th32ProcessID, entry.th32ParentProcessID); }
    }
    CloseHandle(snapshot);
    for (std::size_t next = 0; next < tree.size(); ++next)
    {
        const DWORD parent = tree.at(next);
        for (const auto& [process, above] : all)
        {
            if (above == parent && std::ranges::find(tree, process) == tree.end()) { tree.push_back(process); }
        }
    }
    return tree;
}

/** Closes what OpenProcess() gave. */
class Process
{
public:
    explicit Process(DWORD id, DWORD access = SYNCHRONIZE) : m_handle(id ? OpenProcess(access, FALSE, id) : nullptr) {}
    ~Process() { if (m_handle) { CloseHandle(m_handle); } }
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    HANDLE get() const { return m_handle; }
    bool ended(DWORD waitMs = 0) const { return !m_handle || WaitForSingleObject(m_handle, waitMs) != WAIT_TIMEOUT; }

private:
    HANDLE m_handle;
};

/** Everything the lanes share. All of it may be used from any thread. */
class Lab
{
public:
    Lab(const Plan& plan, QString groups, const QString& parentFolder = QDir::tempPath())
        : m_plan(plan), m_groups(std::move(groups)), m_folder(parentFolder + u"/webview2-lab-XXXXXX"_s)
    {
        m_clock.start();
    }

    /** Whether this question is part of the run. */
    bool asks(char letter) const { return m_groups.contains(QLatin1Char(letter)); }
    const QString& groups() const { return m_groups; }
    const Plan& plan() const { return m_plan; }
    qint64 now() const { return m_clock.elapsed(); }

    void print(const QString& line)
    {
        const QByteArray text = line.toUtf8() + '\n';
        const std::lock_guard lock(m_output);
        std::fwrite(text.constData(), 1, static_cast<std::size_t>(text.size()), stdout);
        std::fflush(stdout);
    }
    void note(const QString& who, const QString& text)
    {
        print(u"[%1 s] %2: %3"_s.arg(static_cast<double>(now()) / 1000.0, 6, 'f', 1).arg(who, text));
    }

    bool start(QString* problem)
    {
        if (!m_folder.isValid()) { *problem = u"no temporary folder"_s; return false; }
        m_ports = m_server.start();
        if (m_ports.plain == 0) { *problem = u"no free port on 127.0.0.1"_s; return false; }
        const HMODULE module = LoadLibraryExW(L"WebView2Loader.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
        if (module)
        {
            m_create = reinterpret_cast<decltype(m_create)>(
                reinterpret_cast<void*>(GetProcAddress(module, "CreateCoreWebView2EnvironmentWithOptions")));
        }
        if (!m_create) { *problem = u"WebView2Loader.dll is missing beside this program"_s; return false; }
        return true;
    }

    HRESULT createEnvironment(const QString& folder, ICoreWebView2EnvironmentOptions* options,
                              ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* completed) const
    {
        return m_create(nullptr, wide(folder), options, completed);
    }
    QString address(const QString& path, const QString& host = u"127.0.0.1"_s) const { return u"http://%1:%2%3"_s.arg(host).arg(m_ports.plain).arg(path); }
    const Server::Ports& ports() const { return m_ports; }
    QString folder(const QString& name) const { return QDir::toNativeSeparators(m_folder.filePath(name)); }
    bool removeFolder() { return m_folder.remove(); }

    /** The case with these words, made on first use. It stays where it is; change it only through change(). */
    Case& at(const QString& letter, const QString& words)
    {
        const std::lock_guard lock(m_results);
        for (Case& known : m_cases) { if (known.letter == letter && known.words == words) { return known; } }
        Case& made = m_cases.emplace_back();
        made.letter = letter;
        made.words = words;
        return made;
    }
    template <class Change>
    void change(Case& result, Change change)
    {
        const std::lock_guard lock(m_results);
        change(result);
    }
    void count(const QString& letter, const QString& words, bool counted, const QString& outcome = {})
    {
        change(at(letter, words), [&](Case& result)
        {
            ++result.rounds;
            if (counted) { ++result.count; }
            if (!outcome.isEmpty()) { ++result.outcomes[outcome]; }
        });
    }
    /** `ms` below 0: it never happened while somebody was looking. */
    void time(const QString& letter, const QString& words, int ms)
    {
        const QString what = letter + u' ' + words;
        const std::lock_guard lock(m_results);
        auto known = std::ranges::find_if(m_times, [&](const auto& entry) { return entry.first == what; });
        if (known == m_times.end()) { known = m_times.insert(m_times.end(), { what, {} }); }
        known->second.push_back(ms);
    }
    /** H: what the marker had said about a page before it went anywhere, and what became of its cookies. */
    void knocked(const QString& words, bool there, bool lost)
    {
        count(u"H"_s, words + (there ? u": marker there, and cookies were lost all the same"_s : u": marker missing, and yet no cookie was lost"_s),
              there == lost);
        const std::lock_guard lock(m_results);
        ++(there ? m_markerThere : m_markerMissing);
        if (there && lost) { ++m_thereAndLost; }
        if (!there && !lost) { ++m_missingAndKept; }
    }
    void cost(const QString& line)
    {
        print(line);
        const std::lock_guard lock(m_results);
        m_costs.append(line);
    }
    /** Whether to describe this loss. The first few of each case are enough. */
    bool mayTell(Case& result)
    {
        const std::lock_guard lock(m_results);
        return ++result.told <= MaxLossesTold;
    }
    bool hopeless(const Case& result)
    {
        const std::lock_guard lock(m_results);
        return result.stuck >= MaxStuck;
    }

    void remember(DWORD browser)
    {
        const std::lock_guard lock(m_results);
        if (std::ranges::find(m_browsers, browser) == m_browsers.end()) { m_browsers.push_back(browser); }
    }
    std::vector<DWORD> browsers()
    {
        const std::lock_guard lock(m_results);
        return m_browsers;
    }

    void takePicture(const QString& what);
    void printPictures();
    void printResults(const QString& heading);

    Board board;                       ///< What pages without a message channel say.
    std::atomic<int> sharedLeft { 0 }; ///< Lanes that share a browser process and still have work.
    std::atomic<int> boxesLeft { 0 };  ///< Threads of D that still have work. They need the keyboard, and so does F.

private:
    /** What a case has shown, in capitals, and why. Called with the results locked. */
    std::pair<QString, QString> verdict(const Case& one, int others) const;

    const Plan m_plan;
    const QString m_groups;
    QElapsedTimer m_clock;
    QTemporaryDir m_folder;
    Server m_server { board };
    Server::Ports m_ports;
    decltype(&CreateCoreWebView2EnvironmentWithOptions) m_create = nullptr;

    std::mutex m_output;
    std::mutex m_results;
    std::deque<Case> m_cases;
    std::vector<std::pair<QString, std::vector<int>>> m_times;
    QStringList m_costs;
    std::vector<DWORD> m_browsers;
    int m_markerThere = 0;
    int m_thereAndLost = 0;
    int m_markerMissing = 0;
    int m_missingAndKept = 0;

    std::mutex m_camera; ///< Of its own, since a picture takes long and the lanes may not wait for it.
    std::vector<std::pair<QString, QImage>> m_pictures;
};

void Lab::takePicture(const QString& what)
{
    const std::lock_guard lock(m_camera);
    if (m_pictures.size() >= MaxPictures) { return; }
    const int width = GetSystemMetrics(SM_CXSCREEN);
    const int height = GetSystemMetrics(SM_CYSCREEN);
    const HDC screen = GetDC(nullptr);
    const HDC canvas = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    const HGDIOBJ before = SelectObject(canvas, bitmap);
    const BOOL copied = BitBlt(canvas, 0, 0, width, height, screen, 0, 0, SRCCOPY | CAPTUREBLT);
    SelectObject(canvas, before);
    const QImage picture = copied ? QImage::fromHBITMAP(bitmap) : QImage();
    DeleteObject(bitmap);
    DeleteDC(canvas);
    ReleaseDC(nullptr, screen);

    m_pictures.emplace_back(what, picture.width() > 1024 ? picture.scaledToWidth(1024, Qt::SmoothTransformation) : picture);
}

/** Empty when it cannot be made small enough. */
QByteArray asJpeg(const QImage& picture)
{
    for (int quality = 60; quality > 0 && !picture.isNull(); quality -= 15)
    {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (picture.save(&buffer, "jpg", quality) && bytes.size() <= MaxPictureBytes) { return bytes; }
    }
    return {};
}

void Lab::printPictures()
{
    constexpr qsizetype LineLength = 1000;
    const std::lock_guard lock(m_camera);
    int number = 0;
    for (const auto& [what, picture] : std::exchange(m_pictures, {}))
    {
        ++number;
        const QByteArray bytes = asJpeg(picture);
        if (bytes.isEmpty()) { print(u"No picture of: "_s + what); continue; }
        print(u"BEGIN PICTURE %1 (JPEG, base64, %2 bytes) %3"_s.arg(number).arg(bytes.size()).arg(what));
        const QByteArray text = bytes.toBase64();
        for (qsizetype start = 0; start < text.size(); start += LineLength) { print(QString::fromLatin1(text.mid(start, LineLength))); }
        print(u"END PICTURE %1"_s.arg(number));
    }
}

std::pair<QString, QString> Lab::verdict(const Case& one, int others) const
{
    if (one.count > 0 || others > 0) { return { u"LOSES"_s, {} }; }
    if (one.stuck >= MaxStuck) { return { u"GETS STUCK"_s, {} }; }
    // With 95 % certainty; for 30 rounds that is about 10 %.
    const QString most = u". 0 of %1 still allows a loss in up to %2 % of all times"_s.arg(one.rounds)
                             .arg(100.0 * (1.0 - std::pow(0.05, 1.0 / one.rounds)), 0, 'f', 0);
    if (one.control.isEmpty()) { return { u"kept all"_s, most }; }
    const auto control = std::ranges::find_if(m_cases, [&](const Case& other) { return other.words == one.control; });
    if (control == m_cases.end() || control->rounds == 0) { return { u"NO PROOF"_s, most + u". Its control was not measured"_s }; }
    // How likely it would have kept everything by luck, had it changed nothing.
    const double luck = 100.0 * std::pow(1.0 - static_cast<double>(control->count) / control->rounds, one.rounds);
    return { luck < 5.0 ? u"KEPT ALL"_s : u"NO PROOF"_s,
             most + u". Its control lost %1 of %2, so by luck alone it would look like this in %3 % of all runs"_s.arg(control->count)
                        .arg(control->rounds).arg(luck, 0, 'f', 1) };
}

void Lab::printResults(const QString& heading)
{
    const std::lock_guard lock(m_results);
    print(u"\n== %1 after %2 s"_s.arg(heading).arg(now() / 1000));
    std::vector<const Case*> sorted;
    for (const Case& one : m_cases) { sorted.push_back(&one); }
    // The threads of D take turns, so their cases are put in order by name; those of the others are in order already.
    std::ranges::stable_sort(sorted, {}, [](const Case* one) { return std::pair(one->letter, one->letter == "D"_L1 ? one->words : QString()); });
    for (const Case* one : sorted) { print(one->line()); }
    for (const auto& [what, values] : m_times)
    {
        std::vector<int> seen;
        std::ranges::copy_if(values, std::back_inserter(seen), [](int ms) { return ms >= 0; });
        print(u"TIME %1 : ms %2 | seen in %3 of %4"_s.arg(what, spread(seen)).arg(seen.size()).arg(values.size()));
    }
    for (const QString& line : std::as_const(m_costs)) { print(line); }

    print(u"\n== SUMMARY"_s);
    int losses = 0;
    int withOld = 0;
    int tooEarly = 0;
    int unheld = 0;
    int unheldAndLost = 0;
    int unheldLater = 0;
    int healed = 0;
    int repairs = 0;
    int repaired = 0;
    for (const Case* one : sorted)
    {
        if (one->openMs.empty()) { continue; }
        const bool browserKilled = one->letter == "C"_L1;
        const int others = std::max({ one->gone.at(LocalStorage).at(Now), one->gone.at(LocalStorage).at(Two), one->gone.at(LocalStorage).at(Old),
                                      one->gone.at(IndexedDb).at(Now), one->gone.at(IndexedDb).at(Two), one->gone.at(IndexedDb).at(Old) });
        // The calls that C tries write out cookies and nothing else.
        const auto [word, reason] = verdict(*one, browserKilled ? 0 : others);
        print(u"  %1  %2 %3: cookies lost in %4 of %5 rounds, other storage in up to %6, old profile still in use in %7%8%9"_s
                  .arg(word, one->letter, one->words).arg(one->count).arg(one->rounds).arg(others).arg(one->keepsSession ? 0 : one->rounds - one->sessions)
                  .arg(one->stuck > 0 ? u", stuck %1"_s.arg(one->stuck) : QString(), reason));
        if (browserKilled) { continue; }
        losses += one->withoutStore;
        withOld += one->withOld;
        tooEarly += one->tooEarly;
        unheld += one->unheld;
        unheldAndLost += one->unheldAndLost;
        unheldLater += one->unheldLater;
        healed += one->healed;
        repairs += one->repairs;
        repaired += one->repaired;
    }
    print(u"  Of %1 rounds with a lost cookie, %2 lacked the old one as well (the store was not opened at all), and in %3 the newest one "
          u"had an earlier value (the file was read too early)."_s.arg(losses).arg(withOld).arg(tooEarly));
    print(u"  New pages whose cookie file nobody had open once they had loaded: %1, and %2 of these had lost cookies. Of all pages "
          u"with lost cookies, %3 of %4 were like that 1 s later."_s.arg(unheld).arg(unheldAndLost).arg(unheldLater).arg(repairs));
    print(u"  After a loss the cookies came back by themselves %1 times and after a clean reopening %2 times, of %3."_s.arg(healed)
              .arg(repaired).arg(repairs));
    if (m_markerThere + m_markerMissing == 0) { return; }
    print(u"  The marker was there %1 times, and %2 of these pages had lost cookies all the same. It was missing %3 times, and %4 of "
          u"these pages had their cookies."_s.arg(m_markerThere).arg(m_thereAndLost).arg(m_markerMissing).arg(m_missingAndKept));
}

// ------------------------------------------------------------------------------------------------- one thread's view of Edge

/** Runs this thread's messages until `done` says so or the time is up. Never nested: event handlers here only take notes. */
bool pump(const std::function<bool()>& done, int ms)
{
    QElapsedTimer clock;
    clock.start();
    for (;;)
    {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
            if (done()) { return true; }
        }
        if (done()) { return true; }
        const qint64 left = ms - clock.elapsed();
        if (left <= 0) { return false; }
        MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(std::min<qint64>(left, 5)), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
}

void rest(int ms)
{
    pump([] { return false; }, ms);
}

/** Starts a call that answers through a handler, and runs messages until it has. `body` gets the answer. */
template <class Handler, class Start, class Body>
bool answered(int ms, Start start, Body body, typename Callback<Handler>::Late late = nullptr)
{
    const CallbackScope scope;
    bool done = false;
    const auto handler = makeCallback<Handler>(scope, [&done, &body](auto... args) { body(args...); done = true; }, late);
    return SUCCEEDED(start(handler.get())) && pump([&done] { return done; }, ms);
}

QString code(HRESULT result)
{
    return u"0x%1"_s.arg(static_cast<quint32>(result), 8, 16, u'0');
}

QString json(const QJsonObject& object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

/** The options the app gives Edge, plus the switches of an experiment. */
class Options final : public ComObject<ICoreWebView2EnvironmentOptions>
{
public:
    explicit Options(QString switches) : m_switches(std::move(switches)) {}

    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* value) override { return give(wide(m_switches), value); }
    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* value) override { return give(nullptr, value); }
    HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* value) override { return give(OldestRuntime, value); }
    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* allow) override
    {
        if (!allow) { return E_POINTER; }
        *allow = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override { return E_NOTIMPL; }

private:
    ~Options() override = default;

    static HRESULT give(const wchar_t* text, LPWSTR* out)
    {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        if (!text) { return S_OK; }
        const std::size_t bytes = (std::wcslen(text) + 1) * sizeof(wchar_t);
        *out = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
        if (!*out) { return E_OUTOFMEMORY; }
        std::memcpy(*out, text, bytes);
        return S_OK;
    }

    const QString m_switches;
};

/** Event registrations that can be taken off again, newest first. The app has no such thing any more: K is to say why. */
class Registrations
{
public:
    Registrations() = default;
    ~Registrations() { clear(); }
    Registrations(const Registrations&) = delete;
    Registrations& operator=(const Registrations&) = delete;

    /** Usage: add<&ICoreWebView2::add_SourceChanged, &ICoreWebView2::remove_SourceChanged>(core, scope, body). */
    template <auto Add, auto Remove, class Source, class Body>
    bool add(const ComPtr<Source>& source, const CallbackScope& scope, Body body)
    {
        return addTo<Remove>(source, scope, Add, std::move(body));
    }
    void clear()
    {
        const std::vector<std::function<void()>> removals = std::exchange(m_removals, {});
        for (auto removal = removals.rbegin(); removal != removals.rend(); ++removal) { (*removal)(); }
    }
    /** Leaves them on. Only their scope keeps them quiet then. */
    void abandon() { m_removals.clear(); }

private:
    template <auto Remove, class Source, class Interface, class Handler, class Body>
    bool addTo(const ComPtr<Source>& source, const CallbackScope& scope,
               HRESULT (STDMETHODCALLTYPE Interface::*subscribe)(Handler*, EventRegistrationToken*), Body body)
    {
        if (!source) { return false; }
        EventRegistrationToken token {};
        const ComPtr<Handler> handler = makeCallback<Handler>(scope, std::move(body));
        if (FAILED((source.get()->*subscribe)(handler.get(), &token))) { return false; }
        m_removals.push_back([source, token] { (source.get()->*Remove)(token); });
        return true;
    }

    std::vector<std::function<void()>> m_removals;
};

/** A controller in a named profile, hidden until somebody shows it, and what its page has said. */
class Page
{
public:
    Page(ComPtr<ICoreWebView2Controller> own, ComPtr<ICoreWebView2_13> ownCore)
        : controller(std::move(own)), core(std::move(ownCore))
    {
        events.add<&ICoreWebView2::add_WebMessageReceived, &ICoreWebView2::remove_WebMessageReceived>(
            core, scope, [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args)
            {
                const QString text = readText(args, &ICoreWebView2WebMessageReceivedEventArgs::get_WebMessageAsJson);
                m_said.push_back(QJsonDocument::fromJson(text.toUtf8()).object());
            });
    }
    ~Page() { close(); }
    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;

    void close()
    {
        if (!controller) { return; }
        events.clear();
        scope.cancel();
        core.reset();
        const ComPtr<ICoreWebView2Controller> closing = std::exchange(controller, {});
        closing->Close();
    }

    /** Sends an order to the page, which must have loaded. */
    void tell(const QJsonObject& order) { if (core) { core->PostWebMessageAsJson(wide(json(order))); } }

    /** Takes the first message of this kind out of what the page has said so far. */
    std::optional<QJsonObject> take(const QString& kind)
    {
        const auto found = std::ranges::find_if(m_said, [&](const QJsonObject& message) { return message.value("kind"_L1).toString() == kind; });
        if (found == m_said.end()) { return std::nullopt; }
        const QJsonObject message = *found;
        m_said.erase(found);
        return message;
    }
    /** Waits for one. Nothing when the page stays silent. */
    std::optional<QJsonObject> hear(const QString& kind, int ms)
    {
        std::optional<QJsonObject> message;
        pump([&] { message = take(kind); return message.has_value(); }, ms);
        return message;
    }
    void forget() { m_said.clear(); }

    std::optional<QJsonObject> load(const QString& address, int ms = LoadMs)
    {
        forget();
        if (!core || FAILED(core->Navigate(wide(address)))) { return std::nullopt; }
        return hear(u"loaded"_s, ms);
    }

    /** Calls a DevTools method and returns its answer. `session`: that of a frame which has a process of its own. */
    std::optional<QJsonObject> devTools(const wchar_t* method, const QJsonObject& parameters, int ms = AnswerMs, const QString& session = {})
    {
        std::optional<QJsonObject> answer;
        const auto sessions = core.as<ICoreWebView2_11>();
        if (!core || (!session.isEmpty() && !sessions)) { return answer; }
        answered<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(ms,
            [&](auto* handler)
            {
                return session.isEmpty() ? core->CallDevToolsProtocolMethod(method, wide(json(parameters)), handler)
                                         : sessions->CallDevToolsProtocolMethodForSession(wide(session), method, wide(json(parameters)), handler);
            },
            [&](HRESULT result, LPCWSTR text)
            {
                if (SUCCEEDED(result)) { answer = QJsonDocument::fromJson(QString::fromWCharArray(text ? text : L"{}").toUtf8()).object(); }
            });
        return answer;
    }

    ComPtr<ICoreWebView2Profile> profile() const
    {
        ComPtr<ICoreWebView2Profile> found;
        if (core) { core->get_Profile(found.put()); }
        return found;
    }
    ComPtr<ICoreWebView2CookieManager> cookies() const
    {
        ComPtr<ICoreWebView2CookieManager> found;
        if (const auto second = core.as<ICoreWebView2_2>()) { second->get_CookieManager(found.put()); }
        return found;
    }
    DWORD browser() const
    {
        UINT32 id = 0;
        if (core) { core->get_BrowserProcessId(&id); }
        return id;
    }

    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2_13> core;
    CallbackScope scope;
    Registrations events; ///< After the scope and the core, so it goes before them.

private:
    std::vector<QJsonObject> m_said;
};

/** One environment on one thread. Environments with the same folder and switches share a browser process. */
class Browser
{
public:
    Browser(Lab& lab, const QString& folder, const QString& extraSwitches = {})
        : m_lab(lab), m_folder(lab.folder(folder)), m_switches(QString::fromWCharArray(AppSwitches) + extraSwitches)
    {
        // As in WebView2Runtime.cpp: a real window, because Edge cannot move a page out of a message-only one.
        parking = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    }
    ~Browser()
    {
        m_environment.reset();
        if (parking) { DestroyWindow(parking); }
    }
    Browser(const Browser&) = delete;
    Browser& operator=(const Browser&) = delete;

    /**
     * A hidden page in this profile that has not been anywhere yet. Tries again once, with a new environment, as the app does.
     * `meanwhile` runs once, when Edge has been asked for the page.
     */
    std::unique_ptr<Page> open(const QString& profile, bool defaultBoxes = true, std::function<void()> meanwhile = {})
    {
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            if (!m_environment && !start()) { continue; }
            HRESULT result = E_FAIL;
            ComPtr<ICoreWebView2Controller> controller;
            const bool came = answered<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(StartMs,
                [&](auto* handler)
                {
                    const HRESULT asked = result = create(profile, handler);
                    if (const auto work = SUCCEEDED(asked) ? std::exchange(meanwhile, nullptr) : nullptr) { work(); }
                    return asked;
                },
                [&](HRESULT outcome, ICoreWebView2Controller* made)
                {
                    result = outcome;
                    controller = ComPtr<ICoreWebView2Controller>(made);
                },
                [](HRESULT, ICoreWebView2Controller* late) { if (late) { late->Close(); } });
            if (came && SUCCEEDED(result) && controller)
            {
                if (auto page = prepare(controller, defaultBoxes)) { return page; }
                controller->Close();
                result = E_NOINTERFACE;
            }
            problems.append(came || FAILED(result) ? u"no controller: "_s + code(result) : u"no controller after 60 s"_s);
            m_environment.reset();
        }
        return nullptr;
    }

    /** The next page gets a new environment. */
    void forget() { m_environment.reset(); }
    /** Only asks for a page. Whatever comes, comes to the handler. */
    HRESULT ask(const QString& profile, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* completed) const
    { return m_environment ? create(profile, completed) : E_ABORT; }
    QString version() const
    {
        return m_environment ? readText(m_environment.get(), &ICoreWebView2Environment::get_BrowserVersionString) : QString();
    }

    /** The process that draws this page, or 0. */
    DWORD rendererOf(const Page& page) const
    {
        const auto numbered = page.core.as<ICoreWebView2_20>();
        const auto extended = m_environment.as<ICoreWebView2Environment13>();
        if (!numbered || !extended) { return 0; }
        const UINT32 wanted = readValue(numbered.get(), &ICoreWebView2_20::get_FrameId, UINT32 { 0 });
        DWORD found = 0;
        answered<ICoreWebView2GetProcessExtendedInfosCompletedHandler>(AnswerMs,
            [&](auto* handler) { return extended->GetProcessExtendedInfos(handler); },
            [&](HRESULT, ICoreWebView2ProcessExtendedInfoCollection* all) { found = serving(all, wanted); });
        return found;
    }

    HWND parking = nullptr;
    QStringList problems; ///< Since somebody last cleared it.

private:
    bool start()
    {
        HRESULT result = E_FAIL;
        const auto options = ComPtr<ICoreWebView2EnvironmentOptions>::adopt(new Options(m_switches));
        const bool came = answered<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(StartMs,
            [&](auto* handler) { return result = m_lab.createEnvironment(m_folder, options.get(), handler); },
            [&](HRESULT outcome, ICoreWebView2Environment* made)
            {
                result = outcome;
                m_environment = queryAs<ICoreWebView2Environment10>(made);
            });
        if (!m_environment) { problems.append(came || FAILED(result) ? u"no environment: "_s + code(result) : u"no environment after 60 s"_s); }
        return static_cast<bool>(m_environment);
    }

    HRESULT create(const QString& profile, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* completed) const
    {
        ComPtr<ICoreWebView2ControllerOptions> options;
        if (const HRESULT made = m_environment->CreateCoreWebView2ControllerOptions(options.put()); FAILED(made)) { return made; }
        if (const HRESULT named = options->put_ProfileName(wide(profile)); FAILED(named)) { return named; }
        options->put_IsInPrivateModeEnabled(FALSE);
        if (const auto locale = options.as<ICoreWebView2ControllerOptions2>()) { locale->put_ScriptLocale(wide(QLocale::system().bcp47Name())); }
        return m_environment->CreateCoreWebView2ControllerWithOptions(parking, options.get(), completed);
    }

    std::unique_ptr<Page> prepare(const ComPtr<ICoreWebView2Controller>& controller, bool defaultBoxes)
    {
        ComPtr<ICoreWebView2> first;
        controller->get_CoreWebView2(first.put());
        const auto core = first.as<ICoreWebView2_13>();
        ComPtr<ICoreWebView2Settings> settings;
        if (!core || FAILED(core->get_Settings(settings.put())) || !settings) { return nullptr; }
        controller->put_IsVisible(FALSE);
        controller->put_Bounds(RECT { 0, 0, 480, 320 });
        // As the app sets them, except for the message channel, which the lab's pages need.
        settings->put_AreHostObjectsAllowed(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_AreDefaultScriptDialogsEnabled(defaultBoxes ? TRUE : FALSE);
        if (const auto keys = settings.as<ICoreWebView2Settings3>()) { keys->put_AreBrowserAcceleratorKeysEnabled(FALSE); }
        if (const auto autofill = settings.as<ICoreWebView2Settings4>())
        {
            autofill->put_IsPasswordAutosaveEnabled(FALSE);
            autofill->put_IsGeneralAutofillEnabled(FALSE);
        }
        auto page = std::make_unique<Page>(controller, core);
        m_lab.remember(page->browser());
        return page;
    }

    static DWORD serving(ICoreWebView2ProcessExtendedInfoCollection* all, UINT32 frameId)
    {
        const UINT32 count = readValue(all, &ICoreWebView2ProcessExtendedInfoCollection::get_Count, UINT32 { 0 });
        for (UINT32 index = 0; index < count; ++index)
        {
            ComPtr<ICoreWebView2ProcessExtendedInfo> entry;
            ComPtr<ICoreWebView2ProcessInfo> process;
            ComPtr<ICoreWebView2FrameInfoCollection> frames;
            ComPtr<ICoreWebView2FrameInfoCollectionIterator> iterator;
            if (FAILED(all->GetValueAtIndex(index, entry.put())) || !entry || FAILED(entry->get_ProcessInfo(process.put())) || !process ||
                FAILED(entry->get_AssociatedFrameInfos(frames.put())) || !frames || FAILED(frames->GetIterator(iterator.put())) || !iterator)
            {
                continue;
            }
            while (readFlag(iterator.get(), &ICoreWebView2FrameInfoCollectionIterator::get_HasCurrent))
            {
                ComPtr<ICoreWebView2FrameInfo> frame;
                iterator->GetCurrent(frame.put());
                const auto details = frame.as<ICoreWebView2FrameInfo2>();
                if (details && readValue(details.get(), &ICoreWebView2FrameInfo2::get_FrameId, UINT32 { 0 }) == frameId)
                {
                    return static_cast<DWORD>(readValue(process.get(), &ICoreWebView2ProcessInfo::get_ProcessId, INT32 { 0 }));
                }
                BOOL more = FALSE;
                if (FAILED(iterator->MoveNext(&more)) || !more) { break; }
            }
        }
        return 0;
    }

    Lab& m_lab;
    const QString m_folder;
    const QString m_switches;
    ComPtr<ICoreWebView2Environment10> m_environment;
};

// --------------------------------------------------------------------------------------------------------- files of a profile

enum class Hold { Missing, Exclusive, Shared, Free };

/**
 * Who has a file open. Opens it for a moment itself, so never call it while Edge may be about to open that file: Edge
 * would then be the one that is refused.
 */
Hold holdOf(const QString& path)
{
    const auto open = [&](DWORD share)
    {
        const HANDLE file = CreateFileW(wide(path), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        const DWORD error = file == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
        if (file != INVALID_HANDLE_VALUE) { CloseHandle(file); }
        return error;
    };
    const DWORD polite = open(FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    if (polite == ERROR_FILE_NOT_FOUND || polite == ERROR_PATH_NOT_FOUND) { return Hold::Missing; }
    if (polite != ERROR_SUCCESS) { return Hold::Exclusive; }
    return open(0) == ERROR_SUCCESS ? Hold::Free : Hold::Shared;
}

QString words(Hold hold)
{
    switch (hold)
    {
    case Hold::Missing: return u"is not there"_s;
    case Hold::Exclusive: return u"is open and nobody else may read it"_s;
    case Hold::Shared: return u"is open, and others may read it"_s;
    case Hold::Free: break;
    }
    return u"is not open anywhere"_s;
}

/** Size and time of the last change. Asks by name and opens nothing for reading, so it disturbs nobody. */
std::pair<qint64, quint64> stampOf(const QString& path)
{
    WIN32_FILE_ATTRIBUTE_DATA data {};
    if (!GetFileAttributesExW(wide(path), GetFileExInfoStandard, &data)) { return { -1, 0 }; }
    return { (static_cast<qint64>(data.nFileSizeHigh) << 32) | data.nFileSizeLow,
             (static_cast<quint64>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime };
}

/** Waits until nobody has this file open. False when that did not happen in time. */
bool waitUntilFree(const QString& path, int ms, Hold* last = nullptr)
{
    Hold hold = Hold::Missing;
    const bool isFree = pump([&] { hold = holdOf(path); return hold == Hold::Free || hold == Hold::Missing; }, ms);
    if (last) { *last = hold; }
    return isFree;
}

/** Keeps a file to itself for a while, as the ending profile does, or a virus scanner. */
class FileGrip
{
public:
    explicit FileGrip(const QString& path, int ms = 0)
        : m_file(CreateFileW(wide(path), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr))
    {
        if (!holds() || ms <= 0) { return; }
        m_thread = std::thread([this, ms]
        {
            for (int left = ms; left > 0 && !m_stop; left -= 10) { Sleep(10); }
            letGo();
        });
    }
    ~FileGrip()
    {
        m_stop = true;
        if (m_thread.joinable()) { m_thread.join(); }
        letGo();
    }
    FileGrip(const FileGrip&) = delete;
    FileGrip& operator=(const FileGrip&) = delete;

    bool holds() const { return m_file != INVALID_HANDLE_VALUE; }

private:
    void letGo() { if (const HANDLE file = m_file.exchange(INVALID_HANDLE_VALUE); file != INVALID_HANDLE_VALUE) { CloseHandle(file); } }

    std::atomic<HANDLE> m_file;
    std::atomic<bool> m_stop { false };
    std::thread m_thread;
};

/** Asks who has the file open, again and again from a thread of its own, so that some of it falls into the moment Edge wants it. */
class Questioner
{
public:
    explicit Questioner(const QString& path)
        : m_thread([this, path] { while (!m_stop) { if (holdOf(path) == Hold::Free) { ++m_opened; } Sleep(1); } })
    {
    }
    ~Questioner() { stop(); }
    Questioner(const Questioner&) = delete;
    Questioner& operator=(const Questioner&) = delete;

    /** How often it had the file open itself. */
    int stop()
    {
        m_stop = true;
        if (m_thread.joinable()) { m_thread.join(); }
        return m_opened;
    }

private:
    std::atomic<bool> m_stop { false };
    std::atomic<int> m_opened { 0 };
    std::thread m_thread; ///< Last: it uses the members above.
};

// --------------------------------------------------------------------------------------------- session cookies and the marker

constexpr auto MarkerSite = L"https://marker.invalid/";

/** H: a cookie that lasts, of a site that can never exist. It is in the same file as all the others. */
bool setMarker(Page& page)
{
    constexpr double Year = 365.0 * 24 * 60 * 60;
    const auto manager = page.cookies();
    ComPtr<ICoreWebView2Cookie> cookie;
    if (!manager || FAILED(manager->CreateCookie(L"lab", L"1", L"marker.invalid", L"/", cookie.put())) || !cookie) { return false; }
    cookie->put_Expires(static_cast<double>(QDateTime::currentSecsSinceEpoch()) + Year);
    cookie->put_IsSecure(TRUE);
    return SUCCEEDED(manager->AddOrUpdateCookie(cookie.get()));
}

/** Whether the marker is there. Nothing when Edge does not say. */
std::optional<bool> seesMarker(Page& page)
{
    std::optional<bool> sees;
    const auto manager = page.cookies();
    if (!manager) { return sees; }
    answered<ICoreWebView2GetCookiesCompletedHandler>(AnswerMs, [&](auto* handler) { return manager->GetCookies(MarkerSite, handler); },
        [&sees](HRESULT result, ICoreWebView2CookieList* list)
        {
            if (SUCCEEDED(result) && list) { sees = readValue(list, &ICoreWebView2CookieList::get_Count, UINT32 { 0 }) > 0; }
        });
    return sees;
}

/** Every cookie of the page's profile, as DevTools lists them. Storage.getCookies would list those of the default profile. */
std::optional<QJsonArray> cookiesOf(Page& page)
{
    const auto answer = page.devTools(L"Network.getAllCookies", {});
    if (!answer || !answer->value("cookies"_L1).isArray()) { return std::nullopt; }
    return answer->value("cookies"_L1).toArray();
}

QJsonArray sessionOnly(const QJsonArray& cookies)
{
    QJsonArray found;
    for (const QJsonValue& cookie : cookies) { if (cookie["session"_L1].toBool()) { found.append(cookie); } }
    return found;
}

/**
 * What Network.setCookies takes, made from what Network.getAllCookies gave. A cookie of one host can be named by its domain
 * without a dot, or by an address; the address also has a say in whether the cookie is secure.
 */
QJsonObject toSet(const QJsonObject& cookie, bool byAddress)
{
    QJsonObject set;
    for (const auto key : { "name"_L1, "value"_L1, "domain"_L1, "path"_L1, "secure"_L1, "httpOnly"_L1, "sameSite"_L1, "priority"_L1, "sourceScheme"_L1,
                            "sourcePort"_L1, "partitionKey"_L1 })
    {
        if (cookie.contains(key)) { set.insert(key, cookie.value(key)); }
    }
    const QString domain = cookie.value("domain"_L1).toString();
    if (!byAddress || domain.startsWith(u'.')) { return set; }
    set.remove("domain"_L1);
    set.insert("url"_L1, (cookie.value("secure"_L1).toBool() ? u"https://"_s : u"http://"_s) + domain + u'/');
    return set;
}

/** All in one call. If Edge refuses that, one by one. Returns the names of those that it did not take. */
QStringList setCookies(Page& page, const QJsonArray& cookies, bool byAddress)
{
    QJsonArray all;
    for (const QJsonValue& cookie : cookies) { all.append(toSet(cookie.toObject(), byAddress)); }
    if (all.isEmpty() || page.devTools(L"Network.setCookies", { { u"cookies"_s, all } })) { return {}; }
    QStringList refused;
    for (const QJsonValue& cookie : std::as_const(all))
    {
        if (!page.devTools(L"Network.setCookies", { { u"cookies"_s, QJsonArray { cookie } } })) { refused.append(cookie["name"_L1].toString()); }
    }
    return refused;
}

/** Looks at a profile's files from a thread of its own, because Close() may keep its caller busy. */
class Watch
{
public:
    Watch(QString folder, DWORD renderer, DWORD browser)
        : m_folder(std::move(folder)), m_renderer(renderer), m_browser(browser), m_thread([this] { run(); })
    {
    }
    ~Watch() { stop(); }
    Watch(const Watch&) = delete;
    Watch& operator=(const Watch&) = delete;

    /** The moment that all times count from. */
    void begin() { m_begin = m_clock.elapsed(); }
    void stop()
    {
        m_stop = true;
        if (m_thread.joinable()) { m_thread.join(); }
    }

    // In ms after begin(), -1 for never. Valid after stop().
    int cookiesChanged = -1;
    int journalChanged = -1;
    int cookiesFree = -1;
    int storageFree = -1;
    int anythingChanged = -1;
    int rendererEnded = -1;
    int browserEnded = -1;
    QString lastChange; ///< The file that changed last.

private:
    using Listing = std::map<std::wstring, std::pair<std::uintmax_t, std::filesystem::file_time_type>>;

    Listing list() const
    {
        // What the folder says about a file that is still open can be a little old. Its last word comes when the file is closed.
        Listing found;
        std::error_code error;
        const std::filesystem::path root(m_folder.toStdWString());
        for (std::filesystem::recursive_directory_iterator entry(root, std::filesystem::directory_options::skip_permission_denied, error), end;
             !error && entry != end; entry.increment(error))
        {
            std::error_code ignored;
            if (!entry->is_regular_file(ignored)) { continue; }
            const auto size = entry->file_size(ignored);
            const auto changed = entry->last_write_time(ignored);
            found.emplace(entry->path().lexically_relative(root).wstring(), std::pair { size, changed });
        }
        return found;
    }

    void run()
    {
        constexpr int TickMs = 5;
        constexpr int TicksPerListing = 20;
        const QString cookies = m_folder + u"\\Network\\Cookies"_s;
        const QString journal = cookies + u"-journal"_s;
        const QString storage = m_folder + u"\\Local Storage\\leveldb\\LOCK"_s;
        auto cookiesStamp = stampOf(cookies);
        auto journalStamp = stampOf(journal);
        Listing listing = list();
        qint64 cookiesHeld = -1;
        qint64 storageHeld = -1;
        for (int tick = 1; !m_stop; ++tick)
        {
            Sleep(TickMs);
            if (m_begin < 0) { continue; }
            const int now = static_cast<int>(m_clock.elapsed() - m_begin);
            if (const auto stamp = stampOf(cookies); stamp != cookiesStamp) { cookiesStamp = stamp; cookiesChanged = now; }
            if (const auto stamp = stampOf(journal); stamp != journalStamp) { journalStamp = stamp; journalChanged = now; }
            const auto follow = [now](Hold hold, qint64& held, int& freed)
            {
                if (hold == Hold::Exclusive || hold == Hold::Shared) { held = now; freed = -1; }
                else if (held >= 0 && freed < 0) { freed = now; }
            };
            follow(holdOf(cookies), cookiesHeld, cookiesFree);
            follow(holdOf(storage), storageHeld, storageFree);
            if (rendererEnded < 0 && m_renderer.get() && m_renderer.ended()) { rendererEnded = now; }
            if (browserEnded < 0 && m_browser.get() && m_browser.ended()) { browserEnded = now; }
            if (tick % TicksPerListing != 0) { continue; }
            Listing next = list();
            for (const auto& [name, stamp] : next)
            {
                const auto known = listing.find(name);
                if (known == listing.end() || known->second != stamp) { anythingChanged = now; lastChange = QString::fromStdWString(name); }
            }
            for (const auto& entry : listing)
            {
                if (!next.contains(entry.first)) { anythingChanged = now; lastChange = QString::fromStdWString(entry.first) + u" (removed)"_s; }
            }
            listing = std::move(next);
        }
    }

    const QString m_folder;
    const Process m_renderer;
    const Process m_browser;
    QElapsedTimer m_clock = [] { QElapsedTimer clock; clock.start(); return clock; }();
    std::atomic<qint64> m_begin { -1 };
    std::atomic<bool> m_stop { false };
    std::thread m_thread; ///< Last: it uses the members above.
};

// ------------------------------------------------------------------------------------------------- A, B and C: closing, opening

class Lane;

constexpr auto ControlWords = "control: the same page loaded again without a close";
constexpr auto AtOnceWords = "new page at once";
constexpr auto KilledWords = "browser killed right after the cookie was set";

/** One way from the old page to the new one. */
struct Way
{
    const char* letter;
    const char* words;
    bool (*pass)(Lane&);  ///< False when no new page came.
    int rotations = 1000; ///< Rounds per lane, for a case that needs fewer than the others.
    bool keepsSession = false;     ///< The session cookie has to be there afterwards as well.
    const char* control = nullptr; ///< The words of the case it is compared with, where that is not the usual one.
};

constexpr auto SharedSetting = "other pages open"_L1;

struct LaneJob
{
    QString name;
    QString folder;
    QString switches;
    QString setting;             ///< The first words of its cases.
    QString baseline;            ///< Another setting that its cases are compared with, each with the one of the same words.
    bool keeper = false;         ///< Keeps a page of another profile open.
    bool alone = false;          ///< Its page is the only one of its browser process.
    std::vector<Way> ways;
    int first = 0;
    int rotations = 0;
    qint64 end = 0;
    int watches = 0;
    int settle = 0;
};

/** One profile that is closed and opened again and again. */
class Lane
{
public:
    Lane(Lab& lab, LaneJob job)
        : m_lab(lab), m_job(std::move(job)), m_profile(u"app-"_s + m_job.name), m_browser(lab, m_job.folder, m_job.switches)
    {
        for (const Way& way : m_job.ways)
        {
            const QString control = controlOf(way);
            m_lab.change(m_lab.at(QLatin1StringView(way.letter), title(way)), [&](Case& made)
            {
                made.control = control;
                made.keepsSession = way.keepsSession;
            });
        }
    }
    ~Lane()
    {
        letGo();
        close();
        m_keeper.reset();
    }
    Lane(const Lane&) = delete;
    Lane& operator=(const Lane&) = delete;

    void run()
    {
        if (!prepare()) { m_lab.note(m_job.name, u"gave up at the start. "_s + m_browser.problems.join(u", "_s)); return; }
        if (m_job.alone)
        {
            close();
            while (m_lab.sharedLeft > 0 && m_lab.now() < m_lab.plan().sharedEnd + OthersMs) { rest(100); }
            if (!open() && !recover()) { return; }
        }
        for (int watch = 0; watch < m_job.watches; ++watch) { if (!watchClose() && !recover()) { return; } }
        const std::size_t count = m_job.ways.size();
        for (int rotation = 0; rotation < m_job.rotations; ++rotation)
        {
            for (std::size_t step = 0; step < count; ++step)
            {
                if (m_lab.now() > m_job.end) { m_lab.note(m_job.name, u"out of time in rotation %1"_s.arg(rotation + 1)); return; }
                const Way& way = m_job.ways.at((step + static_cast<std::size_t>(m_job.first)) % count);
                if (rotation >= way.rotations || m_lab.hopeless(m_lab.at(QLatin1StringView(way.letter), title(way)))) { continue; }
                if (!round(way) && !recover()) { m_lab.note(m_job.name, u"gave up"_s); return; }
            }
        }
        m_lab.note(m_job.name, u"finished"_s);
    }

    // ---- Steps for the ways

    void close()
    {
        m_closing.start();
        page.reset();
        m_closeMs = static_cast<int>(m_closing.elapsed());
    }
    bool open() { return create() && load(); }
    /** The new page, which has not been anywhere yet. */
    bool create()
    {
        page = m_browser.open(m_profile);
        return static_cast<bool>(page);
    }
    /** Goes to the test page and keeps what it finds. */
    bool load()
    {
        const std::optional<QJsonObject> found = page->load(m_lab.address(u"/page"_s));
        if (!found) { m_browser.problems.append(u"the page did not load"_s); return false; }
        m_found = *found;
        m_openMs = static_cast<int>(m_closing.elapsed());
        return true;
    }
    bool loadAgain()
    {
        m_closing.start();
        return load();
    }
    std::unique_ptr<Page> another() { return m_browser.open(m_profile); }
    DWORD renderer() const { return page ? m_browser.rendererOf(*page) : 0; }
    /** For a round that counts but was not quite what its words say. */
    void remark(const QString& text) { m_browser.problems.append(text); }

    void waitForCookieFile()
    {
        QElapsedTimer clock;
        clock.start();
        Hold hold = Hold::Missing;
        const bool isFree = waitUntilFree(cookieFile(), HoldLimitMs, &hold);
        m_waitMs = static_cast<int>(clock.elapsed());
        if (!isFree) { remark(u"the cookie file was still open after 5 s"_s); }
        else if (hold == Hold::Missing) { remark(u"there was no cookie file to wait for"_s); }
    }

    /** H: asks for the marker once, before the page goes anywhere. What becomes of its cookies is compared with that. */
    bool knock()
    {
        m_marker = lookForMarker(true);
        return m_marker.has_value();
    }
    /** The same question, answered from the list of all cookies. */
    bool knockInTheList()
    {
        const auto all = cookiesOf(*page);
        if (!all) { remark(u"DevTools did not list the cookies"_s); return false; }
        m_marker = std::ranges::any_of(*all, [](const QJsonValue& cookie) { return cookie["domain"_L1].toString() == "marker.invalid"_L1; });
        return true;
    }
    /** After knock(). Other cookies that last are no proof: some are there while every sign-in is gone. Which ones, the lab says. */
    bool storeIsOpen()
    {
        if (m_marker.value_or(false)) { return true; }
        const auto all = cookiesOf(*page);
        QStringList strays;
        for (const QJsonValue& cookie : all.value_or(QJsonArray()))
        {
            if (!cookie["session"_L1].toBool()) { strays.append(cookie["name"_L1].toString() + u" of "_s + cookie["domain"_L1].toString()); }
        }
        if (!strays.isEmpty()) { remark(u"no marker, and yet cookies that last: "_s + strays.join(u", "_s)); }
        return false;
    }
    /** Asks until the marker is there. False when it does not come. */
    bool knockUntilThere(int ms)
    {
        QElapsedTimer clock;
        clock.start();
        m_marker = false;
        for (bool first = true; clock.elapsed() <= ms; first = false)
        {
            if (!first) { rest(KnockAgainMs); }
            if (!lookForMarker(first).value_or(false)) { continue; }
            if (!first) { m_lab.time(u"H"_s, m_job.setting + u", a marker that was missing at first came"_s, static_cast<int>(clock.elapsed())); }
            m_marker = true;
            return true;
        }
        m_lab.time(u"H"_s, m_job.setting + u", a marker that was missing at first came"_s, -1);
        return false;
    }

    bool takeSession()
    {
        QElapsedTimer clock;
        clock.start();
        const auto all = cookiesOf(*page);
        if (!all) { remark(u"DevTools did not list the cookies"_s); return false; }
        m_session = sessionOnly(*all);
        m_lab.time(u"I"_s, m_job.setting + u", session cookies read"_s, static_cast<int>(clock.elapsed()));
        return true;
    }
    void giveSessionBack()
    {
        QElapsedTimer clock;
        clock.start();
        const QStringList refused = setCookies(*page, std::exchange(m_session, {}), true);
        if (!refused.isEmpty()) { remark(u"Edge refused to take back "_s + refused.join(u", "_s)); }
        m_lab.time(u"I"_s, m_job.setting + u", session cookies written back"_s, static_cast<int>(clock.elapsed()));
    }

    bool askForCookies(const wchar_t* address = L"")
    {
        const auto manager = page->cookies();
        return manager && answered<ICoreWebView2GetCookiesCompletedHandler>(AnswerMs,
            [&](auto* handler) { return manager->GetCookies(address, handler); }, [](HRESULT, ICoreWebView2CookieList*) {});
    }
    /** Chromium's storage service writes the cookies out after any deletion of cookies, even one that matches nothing. */
    bool flushByClearing()
    {
        return page->devTools(L"Storage.clearDataForOrigin", { { u"origin"_s, u"https://flush.invalid"_s }, { u"storageTypes"_s, u"cookies"_s } })
            .has_value();
    }
    bool flushByDevToolsDelete()
    {
        return page->devTools(L"Network.setCookie", { { u"name"_s, u"flush"_s }, { u"value"_s, u"1"_s }, { u"url"_s, u"https://flush.invalid/"_s } }) &&
               page->devTools(L"Network.deleteCookies", { { u"name"_s, u"flush"_s }, { u"url"_s, u"https://flush.invalid/"_s } });
    }
    /** The same with documented calls only. DeleteCookie() does not answer, so the question after it has to. */
    bool flushByManager()
    {
        const auto manager = page->cookies();
        ComPtr<ICoreWebView2Cookie> cookie;
        return manager && SUCCEEDED(manager->CreateCookie(L"flush", L"1", L"flush.invalid", L"/", cookie.put())) &&
               SUCCEEDED(manager->AddOrUpdateCookie(cookie.get())) && SUCCEEDED(manager->DeleteCookie(cookie.get())) &&
               askForCookies(L"https://flush.invalid/");
    }
    /** Ends the browser process and all below it, as a crash or a power cut would. */
    void kill() { kill(page->browser()); }
    void kill(DWORD browser)
    {
        std::vector<std::unique_ptr<Process>> processes;
        for (const DWORD id : treeOf(browser)) { processes.push_back(std::make_unique<Process>(id, SYNCHRONIZE | PROCESS_TERMINATE)); }
        for (const auto& process : processes) { if (process->get()) { TerminateProcess(process->get(), 1); } }
        for (const auto& process : processes) { process->ended(3000); }
        close();
        m_browser.forget();
    }

    QString cookieFile() const { return m_folder + u"\\Network\\Cookies"_s; }
    /** Whoever has it open has the profile's localStorage. */
    QString storageLock() const { return m_folder + u"\\Local Storage\\leveldb\\LOCK"_s; }

    std::unique_ptr<Page> page;
    std::unique_ptr<Page> anchor;                     ///< A second page of the profile, closed at the end of the round.
    ComPtr<ICoreWebView2Profile> heldProfile;         ///< Let go at the end of the round, like the next ones.
    ComPtr<ICoreWebView2CookieManager> heldCookies;
    std::unique_ptr<FileGrip> grip;
    std::unique_ptr<Questioner> questioner;

private:
    QString title(const Way& way) const { return m_job.setting + u", "_s + QLatin1StringView(way.words); }
    /** The case that shows what happens without what this way does. */
    QString controlOf(const Way& way) const
    {
        // The same steps where only the switch is missing.
        if (!m_job.baseline.isEmpty()) { return m_job.baseline + u", "_s + QLatin1StringView(way.words); }
        const char letter = way.letter[0];
        const QLatin1StringView without(way.control ? way.control : letter == 'C' ? KilledWords : letter == 'A' ? "" : AtOnceWords);
        if (without.isEmpty() || without == QLatin1StringView(way.words)) { return {}; }
        return m_job.setting + u", "_s + without;
    }
    /** Nothing when Edge does not say. */
    std::optional<bool> lookForMarker(bool isFirst)
    {
        QElapsedTimer clock;
        clock.start();
        const std::optional<bool> there = seesMarker(*page);
        if (!there) { remark(u"Edge did not say whether the marker is there"_s); }
        else if (isFirst)
        {
            m_lab.time(u"H"_s, m_job.setting + u", look-up of the marker, which was %1"_s.arg(*there ? u"there"_s : u"missing"_s),
                       static_cast<int>(clock.elapsed()));
        }
        return there;
    }

    bool mark(Age age, const QString& value)
    {
        page->forget();
        page->tell({ { u"order"_s, u"mark"_s }, { u"age"_s, QLatin1StringView(AgeKeys.at(age)) }, { u"value"_s, value } });
        const auto marked = page->hear(u"marked"_s, AnswerMs);
        if (!marked) { m_browser.problems.append(u"the page did not store anything"_s); return false; }
        if (const QString problem = marked->value("problem"_L1).toString(); !problem.isEmpty()) { m_browser.problems.append(problem); }
        if (!marked->value("stored"_L1).toBool(true)) { m_browser.problems.append(u"Edge did not take a cookie"_s); return false; }
        m_expected.at(age) = value;
        return true;
    }

    /** Compares what the page found with what was stored. The cookies are those that Edge sent with the page's own request. */
    Missing compare() const
    {
        Missing missing;
        QMap<QString, QString> sent;
        for (const QString& pair : m_found.value("sent"_L1).toString().split(u';'))
        {
            sent.insert(pair.section(u'=', 0, 0).trimmed(), pair.section(u'=', 1).trimmed());
        }
        for (std::size_t age = 0; age < AgeCount; ++age)
        {
            const QString key = QLatin1StringView(AgeKeys.at(age));
            const std::array<QString, StoreCount> values { sent.value(u"page-"_s + key), sent.value(u"server-"_s + key),
                                                           m_found.value("local"_L1).toObject().value(key).toString(),
                                                           m_found.value("base"_L1).toObject().value(key).toString() };
            for (std::size_t store = 0; store < StoreCount; ++store)
            {
                missing.gone.at(store).at(age) = values.at(store) != m_expected.at(age);
                missing.stale.at(store).at(age) = missing.gone.at(store).at(age) && !values.at(store).isEmpty();
            }
        }
        missing.session = sent.value(u"session"_s) != m_expected.at(Two);
        return missing;
    }

    /** The first life of the profile: stores the old marks and lives long enough for Edge to write them out by itself. */
    bool prepare()
    {
        // Without the other page every round would measure something else than its words say.
        if (!keepOther()) { return false; }
        bool opened = open();
        for (int attempt = 0; attempt < 2 && !opened; ++attempt)
        {
            m_browser.forget();
            rest(3000);
            opened = open();
        }
        if (!opened || !mark(Old, u"1"_s) || !mark(Two, u"2"_s) || !mark(Now, u"2"_s)) { return false; }
        if (!setMarker(*page)) { m_browser.problems.append(u"Edge did not take the marker"_s); return false; }
        if (const auto profile = page->profile()) { m_folder = readText(profile.get(), &ICoreWebView2Profile::get_ProfilePath); }
        if (m_folder.isEmpty()) { m_browser.problems.append(u"Edge does not say where the profile is"_s); return false; }
        if (m_job.first == 0) { m_lab.note(m_job.name, u"Edge %1, profile started"_s.arg(m_browser.version())); }
        rest(m_lab.plan().oldAge);
        if (m_job.first == 0)
        {
            QStringList files;
            for (const QFileInfo& file : QDir(m_folder + u"\\Network"_s).entryInfoList(QDir::Files | QDir::Hidden, QDir::Name))
            {
                files.append(u"%1 (%2)"_s.arg(file.fileName()).arg(file.size()));
            }
            m_lab.note(m_job.name, u"files in the profile's folder Network, with sizes: "_s + files.join(u", "_s));
        }
        return reopen(u"at the start"_s);
    }

    /** Opens the page of the other profile, if this lane keeps one and it is not there. */
    bool keepOther()
    {
        if (!m_job.keeper || (m_keeper && !Process(m_keeper->browser()).ended())) { return true; }
        m_keeper = m_browser.open(u"app-keeper"_s);
        if (m_keeper && m_keeper->load(m_lab.address(u"/page"_s))) { return true; }
        m_browser.problems.append(u"the other page did not load"_s);
        return false;
    }

    /** Closes, waits long enough for everything to settle, and opens again. The old marks are there afterwards. */
    bool reopen(const QString& when)
    {
        constexpr int CleanMs = 4000;
        close();
        rest(CleanMs);
        if (!open()) { return false; }
        const Missing missing = compare();
        if (!missing.oldMark()) { return true; }
        m_lab.note(m_job.name, u"old marks were missing %1 and are stored again: %2"_s.arg(when, describe(missing)));
        if (!mark(Old, u"1"_s)) { return false; }
        close();
        rest(CleanMs);
        return open();
    }

    /** After a round that got stuck. */
    bool recover()
    {
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            letGo();
            close();
            m_browser.forget();
            rest(2000);
            if (keepOther() && open() && reopen(u"after a stuck round"_s)) { return true; }
        }
        return false;
    }

    void letGo()
    {
        anchor.reset();
        heldProfile.reset();
        heldCookies.reset();
        grip.reset();
        questioner.reset();
    }

    QString describe(const Missing& missing) const
    {
        QStringList parts;
        if (missing.session) { parts.append(u"session cookie"_s); }
        for (std::size_t store = 0; store < StoreCount; ++store)
        {
            QStringList ages;
            for (std::size_t age = 0; age < AgeCount; ++age)
            {
                if (!missing.gone.at(store).at(age)) { continue; }
                ages.append(QLatin1StringView(AgeWords.at(age)) + (missing.stale.at(store).at(age) ? u" (earlier value)"_s : QString()));
            }
            if (!ages.isEmpty()) { parts.append(QLatin1StringView(StoreWords.at(store)) + u": "_s + ages.join(u" + "_s)); }
        }
        for (const auto place : { "local"_L1, "base"_L1 })
        {
            if (const QString error = m_found.value(place).toObject().value("error"_L1).toString(); !error.isEmpty()) { parts.append(error); }
        }
        return parts.join(u"; "_s);
    }

    /** False when the lane has to recover. */
    bool round(const Way& way)
    {
        Case& result = m_lab.at(QLatin1StringView(way.letter), title(way));
        const auto stuck = [&]
        {
            if (m_browser.problems.isEmpty()) { m_browser.problems.append(u"Edge refused the call that belongs to it"_s); }
            m_lab.note(m_job.name, u"stuck in \"%1\": %2"_s.arg(title(way), m_browser.problems.join(u", "_s)));
            m_lab.change(result, [](Case& changed) { ++changed.stuck; });
            return false;
        };
        m_browser.problems.clear();
        m_waitMs = -1;
        m_marker.reset();
        const QString value = QString::number(++m_value);
        if (!mark(Two, value)) { return stuck(); }
        rest(m_job.settle);
        if (!mark(Now, value) || !way.pass(*this)) { return stuck(); }

        // The new page has loaded, so its cookie store has been opened by now, if it could be. The old profile may still have the file.
        const Hold hold = holdOf(cookieFile());
        const Missing missing = compare();
        const bool lost = missing.cookies() || (way.keepsSession && missing.session);
        if (m_marker) { m_lab.knocked(title(way), *m_marker, missing.cookies()); }
        const QStringList problems = std::exchange(m_browser.problems, {});
        m_lab.change(result, [&](Case& changed)
        {
            ++changed.rounds;
            if (lost) { ++changed.count; }
            for (std::size_t store = 0; store < StoreCount; ++store)
            {
                for (std::size_t age = 0; age < AgeCount; ++age)
                {
                    if (missing.gone.at(store).at(age)) { ++changed.gone.at(store).at(age); }
                    if (missing.stale.at(store).at(age)) { ++changed.stale.at(store).at(age); }
                }
            }
            if (missing.cookies()) { ++changed.withoutStore; }
            if (missing.oldCookie()) { ++changed.withOld; }
            if (missing.stale.at(PageCookie).at(Now) || missing.stale.at(ServerCookie).at(Now)) { ++changed.tooEarly; }
            if (missing.session) { ++changed.sessions; }
            if (hold == Hold::Free || hold == Hold::Missing)
            {
                ++changed.unheld;
                if (lost) { ++changed.unheldAndLost; }
            }
            changed.openMs.push_back(m_openMs);
            if (m_waitMs >= 0) { changed.waitMs.push_back(m_waitMs); }
            for (const QString& problem : problems) { ++changed.outcomes[u"on the way: "_s + problem]; }
        });
        letGo();
        if (!lost && !missing.everythingElse()) { return true; }

        const bool tell = m_lab.mayTell(result);
        if (tell)
        {
            m_lab.print(u"LOSS %1 %2 (%3): missing %4. The page itself sees \"%5\". The cookie file %6. Close() took %7 ms, the new page had loaded after %8 ms."_s
                            .arg(QLatin1StringView(way.letter), title(way), m_job.name, describe(missing), m_found.value("own"_L1).toString(),
                                 words(hold)).arg(m_closeMs).arg(m_openMs));
        }
        // After a killed browser there is nothing to repair, and the next round stores the younger marks anyway.
        if (way.letter[0] == 'C') { return !missing.oldMark() || reopen(u"after a killed browser"_s); }

        rest(1000);
        const Hold later = holdOf(cookieFile());
        page->tell({ { u"order"_s, u"read"_s } });
        if (const auto again = page->hear(u"marks"_s, AnswerMs)) { m_found = *again; }
        const bool healed = !compare().cookies();
        close();
        waitForCookieFile();
        if (!open()) { return false; }
        const Missing left = compare();
        const bool repaired = !left.cookies();
        if (lost)
        {
            m_lab.change(result, [&](Case& changed)
            {
                ++changed.repairs;
                if (later == Hold::Free || later == Hold::Missing) { ++changed.unheldLater; }
                if (healed) { ++changed.healed; }
                if (repaired) { ++changed.repaired; }
            });
        }
        if (tell)
        {
            const bool complete = repaired && !left.everythingElse();
            m_lab.print(u"     1 s later (%1) the cookie file %2. After a clean reopening %3"_s
                            .arg(m_job.name, words(later), complete ? u"everything that lasts is back"_s : u"still missing: "_s + describe(left)));
        }
        return !left.oldMark() || reopen(u"after a loss"_s);
    }

    /** C: closes the page and leaves the profile alone while somebody looks at its files. */
    bool watchClose()
    {
        const QString setting = m_job.setting + u", "_s;
        if (!mark(Two, QString::number(++m_value))) { return false; }
        rest(m_job.settle);
        const Hold held = holdOf(cookieFile());
        m_lab.count(u"C"_s, setting + u"cookie file of an open page: others may open it"_s, held != Hold::Exclusive, words(held));

        const DWORD renderer = m_browser.rendererOf(*page);
        const QByteArray name = "probe-" + QByteArray::number(++m_value) + "-end";
        Watch watch(m_folder, renderer, page->browser());
        rest(200);
        page->forget();
        page->tell({ { u"order"_s, u"cookie"_s }, { u"name"_s, QString::fromLatin1(name) } });
        const auto marked = page->hear(u"marked"_s, AnswerMs);
        if (!marked || !marked->value("stored"_L1).toBool(true)) { return false; }
        watch.begin();
        close();
        m_lab.time(u"C"_s, setting + u"Close() itself"_s, m_closeMs);
        rest(WatchMs);
        watch.stop();
        m_lab.time(u"C"_s, setting + u"renderer process ended"_s, watch.rendererEnded);
        m_lab.time(u"C"_s, setting + u"cookie file changed for the last time"_s, watch.cookiesChanged);
        m_lab.time(u"C"_s, setting + u"its journal changed for the last time"_s, watch.journalChanged);
        m_lab.time(u"C"_s, setting + u"cookie file no longer open"_s, watch.cookiesFree);
        m_lab.time(u"C"_s, setting + u"lock file of localStorage no longer open"_s, watch.storageFree);
        m_lab.time(u"C"_s, setting + u"any file of the profile changed for the last time"_s, watch.anythingChanged);
        if (m_job.alone) { m_lab.time(u"C"_s, setting + u"browser process ended"_s, watch.browserEnded); }

        // The names of cookies are plain text in that file; only the values are encrypted.
        const auto contains = [&name](const QString& path, bool* readable)
        {
            std::ifstream file(std::filesystem::path(path.toStdWString()), std::ios::binary);
            *readable = file.is_open();
            const std::string content { std::istreambuf_iterator<char>(file), {} };
            return content.find(name.constData()) != std::string::npos;
        };
        bool readable = false;
        bool hasLog = false; // SQLite's write-ahead log, should Edge use one.
        const bool there = contains(cookieFile(), &readable) || contains(cookieFile() + u"-wal"_s, &hasLog);
        const QString last = watch.lastChange.isEmpty() ? QString() : u"last changed: "_s + watch.lastChange;
        m_lab.count(u"C"_s, setting + u"cookie set just before the close is not in the file %1 s later"_s.arg(WatchMs / 1000), !there,
                    readable ? last : u"the file could not be read"_s);
        return open();
    }

    Lab& m_lab;
    const LaneJob m_job;
    const QString m_profile;
    QString m_folder;                              ///< Of the profile, as Edge names it.
    Browser m_browser;
    std::unique_ptr<Page> m_keeper;
    std::array<QString, AgeCount> m_expected;
    QJsonObject m_found;
    int m_value = 10;
    QElapsedTimer m_closing;                       ///< Since the last close.
    int m_openMs = 0;                              ///< From there to the loaded page, waiting included.
    int m_closeMs = 0;                             ///< Close() itself.
    int m_waitMs = -1;
    std::optional<bool> m_marker;                  ///< What the last knock of this round said.
    QJsonArray m_session;                          ///< Taken before the close.
};

/** No close at all. Must lose nothing, or the lab itself is wrong. */
bool sameAgain(Lane& lane)
{
    return lane.loadAgain();
}

bool atOnce(Lane& lane)
{
    lane.close();
    return lane.open();
}

template <int Ms>
bool after(Lane& lane)
{
    lane.close();
    rest(Ms);
    return lane.open();
}

bool afterRenderer(Lane& lane)
{
    const Process renderer(lane.renderer());
    if (!renderer.get()) { lane.remark(u"its renderer process is unknown, so this was \"at once\""_s); }
    lane.close();
    if (!pump([&] { return renderer.ended(); }, HoldLimitMs)) { lane.remark(u"the renderer process still ran after 5 s"_s); }
    return lane.open();
}

bool afterCookieFile(Lane& lane)
{
    lane.close();
    lane.waitForCookieFile();
    return lane.open();
}

bool newPageFirst(Lane& lane)
{
    auto next = lane.another();
    lane.close();
    lane.page = std::move(next);
    return lane.page && lane.load();
}

bool withAnchor(Lane& lane)
{
    lane.anchor = lane.another();
    return lane.anchor && atOnce(lane);
}

template <bool (Lane::*Step)()>
bool stepThenAtOnce(Lane& lane)
{
    return (lane.*Step)() && atOnce(lane);
}

template <bool (Lane::*Step)()>
bool stepThenKill(Lane& lane)
{
    if (!(lane.*Step)()) { return false; }
    lane.kill();
    return lane.open();
}

bool cookiesAsked(Lane& lane)
{
    return lane.askForCookies() && atOnce(lane);
}

/** H: the knock changes nothing here. It only shows whether it would have known. */
bool atOnceWithKnock(Lane& lane)
{
    lane.close();
    return lane.create() && lane.knock() && lane.load();
}

/** H: nothing but asking again until the marker is there. */
bool knockedUntilThere(Lane& lane)
{
    lane.close();
    if (!lane.create()) { return false; }
    if (!lane.knockUntilThere(HoldLimitMs)) { lane.remark(u"the marker never came"_s); }
    return lane.load();
}

/**
 * I: as the program does it where no page of the profile is left; see src/engine/common/ProfileKeeper.h. With HeldMs somebody
 * takes the file between the question and the new page, and then the knock has to say so.
 */
template <int HeldMs>
bool wholeRepair(Lane& lane)
{
    constexpr std::array PausesMs { 250, 1000, 2000 };
    if (!lane.takeSession()) { return false; }
    lane.close();
    for (std::size_t attempt = 0;; ++attempt)
    {
        lane.waitForCookieFile();
        if constexpr (HeldMs > 0)
        {
            if (attempt == 0)
            {
                lane.grip = std::make_unique<FileGrip>(lane.cookieFile(), HeldMs);
                if (!lane.grip->holds()) { lane.remark(u"this program could not take the file"_s); }
            }
        }
        if (!lane.create() || !lane.knock()) { return false; }
        if (lane.storeIsOpen() || attempt == PausesMs.size()) { break; }
        lane.remark(u"no store in attempt %1"_s.arg(attempt + 1));
        lane.page.reset();
        rest(PausesMs.at(attempt));
    }
    lane.giveSessionBack();
    return lane.load();
}

/** I: as the program does it where the old page is still there. */
bool newPageFirstWithKnock(Lane& lane)
{
    auto next = lane.another();
    lane.close();
    lane.page = std::move(next);
    return lane.page && lane.knock() && lane.load();
}

/** I: the question itself opens the file for a moment. Here it is asked all the time while Edge opens it. */
bool askedWhileOpening(Lane& lane)
{
    lane.close();
    lane.waitForCookieFile();
    lane.questioner = std::make_unique<Questioner>(lane.cookieFile());
    if (!lane.create() || !lane.knock() || !lane.load()) { return false; }
    if (lane.questioner->stop() == 0) { lane.remark(u"the question never got at the file itself"_s); }
    return true;
}

/** I: what would happen if the question kept the file open. */
bool heldWhileOpening(Lane& lane)
{
    lane.close();
    lane.waitForCookieFile();
    lane.grip = std::make_unique<FileGrip>(lane.cookieFile());
    if (!lane.grip->holds()) { lane.remark(u"this program could not take the file"_s); }
    return lane.create() && lane.knock() && lane.load();
}

/** I: somebody has a file only while the new page begins. Can the marker be there although other cookies are not? */
template <int HeldMs, QString (Lane::*File)() const, bool (Lane::*Knock)()>
bool heldForAMoment(Lane& lane)
{
    lane.close();
    lane.waitForCookieFile();
    lane.grip = std::make_unique<FileGrip>((lane.*File)(), HeldMs);
    if (!lane.grip->holds()) { lane.remark(u"this program could not take the file"_s); }
    return lane.create() && (lane.*Knock)() && lane.load();
}

/** C: the power goes this long after a sign-in. */
template <int Ms>
bool killedAfter(Lane& lane)
{
    rest(Ms);
    lane.kill();
    return lane.open();
}

/** C: the same, but the page had been closed properly before. The browser process lives on for a moment. */
template <int Ms>
bool killedAfterClose(Lane& lane)
{
    const DWORD browser = lane.page->browser();
    lane.close();
    rest(Ms);
    lane.kill(browser);
    return lane.open();
}

constexpr auto KnockWords = "new page at once, the marker looked up first";
constexpr auto RepairWords = "the whole repair";
constexpr auto NewFirstWords = "new controller made before the old one is closed, the marker looked up first";
constexpr auto HeldWords = "file free, then held by this program while the new page opens";

const std::vector<Way>& closingWays()
{
    static const std::vector<Way> ways
    {
        { "A", AtOnceWords, &atOnce },
        { "A", "new page when the renderer process has ended", &afterRenderer },
        { "A", "new page after 100 ms", &after<100> },
        { "A", "new page after 300 ms", &after<300> },
        { "A", "new page after 1000 ms", &after<1000> },
        { "A", "new page after 3000 ms", &after<3000> },
    };
    return ways;
}

std::vector<Way> sharedWays()
{
    std::vector<Way> ways = closingWays();
    // Fewer rounds for those of which nothing is expected, so that the others get more.
    ways.insert(ways.end(),
    {
        { "A", ControlWords, &sameAgain, 2 },
        { "B", "new controller made before the old one is closed", &newPageFirst },
        { "B", "GetCookies() before the close, new page at once", &cookiesAsked, 3 },
        { "B", "ICoreWebView2Profile held over the close, new page at once",
          [](Lane& lane) { lane.heldProfile = lane.page->profile(); return lane.heldProfile && atOnce(lane); }, 3 },
        { "B", "ICoreWebView2CookieManager held over the close, new page at once",
          [](Lane& lane) { lane.heldCookies = lane.page->cookies(); return lane.heldCookies && atOnce(lane); }, 3 },
        { "B", "hidden second controller keeps the profile, new page at once", &withAnchor },
        { "B", "flush by DevTools Storage.clearDataForOrigin, new page at once", &stepThenAtOnce<&Lane::flushByClearing> },
        { "B", "flush by CookieManager DeleteCookie, new page at once", &stepThenAtOnce<&Lane::flushByManager> },
        { "B", "new page when nobody has the cookie file open", &afterCookieFile },
        { "I", RepairWords, &wholeRepair<0>, 1000, true },
        { "H", KnockWords, &atOnceWithKnock },
        { "I", NewFirstWords, &newPageFirstWithKnock, 1000, true },
        { "H", "new page at once, the marker looked up until it is there", &knockedUntilThere },
        // The same case once more: it is the one that counts.
        { "I", RepairWords, &wholeRepair<0>, 1000, true },
        { "I", "file free, then asked for all the time while the new page opens", &askedWhileOpening },
        { "I", HeldWords, &heldWhileOpening, 2 },
        { "I", "the whole repair, but the file is taken for 1.5 s after the question", &wholeRepair<1500>, 1000, true, HeldWords },
        { "I", "file held for the first 100 ms of the new page, the marker looked up by its address",
          &heldForAMoment<100, &Lane::cookieFile, &Lane::knock>, 4 },
        { "I", "file held for the first 100 ms of the new page, the marker looked up in the whole list",
          &heldForAMoment<100, &Lane::cookieFile, &Lane::knockInTheList>, 4 },
        { "I", "file held for the first 500 ms of the new page, the marker looked up in the whole list",
          &heldForAMoment<500, &Lane::cookieFile, &Lane::knockInTheList>, 4 },
        { "I", "lock file of localStorage held for the first 1.5 s of the new page", &heldForAMoment<1500, &Lane::storageLock, &Lane::knock>, 4 },
    });
    return ways;
}

std::vector<Way> aloneWays()
{
    std::vector<Way> ways = closingWays();
    ways.insert(ways.end(),
    {
        { "I", RepairWords, &wholeRepair<0>, 1000, true },
        { "H", KnockWords, &atOnceWithKnock },
        { "I", NewFirstWords, &newPageFirstWithKnock, 1000, true },
        { "I", RepairWords, &wholeRepair<0>, 1000, true },
        { "B", "new page when nobody has the cookie file open", &afterCookieFile },
        { "C", KilledWords, [](Lane& lane) { lane.kill(); return lane.open(); }, 2 },
        { "C", "browser killed after GetCookies()", [](Lane& lane) { lane.askForCookies(); lane.kill(); return lane.open(); }, 2 },
        { "C", "browser killed after flush by DevTools Storage.clearDataForOrigin", &stepThenKill<&Lane::flushByClearing>, 2 },
        { "C", "browser killed after flush by DevTools Network.deleteCookies", &stepThenKill<&Lane::flushByDevToolsDelete>, 2 },
        { "C", "browser killed after flush by CookieManager DeleteCookie", &stepThenKill<&Lane::flushByManager>, 2 },
        { "C", "browser killed 6 s after the cookie was set", &killedAfter<6000>, 1 },
        { "C", "browser killed 35 s after the cookie was set", &killedAfter<35000>, 1 },
        { "C", "browser killed 300 ms after the close", &killedAfterClose<300>, 2 },
    });
    return ways;
}

/** Those that belong to the questions of this run, and what they are compared with. */
std::vector<Way> chosen(const Lab& lab, std::vector<Way> ways)
{
    const bool comparesWithAtOnce = lab.asks('B') || lab.asks('H') || lab.asks('I');
    const bool needsControl = comparesWithAtOnce || lab.asks('A');
    std::erase_if(ways, [&](const Way& way)
    {
        const QLatin1StringView words(way.words);
        return !lab.asks(way.letter[0]) && !(comparesWithAtOnce && words == QLatin1StringView(AtOnceWords))
            && !(needsControl && words == QLatin1StringView(ControlWords));
    });
    return ways;
}

// ----------------------------------------------------------------------------------------------- B: what a kept profile costs

struct Usage
{
    double privateMb = 0;    ///< Committed.
    double workingMb = 0;    ///< Private working set, the figure of the app's sidebar. 0 where Windows does not tell.
    int processes = 0;
};

Usage usageOf(const std::vector<DWORD>& processes)
{
    // PROCESS_MEMORY_COUNTERS_EX2, spelled out as in MemoryStats.cpp, because older SDKs do not have it.
    struct Counters
    {
        PROCESS_MEMORY_COUNTERS_EX base;
        SIZE_T privateWorkingSet;
        ULONG64 sharedCommit;
    };
    constexpr double Mb = 1000000.0;
    Usage usage;
    for (const DWORD id : processes)
    {
        const Process process(id, PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ);
        Counters counters {};
        counters.base.cb = sizeof(counters);
        auto* const basic = reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters);
        if (!process.get() || (!GetProcessMemoryInfo(process.get(), basic, sizeof(counters)) &&
                               !GetProcessMemoryInfo(process.get(), basic, sizeof(counters.base))))
        {
            continue;
        }
        ++usage.processes;
        usage.privateMb += static_cast<double>(counters.base.PrivateUsage) / Mb;
        usage.workingMb += static_cast<double>(counters.privateWorkingSet) / Mb;
    }
    return usage;
}

/** Opens a page in each of a few profiles, closes them, and says after every step what the browser process and its children use. */
void measureCost(Lab& lab, const QString& name, const QString& switches, bool anchors)
{
    constexpr int CalmMs = 5000;
    Browser browser(lab, name, switches);
    const auto keeper = browser.open(u"app-keeper"_s);
    if (!keeper || !keeper->load(lab.address(u"/page"_s))) { lab.note(name, u"no page. "_s + browser.problems.join(u", "_s)); return; }
    rest(CalmMs);
    const DWORD process = keeper->browser();
    const Usage start = usageOf(treeOf(process));
    const auto report = [&](const QString& state)
    {
        rest(CalmMs);
        const Usage now = usageOf(treeOf(process));
        lab.cost(u"COST B %1, %2 profiles %3 : %4 MB private and %5 MB private working set more than before, %6 processes more"_s
                     .arg(name).arg(CostProfiles).arg(state).arg(now.privateMb - start.privateMb, 0, 'f', 1)
                     .arg(now.workingMb - start.workingMb, 0, 'f', 1).arg(now.processes - start.processes));
    };
    lab.cost(u"COST B %1, one page open : %2 MB private, %3 MB private working set, %4 processes"_s.arg(name)
                 .arg(start.privateMb, 0, 'f', 1).arg(start.workingMb, 0, 'f', 1).arg(start.processes));

    const auto profile = [](int number) { return u"app-cost-%1"_s.arg(number); };
    const QJsonObject mark { { u"order"_s, u"mark"_s }, { u"age"_s, u"two"_s }, { u"value"_s, u"7"_s } };
    std::vector<std::unique_ptr<Page>> pages;
    for (int number = 0; number < CostProfiles; ++number)
    {
        pages.push_back(browser.open(profile(number)));
        if (!pages.back() || !pages.back()->load(lab.address(u"/page"_s))) { lab.note(name, u"a page did not load"_s); return; }
        pages.back()->tell(mark);
        pages.back()->hear(u"marked"_s, AnswerMs);
    }
    report(u"with a small page open"_s);

    std::vector<std::unique_ptr<Page>> kept;
    if (anchors)
    {
        for (int number = 0; number < CostProfiles; ++number)
        {
            kept.push_back(browser.open(profile(number)));
            if (!kept.back()) { lab.note(name, u"no second controller. "_s + browser.problems.join(u", "_s)); return; }
        }
        pages.clear();
        report(u"kept by an empty hidden controller"_s);
        for (const auto& page : kept)
        {
            if (const auto memory = page->core.as<ICoreWebView2_19>()) { memory->put_MemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW); }
            const auto third = page->core.as<ICoreWebView2_3>();
            bool suspended = false;
            const bool came = third && answered<ICoreWebView2TrySuspendCompletedHandler>(AnswerMs,
                [&](auto* handler) { return third->TrySuspend(handler); }, [&](HRESULT, BOOL done) { suspended = done != FALSE; });
            lab.count(u"B"_s, u"empty hidden controller could not be suspended"_s, !came || !suspended);
        }
        report(u"kept by an empty hidden controller, suspended, low memory"_s);

        // Without its renderer process a controller costs little. Does it still keep the profile?
        int ended = 0;
        for (const auto& page : kept)
        {
            const DWORD id = browser.rendererOf(*page);
            const Process renderer(id, SYNCHRONIZE | PROCESS_TERMINATE);
            if (id && renderer.get() && TerminateProcess(renderer.get(), 1)) { ++ended; }
        }
        report(u"kept by an empty hidden controller whose renderer was ended (%1 had one)"_s.arg(ended));
    }
    else
    {
        pages.clear();
        report(u"closed"_s);
    }

    // Session cookies live exactly as long as the profile does.
    pages.clear();
    for (int number = 0; number < CostProfiles; ++number)
    {
        pages.push_back(browser.open(profile(number)));
        const auto found = pages.back() ? pages.back()->load(lab.address(u"/page"_s)) : std::nullopt;
        const bool alive = found && found->value("sent"_L1).toString().contains("session=7"_L1);
        lab.count(u"B"_s, name + (anchors ? u", the profile died although a controller without a renderer kept it"_s
                                          : u", the profile died after its last page was closed for 5 s"_s),
                  !alive, found ? QString() : u"no page. "_s + browser.problems.join(u", "_s));
    }
    kept.clear();
    pages.clear();
    report(u"closed, with no controller left"_s);
}

// ------------------------------------------------------------------------------------------------- D: boxes that a page opens

enum class Shown { Visible, Hidden, Minimised, MinimisedAndHidden };
enum class Gesture { None, Script, Click };

struct BoxState
{
    Shown shown;
    const char* name;
    const char* words;
};

struct BoxMode
{
    const char* words;
    bool edgeBoxes;
    bool listens;
    bool later;      ///< Takes a deferral and answers a second later.
    bool accepts;
};

struct BoxTrigger
{
    const char* words;
    const char* order; ///< Null: the program reloads the page.
    bool unload;
    Gesture gesture;
};

/** One top-level window of its own, in which pages are visible, hidden or minimised while they open boxes. */
class Boxes
{
public:
    Boxes(Lab& lab, const BoxState& state) : m_lab(lab), m_state(state), m_browser(lab, QLatin1StringView(state.name))
    {
        const int number = static_cast<int>(state.shown);
        m_window = CreateWindowExW(0, L"STATIC", wide(u"Lab: "_s + QLatin1StringView(state.words)), WS_OVERLAPPEDWINDOW,
                                   20 + (number % 2) * 500, 20 + (number / 2) * 360, 480, 340, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    }
    ~Boxes()
    {
        m_page.reset();
        m_keeper.reset();
        if (m_window) { DestroyWindow(m_window); }
    }
    Boxes(const Boxes&) = delete;
    Boxes& operator=(const Boxes&) = delete;

    void run()
    {
        static constexpr std::array<BoxMode, 6> modes
        {{
            { "own boxes off and nobody listens", false, false, false, false },
            { "event not accepted", false, true, false, false },
            { "event accepted at once", false, true, false, true },
            { "event deferred, accepted after 1 s", false, true, true, true },
            { "event deferred, not accepted after 1 s", false, true, true, false },
            // Last, because a box of Edge's that nobody can close may hang this whole thread.
            { "Edge's own boxes", true, false, false, false },
        }};
        static constexpr std::array<BoxTrigger, 9> triggers
        {{
            { "alert", "alert", false, Gesture::None },
            { "confirm", "confirm", false, Gesture::None },
            { "prompt", "prompt", false, Gesture::None },
            { "beforeunload, page goes to mailto:, no gesture", "leave", true, Gesture::None },
            { "beforeunload, page goes to mailto:, after ExecuteScript", "leave", true, Gesture::Script },
            { "beforeunload, page goes to mailto:, after a click", "leave", true, Gesture::Click },
            { "beforeunload, Reload(), no gesture", nullptr, true, Gesture::None },
            { "beforeunload, Reload(), after ExecuteScript", nullptr, true, Gesture::Script },
            { "beforeunload, Reload(), after a click", nullptr, true, Gesture::Click },
        }};
        keepBrowser();
        for (int round = 0; round < m_lab.plan().boxRounds; ++round)
        {
            for (const BoxMode& mode : modes)
            {
                for (const BoxTrigger& trigger : triggers)
                {
                    if (m_lab.now() > m_lab.plan().boxEnd) { m_lab.note(name(), u"out of time in round %1"_s.arg(round + 1)); return; }
                    one(mode, trigger, round);
                }
            }
        }
        m_lab.note(name(), u"finished"_s);
    }

private:
    QString name() const { return QLatin1StringView(m_state.name); }

    /** A page of another profile keeps the browser process, so that every case starts quickly. */
    void keepBrowser() { m_keeper = m_browser.open(u"app-keeper"_s); }

    /** Chromium shows such boxes one after the other, so one that is left over could hold back those of the next cases. */
    void startAfresh()
    {
        const DWORD id = m_page ? m_page->browser() : 0;
        const Process browser(id);
        m_page.reset();
        m_keeper.reset();
        if (!pump([&] { return browser.ended(); }, 5000))
        {
            for (const DWORD one : treeOf(id))
            {
                const Process process(one, SYNCHRONIZE | PROCESS_TERMINATE);
                if (process.get()) { TerminateProcess(process.get(), 1); }
            }
            browser.ended(3000);
        }
        m_browser.forget();
        keepBrowser();
    }

    struct Seen
    {
        HWND window;
        QString text;
        bool visible;
    };

    /** Top-level windows of this browser process and of this thread. */
    std::vector<Seen> windows() const
    {
        struct Search
        {
            DWORD browser;
            std::vector<Seen> found;
        };
        Search search { m_page ? m_page->browser() : 0, {} };
        EnumWindows([](HWND window, LPARAM data) -> BOOL
        {
            auto& into = *reinterpret_cast<Search*>(data);
            DWORD process = 0;
            const DWORD thread = GetWindowThreadProcessId(window, &process);
            if (process != into.browser && thread != GetCurrentThreadId()) { return TRUE; }
            const QRegularExpression port(u"127\\.0\\.0\\.1:\\d+"_s);
            std::array<wchar_t, 200> title {};
            std::array<wchar_t, 100> kind {};
            GetWindowTextW(window, title.data(), static_cast<int>(title.size()));
            GetClassNameW(window, kind.data(), static_cast<int>(kind.size()));
            RECT area {};
            GetWindowRect(window, &area);
            const bool visible = IsWindowVisible(window) != FALSE;
            into.found.push_back({ window, u"\"%1\" (%2, %3 x %4)"_s.arg(QString::fromWCharArray(title.data()).replace(port, u"the page"_s),
                                                                        QString::fromWCharArray(kind.data()))
                                               .arg(area.right - area.left).arg(area.bottom - area.top), visible });
            return TRUE;
        }, reinterpret_cast<LPARAM>(&search));
        return search.found;
    }

    /** Visible windows that were not there before. */
    std::vector<Seen> boxes() const
    {
        std::vector<Seen> found;
        for (const Seen& now : windows())
        {
            const bool known = std::ranges::any_of(m_before, [&](const Seen& before) { return before.window == now.window && before.visible; });
            if (now.visible && !known) { found.push_back(now); }
        }
        return found;
    }

    void bringToSight()
    {
        ShowWindow(m_window, SW_RESTORE);
        SetForegroundWindow(m_window);
        RECT inside {};
        GetClientRect(m_window, &inside);
        m_page->controller->put_ParentWindow(m_window);
        m_page->controller->put_Bounds(inside);
        m_page->controller->put_IsVisible(TRUE);
    }

    void place()
    {
        if (m_state.shown == Shown::Hidden)
        {
            // As the app keeps its background pages.
            ShowWindow(m_window, SW_HIDE);
            m_page->controller->put_IsVisible(FALSE);
            m_page->controller->put_ParentWindow(m_browser.parking);
            return;
        }
        bringToSight();
        if (m_state.shown == Shown::Visible) { return; }
        rest(200);
        ShowWindow(m_window, SW_MINIMIZE);
        if (m_state.shown == Shown::MinimisedAndHidden) { m_page->controller->put_IsVisible(FALSE); }
    }

    void listen(const BoxMode& mode)
    {
        m_dialogs.clear();
        m_reached = false;
        // The app takes every link to another program away from Edge, so no box of Edge's about those may disturb.
        m_page->events.add<&ICoreWebView2::add_NavigationStarting, &ICoreWebView2::remove_NavigationStarting>(
            m_page->core, m_page->scope, [this](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args)
            {
                if (readText(args, &ICoreWebView2NavigationStartingEventArgs::get_Uri).startsWith("http"_L1)) { return; }
                args->put_Cancel(TRUE);
                m_reached = true;
            });
        m_page->events.add<&ICoreWebView2_18::add_LaunchingExternalUriScheme, &ICoreWebView2_18::remove_LaunchingExternalUriScheme>(
            m_page->core.as<ICoreWebView2_18>(), m_page->scope, [this](ICoreWebView2*, ICoreWebView2LaunchingExternalUriSchemeEventArgs* args)
            {
                args->put_Cancel(TRUE);
                m_reached = true;
            });
        if (!mode.listens) { return; }
        m_page->events.add<&ICoreWebView2::add_ScriptDialogOpening, &ICoreWebView2::remove_ScriptDialogOpening>(
            m_page->core, m_page->scope, [this, mode](ICoreWebView2*, ICoreWebView2ScriptDialogOpeningEventArgs* args)
            {
                static constexpr std::array<const char*, 4> kinds { "alert", "confirm", "prompt", "beforeunload" };
                const auto kind = static_cast<std::size_t>(readValue(args, &ICoreWebView2ScriptDialogOpeningEventArgs::get_Kind,
                                                                     COREWEBVIEW2_SCRIPT_DIALOG_KIND_ALERT));
                m_dialogs.append(QLatin1StringView(kind < kinds.size() ? kinds.at(kind) : "unknown"));
                if (mode.accepts) { args->put_ResultText(L"typed"); }
                if (!mode.later)
                {
                    if (mode.accepts) { args->Accept(); }
                    return;
                }
                if (FAILED(args->GetDeferral(m_deferral.put()))) { m_dialogs.append(u"no deferral"_s); return; }
                m_waiting = ComPtr<ICoreWebView2ScriptDialogOpeningEventArgs>(args);
                m_accept = mode.accepts;
                m_due = m_lab.now() + 1000;
            });
    }

    /** Answers a deferred box when its second is over, or at once. */
    void answerBox(bool atOnce = false)
    {
        if (!m_deferral || (!atOnce && m_lab.now() < m_due)) { return; }
        if (m_accept) { m_waiting->Accept(); }
        m_waiting.reset();
        const auto deferral = std::exchange(m_deferral, {});
        deferral->Complete();
    }

    /**
     * How the page went on, in words; empty when it stood still. A page that wants to leave does so a moment after it was
     * told, so only an answer to a question asked `patience` later counts.
     */
    QString goesOn(bool unload, int patience, int ms)
    {
        const qint64 asked = m_lab.now() + patience;
        const int id = ++m_ping;
        bool sent = false;
        QString how;
        pump([&]
        {
            answerBox();
            if (unload && !sent && m_lab.now() >= asked)
            {
                m_page->tell({ { u"order"_s, u"ping"_s }, { u"id"_s, id } });
                sent = true;
            }
            if (const auto answer = m_page->take(u"answer"_s)) { how = u"goes on, got "_s + answer->value("value"_L1).toString(); }
            else if (m_page->take(u"loaded"_s)) { how = u"was reloaded"_s; }
            else if (const auto pong = m_page->take(u"pong"_s); pong && pong->value("id"_L1).toInt() == id) { how = u"stayed and goes on"_s; }
            return !how.isEmpty();
        }, ms);
        return how;
    }

    /** Whether the page counts as touched by a person afterwards, and by what. */
    QString touch(Gesture gesture)
    {
        const auto active = [this]
        {
            m_page->forget();
            m_page->tell({ { u"order"_s, u"ping"_s }, { u"id"_s, -1 } });
            const auto pong = m_page->hear(u"pong"_s, 1000);
            return pong && pong->value("active"_L1).toBool();
        };
        if (gesture == Gesture::None) { return active() ? u"page counts as touched without any gesture"_s : QString(); }
        if (gesture == Gesture::Script)
        {
            answered<ICoreWebView2ExecuteScriptCompletedHandler>(AnswerMs,
                [&](auto* handler) { return m_page->core->ExecuteScript(L"document.title", handler); }, [](HRESULT, LPCWSTR) {});
            const bool counts = active();
            m_lab.count(u"D"_s, u"page %1, ExecuteScript does not count as a gesture"_s.arg(QLatin1StringView(m_state.words)), !counts);
            return counts ? u"ExecuteScript counted as a gesture"_s : QString();
        }
        if (m_state.shown == Shown::Visible)
        {
            RECT area {};
            GetWindowRect(m_window, &area);
            SetForegroundWindow(m_window);
            SetCursorPos((area.left + area.right) / 2, (area.top + area.bottom) / 2);
            std::array<INPUT, 2> click {};
            for (INPUT& half : click) { half.type = INPUT_MOUSE; }
            click[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
            click[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
            SendInput(static_cast<UINT>(click.size()), click.data(), sizeof(INPUT));
            rest(200);
            if (active()) { return u"touched by a real click"_s; }
        }
        for (const QString& type : { u"mousePressed"_s, u"mouseReleased"_s })
        {
            m_page->devTools(L"Input.dispatchMouseEvent", { { u"type"_s, type }, { u"x"_s, 60 }, { u"y"_s, 60 }, { u"button"_s, u"left"_s },
                                                            { u"clickCount"_s, 1 } }, 1000);
        }
        if (active()) { return u"touched by a DevTools click"_s; }
        m_page->devTools(L"Runtime.evaluate", { { u"expression"_s, u"1"_s }, { u"userGesture"_s, true } }, 1000);
        return active() ? u"touched by a DevTools gesture"_s : u"no gesture worked"_s;
    }

    /** Blink says in the console when it leaves a box out. In the second round only, so that the first runs without DevTools. */
    void readConsole()
    {
        ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> receiver;
        if (FAILED(m_page->core->GetDevToolsProtocolEventReceiver(L"Log.entryAdded", receiver.put()))) { return; }
        m_page->events.add<&ICoreWebView2DevToolsProtocolEventReceiver::add_DevToolsProtocolEventReceived,
                           &ICoreWebView2DevToolsProtocolEventReceiver::remove_DevToolsProtocolEventReceived>(
            receiver, m_page->scope, [this](ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args)
            {
                const QString text = readText(args, &ICoreWebView2DevToolsProtocolEventReceivedEventArgs::get_ParameterObjectAsJson);
                const QString line = QJsonDocument::fromJson(text.toUtf8()).object().value("entry"_L1).toObject().value("text"_L1).toString();
                if (line.contains("beforeunload"_L1) || line.contains("dialog"_L1)) { m_console = line.left(120); }
            });
        m_page->devTools(L"Log.enable", {}, 1000);
    }

    void one(const BoxMode& mode, const BoxTrigger& trigger, int round)
    {
        const QString title = u"%1, page %2, %3"_s.arg(QLatin1StringView(mode.words), QLatin1StringView(m_state.words), QLatin1StringView(trigger.words));
        Case& result = m_lab.at(u"D"_s, title);
        const auto stuck = [&](const QString& why)
        {
            m_lab.note(name(), u"skipped \"%1\": %2"_s.arg(title, why));
            m_lab.change(result, [&](Case& changed) { ++changed.stuck; ++changed.outcomes[why]; });
            m_page.reset();
        };
        m_browser.problems.clear();
        m_console.clear();
        m_page = m_browser.open(u"app-boxes"_s, mode.edgeBoxes);
        if (!m_page) { stuck(m_browser.problems.join(u", "_s)); return; }
        listen(mode);
        place();
        if (!m_page->load(m_lab.address(u"/page"_s))) { stuck(u"the page did not load"_s); return; }
        if (round > 0 && trigger.unload) { readConsole(); }
        const QString touched = trigger.unload ? touch(trigger.gesture) : QString();
        if (trigger.unload)
        {
            m_page->tell({ { u"order"_s, u"arm"_s } });
            if (!m_page->hear(u"armed"_s, AnswerMs)) { stuck(u"the page did not arm itself"_s); return; }
        }

        m_page->forget();
        m_before = windows();
        if (trigger.order) { m_page->tell({ { u"order"_s, QLatin1StringView(trigger.order) } }); }
        else { m_page->core->Reload(); }

        QStringList story;
        QString how = goesOn(trigger.unload, mode.later ? 2000 : 1000, mode.later ? StillMs + 1000 : StillMs);
        const bool stood = how.isEmpty();
        std::vector<Seen> open = boxes();
        const bool picture = mode.edgeBoxes && round == 0 && trigger.order &&
                             (QLatin1StringView(trigger.order) == "alert"_L1 || trigger.gesture == Gesture::Click);
        if (stood)
        {
            story.append(u"stood still"_s);
            story.append(open.empty() ? u"no box on the desktop"_s : u"box "_s + open.front().text);
            if (picture && m_state.shown != Shown::MinimisedAndHidden) { m_lab.takePicture(title + u": standing still"_s); }
            if (m_state.shown != Shown::Visible)
            {
                bringToSight();
                how = goesOn(trigger.unload, 0, 2000);
                open = boxes();
                std::erase_if(open, [this](const Seen& one) { return one.window == m_window; });
                story.append(how.isEmpty() ? u"still so after it was shown"_s : u"after it was shown it "_s + how);
                story.append(open.empty() ? u"no box then"_s : u"box then "_s + open.front().text);
                if (picture) { m_lab.takePicture(title + u": after it was shown"_s); }
            }
            if (how.isEmpty() && !open.empty())
            {
                for (const Seen& box : open) { PostMessageW(box.window, WM_CLOSE, 0, 0); }
                how = goesOn(trigger.unload, 500, 2000);
                story.append(how.isEmpty() ? u"still so after the box was closed"_s : u"after the box was closed it "_s + how);
            }
        }
        else
        {
            story.append(how);
            if (!open.empty())
            {
                story.append(u"box "_s + open.front().text);
                if (picture) { m_lab.takePicture(title + u": the page went on"_s); }
            }
        }
        if (mode.listens) { story.append(m_dialogs.isEmpty() ? u"no event"_s : u"event "_s + m_dialogs.join(u" + "_s)); }
        if (m_reached) { story.append(u"the mailto: link reached the program"_s); }
        if (!touched.isEmpty()) { story.append(touched); }
        if (!m_console.isEmpty()) { story.append(u"console: "_s + m_console); }
        m_lab.count(u"D"_s, title, stood, story.join(u"; "_s));
        answerBox(true);
        if (mode.edgeBoxes && how.isEmpty()) { startAfresh(); }
        m_page.reset();
    }

    Lab& m_lab;
    const BoxState m_state;
    Browser m_browser;
    HWND m_window = nullptr;
    std::unique_ptr<Page> m_keeper;
    std::unique_ptr<Page> m_page;
    std::vector<Seen> m_before;
    QStringList m_dialogs;                                     ///< Events, by kind.
    bool m_reached = false;
    QString m_console;
    int m_ping = 0;
    ComPtr<ICoreWebView2ScriptDialogOpeningEventArgs> m_waiting; ///< A deferred box, with the next three.
    ComPtr<ICoreWebView2Deferral> m_deferral;
    bool m_accept = false;
    qint64 m_due = 0;
};

// ----------------------------------------------------------------------------------------------------------- E: downloads

/** Three downloads of one file, in every combination of who names it and who answers "download multiple files?". */
void measureDownloads(Lab& lab)
{
    constexpr int StartedMs = 6000;
    const QString name = u"downloads"_s;
    Browser browser(lab, name);
    const auto keeper = browser.open(u"app-keeper"_s);
    int number = 0;
    for (const bool allowed : { true, false })
    {
        for (const bool ownName : { false, true })
        {
            for (const QString& file : { u"climbing"_s, u"plain"_s })
            {
                const QString title = u"filename=\"%1\", %2, several downloads %3"_s.arg(
                    file == "climbing"_L1 ? u"../../self-test.txt"_s : u"self-test.txt"_s,
                    ownName ? u"deferred and named by the program"_s : u"with the name Edge proposes"_s,
                    allowed ? u"allowed"_s : u"left to Edge"_s);
                const QString folder = lab.folder(u"downloads-%1"_s.arg(++number));
                QDir().mkpath(folder);
                const auto page = browser.open(u"app-download-%1"_s.arg(number));
                if (!page || !page->load(lab.address(u"/page"_s))) { lab.note(name, u"no page. "_s + browser.problems.join(u", "_s)); continue; }
                if (const auto profile = page->profile()) { profile->put_DefaultDownloadFolderPath(wide(folder)); }

                struct Pending
                {
                    ComPtr<ICoreWebView2DownloadStartingEventArgs> args;
                    ComPtr<ICoreWebView2Deferral> deferral;
                    ComPtr<ICoreWebView2DownloadOperation> operation;
                    QString proposal;
                };
                std::optional<Pending> pending;
                int questions = 0;
                page->events.add<&ICoreWebView2_4::add_DownloadStarting, &ICoreWebView2_4::remove_DownloadStarting>(
                    page->core, page->scope, [&pending, ownName](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args)
                    {
                        Pending now;
                        args->put_Handled(TRUE);
                        now.args = ComPtr<ICoreWebView2DownloadStartingEventArgs>(args);
                        args->get_DownloadOperation(now.operation.put());
                        now.proposal = readText(args, &ICoreWebView2DownloadStartingEventArgs::get_ResultFilePath);
                        if (ownName)
                        {
                            args->put_Cancel(TRUE);
                            args->GetDeferral(now.deferral.put());
                        }
                        pending = std::move(now);
                    });
                page->events.add<&ICoreWebView2::add_PermissionRequested, &ICoreWebView2::remove_PermissionRequested>(
                    page->core, page->scope, [&questions, allowed](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args)
                    {
                        const auto kind = readValue(args, &ICoreWebView2PermissionRequestedEventArgs::get_PermissionKind,
                                                    COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION);
                        if (kind != COREWEBVIEW2_PERMISSION_KIND_MULTIPLE_AUTOMATIC_DOWNLOADS) { return; }
                        ++questions;
                        if (allowed) { args->put_State(COREWEBVIEW2_PERMISSION_STATE_ALLOW); }
                    });

                for (int turn = 1; turn <= 3; ++turn)
                {
                    pending.reset();
                    page->tell({ { u"order"_s, u"download"_s }, { u"name"_s, file } });
                    if (!pump([&] { return pending.has_value(); }, StartedMs))
                    {
                        lab.count(u"E"_s, title, true, u"download %1 did not start (Edge asked about several downloads: %2)"_s.arg(turn).arg(questions));
                        continue;
                    }
                    if (pending->deferral)
                    {
                        rest(100);
                        pending->args->put_ResultFilePath(wide(folder + u"\\own-%1.txt"_s.arg(turn)));
                        pending->args->put_Cancel(FALSE);
                        pending->deferral->Complete();
                    }
                    const auto state = [&] { return readValue(pending->operation.get(), &ICoreWebView2DownloadOperation::get_State, COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS); };
                    pump([&] { return state() != COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS; }, StartedMs);
                    const QString path = readText(pending->operation.get(), &ICoreWebView2DownloadOperation::get_ResultFilePath);
                    const QString end = state() == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED ? u"completed"_s
                                        : state() == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED ? u"interrupted"_s : u"unfinished"_s;
                    lab.count(u"E"_s, title, false, u"download %1: proposed \"%2\", %3 as \"%4\""_s.arg(turn)
                                  .arg(QFileInfo(QDir::fromNativeSeparators(pending->proposal)).fileName(), end,
                                       QFileInfo(QDir::fromNativeSeparators(path)).fileName()));
                }
                lab.note(name, u"%1: in the folder: %2; questions about several downloads: %3"_s.arg(title,
                    QDir(folder).entryList(QDir::Files, QDir::Name).join(u", "_s)).arg(questions));
                page->close(); // Before what its handlers write to goes away.
            }
        }
    }
}

// --------------------------------------------------------------------------------------------- F: what counts as a click

class Touches;

/** One way to ask a page something, or to tell it something. */
struct Approach
{
    const char* words;
    /** False when it did not come about. `tries` is the part of the page that then tries out what it may do. */
    bool (*make)(Touches&, const QString& tries);
    bool early = false; ///< Before the first navigation.
};

/** A page on screen with two frames, one of its own site and one of another. A new page for every round. */
class Touches
{
public:
    explicit Touches(Lab& lab) : m_lab(lab), m_browser(lab, u"touches"_s)
    {
        // On top, so that the click of the control meets it and nothing else.
        m_window = CreateWindowExW(WS_EX_TOPMOST, L"STATIC", L"Lab: what counts as a click", WS_OVERLAPPEDWINDOW, 40, 40, 480, 340, nullptr, nullptr,
                                   GetModuleHandleW(nullptr), nullptr);
    }
    ~Touches()
    {
        m_page.reset();
        m_keeper.reset();
        if (m_window) { DestroyWindow(m_window); }
    }
    Touches(const Touches&) = delete;
    Touches& operator=(const Touches&) = delete;

    void run();

    // ---- For the approaches

    bool script(const wchar_t* text = L"document.title")
    {
        return answered<ICoreWebView2ExecuteScriptCompletedHandler>(AnswerMs, [&](auto* handler) { return m_page->core->ExecuteScript(text, handler); },
                                                                    [](HRESULT, LPCWSTR) {});
    }
    bool frameScript(const QString& frame)
    {
        const auto found = frameNamed(frame);
        return found && answered<ICoreWebView2ExecuteScriptCompletedHandler>(AnswerMs,
            [&](auto* handler) { return found->ExecuteScript(L"document.title", handler); }, [](HRESULT, LPCWSTR) {});
    }
    bool message(const QString& frame = {})
    {
        if (frame.isEmpty()) { return SUCCEEDED(m_page->core->PostWebMessageAsJson(L"{\"order\":\"nothing\"}")); }
        const auto found = frameNamed(frame);
        return found && SUCCEEDED(found->PostWebMessageAsJson(L"{\"order\":\"nothing\"}"));
    }
    bool evaluate(bool asGesture, const QString& session = {})
    {
        QJsonObject question { { u"expression"_s, u"document.title"_s } };
        if (asGesture) { question.insert(u"userGesture"_s, true); }
        return m_page->devTools(L"Runtime.evaluate", question, AnswerMs, session).has_value();
    }
    /** A frame of another site has a process of its own, and DevTools a session of its own for it. */
    bool evaluateElsewhere()
    {
        m_session.clear();
        ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> receiver;
        if (FAILED(m_page->core->GetDevToolsProtocolEventReceiver(L"Target.attachedToTarget", receiver.put()))) { return false; }
        m_page->events.add<&ICoreWebView2DevToolsProtocolEventReceiver::add_DevToolsProtocolEventReceived,
                           &ICoreWebView2DevToolsProtocolEventReceiver::remove_DevToolsProtocolEventReceived>(
            receiver, m_page->scope, [this](ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args)
            {
                const QString text = readText(args, &ICoreWebView2DevToolsProtocolEventReceivedEventArgs::get_ParameterObjectAsJson);
                const QJsonObject found = QJsonDocument::fromJson(text.toUtf8()).object();
                if (found["targetInfo"_L1]["type"_L1].toString() == "iframe"_L1) { m_session = found["sessionId"_L1].toString(); }
            });
        return m_page->devTools(L"Target.setAutoAttach", { { u"autoAttach"_s, true }, { u"waitForDebuggerOnStart"_s, false }, { u"flatten"_s, true } }) &&
               pump([this] { return !m_session.isEmpty(); }, 2000) && evaluate(false, m_session);
    }
    /** As src/engine/common/DevToolsInquiry.h asks a frame that shares the page's process: over the element that holds it. */
    bool callInFrame()
    {
        const auto tree = m_page->devTools(L"Page.getFrameTree", {});
        if (!tree) { return false; }
        for (const QJsonValue& child : tree->value("frameTree"_L1)["childFrames"_L1].toArray())
        {
            const auto owner = m_page->devTools(L"DOM.getFrameOwner", { { u"frameId"_s, child["frame"_L1]["id"_L1] } });
            const auto node = owner ? m_page->devTools(L"DOM.describeNode", { { u"backendNodeId"_s, owner->value("backendNodeId"_L1) } }) : std::nullopt;
            const QJsonValue document = node ? node->value("node"_L1)["contentDocument"_L1]["backendNodeId"_L1] : QJsonValue();
            if (!document.isDouble()) { continue; }
            const auto held = m_page->devTools(L"DOM.resolveNode", { { u"backendNodeId"_s, document } });
            return held && m_page->devTools(L"Runtime.callFunctionOn", { { u"objectId"_s, held->value("object"_L1)["objectId"_L1] },
                                                                         { u"functionDeclaration"_s, u"function() { return document.title; }"_s },
                                                                         { u"returnByValue"_s, true }, { u"userGesture"_s, false } }).has_value();
        }
        return false;
    }
    bool key()
    {
        bool sent = true;
        for (const QString& type : { u"keyDown"_s, u"keyUp"_s })
        {
            sent = m_page->devTools(L"Input.dispatchKeyEvent", { { u"type"_s, type }, { u"key"_s, u"a"_s }, { u"code"_s, u"KeyA"_s }, { u"text"_s, u"a"_s },
                                                                 { u"windowsVirtualKeyCode"_s, 65 } }).has_value() && sent;
        }
        return sent;
    }
    bool everyPage()
    {
        return answered<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(AnswerMs,
            [&](auto* handler) { return m_page->core->AddScriptToExecuteOnDocumentCreated(L"window.fromTheProgram = document.title;", handler); },
            [](HRESULT, LPCWSTR) {});
    }
    /** With the mouse, into the frame that is to try, or beside both. */
    bool click(const QString& tries)
    {
        POINT place { tries == "other"_L1 ? 330 : 110, tries == "same"_L1 || tries == "other"_L1 ? 200 : 80 };
        const double scale = GetDpiForWindow(m_window) / 96.0;
        place = { static_cast<LONG>(place.x * scale), static_cast<LONG>(place.y * scale) };
        ClientToScreen(m_window, &place);
        SetForegroundWindow(m_window);
        SetCursorPos(place.x, place.y);
        std::array<INPUT, 2> press {};
        for (INPUT& half : press) { half.type = INPUT_MOUSE; }
        press[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        press[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        return SendInput(static_cast<UINT>(press.size()), press.data(), sizeof(INPUT)) == press.size();
    }

private:
    struct Opened
    {
        QString from;
        bool byUser;
    };

    ComPtr<ICoreWebView2Frame2> frameNamed(const QString& name) const
    {
        for (const auto& frame : m_frames) { if (readText(frame.get(), &ICoreWebView2Frame::get_Name) == name) { return frame; } }
        return {};
    }

    static QString nameOf(QLatin1StringView role)
    {
        return role == "main"_L1 ? u"the page"_s : role == "same"_L1 ? u"its frame of the same site"_s : u"its frame of another site"_s;
    }

    /** A new page in the window, which has the keyboard. */
    bool open(bool hasBridge)
    {
        m_frames.clear();
        m_opened.clear();
        m_page.reset();
        m_page = m_browser.open(u"app-touches"_s);
        if (!m_page) { return false; }
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(m_page->core->get_Settings(settings.put())) || FAILED(settings->put_IsWebMessageEnabled(hasBridge ? TRUE : FALSE))) { return false; }
        m_page->events.add<&ICoreWebView2_4::add_FrameCreated, &ICoreWebView2_4::remove_FrameCreated>(
            m_page->core, m_page->scope, [this](ICoreWebView2*, ICoreWebView2FrameCreatedEventArgs* args)
            {
                ComPtr<ICoreWebView2Frame> frame;
                if (SUCCEEDED(args->get_Frame(frame.put()))) { m_frames.push_back(frame.as<ICoreWebView2Frame2>()); }
            });
        m_page->events.add<&ICoreWebView2::add_NewWindowRequested, &ICoreWebView2::remove_NewWindowRequested>(
            m_page->core, m_page->scope, [this](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args)
            {
                args->put_Handled(TRUE);
                m_opened.push_back({ QUrlQuery(QUrl(readText(args, &ICoreWebView2NewWindowRequestedEventArgs::get_Uri))).queryItemValue(u"from"_s),
                                     readFlag(args, &ICoreWebView2NewWindowRequestedEventArgs::get_IsUserInitiated) });
            });
        m_page->events.add<&ICoreWebView2::add_PermissionRequested, &ICoreWebView2::remove_PermissionRequested>(
            m_page->core, m_page->scope, [this](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args)
            {
                // Edge's own question would stand in the way of all that follows.
                const auto kind = readValue(args, &ICoreWebView2PermissionRequestedEventArgs::get_PermissionKind,
                                            COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION);
                m_lab.note(u"touches"_s, u"a page asked for permission %1 and was refused"_s.arg(static_cast<int>(kind)));
                args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
            });
        ShowWindow(m_window, SW_RESTORE);
        SetForegroundWindow(m_window);
        RECT inside {};
        GetClientRect(m_window, &inside);
        m_page->controller->put_ParentWindow(m_window);
        m_page->controller->put_Bounds(inside);
        m_page->controller->put_IsVisible(TRUE);
        return true;
    }

    /** What the three parts of the page say about themselves, by role. Nothing when one of them is silent. */
    std::optional<QMap<QString, QJsonObject>> hear(const QString& kind, int ms)
    {
        QMap<QString, QJsonObject> said;
        const bool all = pump([&]
        {
            for (const QString& role : { u"main"_s, u"same"_s, u"other"_s })
            {
                if (said.contains(role)) { continue; }
                if (const auto one = m_lab.board.take(m_id, kind, role)) { said.insert(role, *one); }
            }
            return said.size() == 3;
        }, ms);
        return all ? std::optional(said) : std::nullopt;
    }

    /** Goes to the page and lets it do its part. Nothing when it did not get that far; then `problem` says why. */
    std::optional<QMap<QString, QJsonObject>> visit(const Approach& approach, const QString& tries, bool hasBridge, QString* problem)
    {
        m_browser.problems.clear();
        m_id = u"touch-%1"_s.arg(++m_number);
        if (!open(hasBridge)) { *problem = m_browser.problems.join(u", "_s); return std::nullopt; }
        if (approach.early && !approach.make(*this, tries)) { *problem = u"Edge refused the call"_s; return std::nullopt; }
        m_page->core->Navigate(wide(m_lab.address(u"/touch?role=main&id=%1&tries=%2"_s.arg(m_id, tries))));
        const auto ready = hear(u"ready"_s, LoadMs);
        if (!ready) { *problem = u"the page did not load"_s; return std::nullopt; }
        if (!approach.early && std::ranges::any_of(*ready, [](const QJsonObject& one) { return one["been"_L1].toBool(); }))
        {
            *problem = u"it counted as clicked before anything happened"_s;
            return std::nullopt;
        }
        m_page->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        rest(50);
        if (!approach.early && !approach.make(*this, tries)) { *problem = u"Edge refused the call"_s; return std::nullopt; }
        rest(150);
        m_lab.board.release(m_id);
        auto done = hear(u"done"_s, AnswerMs);
        if (!done) { *problem = u"the page did not get to its end"_s; }
        return done;
    }

    void one(const Approach& approach, const QString& tries)
    {
        const auto title = [&approach](QLatin1StringView role) { return u"after %1, %2 counts as clicked"_s.arg(QLatin1StringView(approach.words), nameOf(role)); };
        QString problem;
        const auto done = visit(approach, tries, true, &problem);
        for (const auto role : { "main"_L1, "same"_L1, "other"_L1 })
        {
            Case& result = m_lab.at(u"F"_s, title(role));
            if (!done) { m_lab.change(result, [&](Case& changed) { ++changed.stuck; ++changed.outcomes[problem]; }); continue; }
            const QJsonObject said = done->value(role);
            QStringList story;
            if (role == tries)
            {
                const auto opened = std::ranges::find_if(m_opened, [role](const Opened& window) { return window.from == role; });
                story.append(opened == m_opened.end() ? u"no window came (%1)"_s.arg(said["window"_L1].toString())
                                                      : u"a window came, IsUserInitiated %1"_s.arg(opened->byUser ? u"TRUE"_s : u"FALSE"_s));
                story.append(u"clipboard "_s + said["clipboard"_L1].toString());
                story.append(said["focus"_L1].toBool() ? u"it had the keyboard"_s : u"it had not got the keyboard"_s);
            }
            if (role == "main"_L1 && tries == "full"_L1) { story.append(u"full screen "_s + said["full"_L1].toString()); }
            const bool been = said["been"_L1].toBool();
            const QString state = !been ? u"not clicked: "_s : said["active"_L1].toBool() ? u"clicked just now: "_s : u"clicked some time ago: "_s;
            m_lab.count(u"F"_s, title(role), been, story.isEmpty() ? QString() : state + story.join(u"; "_s));
        }
    }

    /** What a page can see of the program. */
    void signs(const Approach& approach, bool hasBridge)
    {
        const QString words = u"web messages %1, after %2"_s.arg(hasBridge ? u"on"_s : u"off"_s, QLatin1StringView(approach.words));
        QString problem;
        const auto done = visit(approach, u"signs"_s, hasBridge, &problem);
        for (const auto role : { "main"_L1, "same"_L1, "other"_L1 })
        {
            const QString title = u"%1: %2 sees window.chrome.webview"_s.arg(words, nameOf(role));
            if (!done) { m_lab.change(m_lab.at(u"F"_s, title), [&](Case& changed) { ++changed.stuck; ++changed.outcomes[problem]; }); continue; }
            const QJsonObject said = done->value(role)["signs"_L1].toObject();
            QStringList story { u"window.chrome has \"%1\""_s.arg(said["chromeHas"_L1].toString()) };
            if (const QString has = said["bridgeHas"_L1].toString(); !has.isEmpty()) { story.append(u"window.chrome.webview has \"%1\""_s.arg(has)); }
            story.append(u"navigator.webdriver "_s + said["driver"_L1].toString());
            story.append(said["consoleRead"_L1].toBool() ? u"somebody reads its console"_s : u"nobody reads its console"_s);
            story.append(u"names itself \"%1\" (%2)"_s.arg(said["agent"_L1].toString(), said["brands"_L1].toString()));
            // Whatever else there is or is not, compared with the page that nobody touched.
            const QStringList names = said["globals"_L1].toString().split(u' ');
            const QSet<QString> globals(names.cbegin(), names.cend());
            QSet<QString>& usual = m_globals[role];
            if (usual.isEmpty()) { usual = globals; }
            const auto listed = [](const QSet<QString>& set) { QStringList list(set.cbegin(), set.cend()); list.sort(); return list.join(u", "_s); };
            if (const QSet<QString> more = globals - usual; !more.isEmpty()) { story.append(u"also in window: "_s + listed(more)); }
            if (const QSet<QString> less = usual - globals; !less.isEmpty()) { story.append(u"not in window: "_s + listed(less)); }
            m_lab.count(u"F"_s, title, said["bridge"_L1].toString() != "undefined"_L1, story.join(u"; "_s));
        }
    }

    Lab& m_lab;
    Browser m_browser;
    HWND m_window = nullptr;
    std::unique_ptr<Page> m_keeper;
    std::vector<ComPtr<ICoreWebView2Frame2>> m_frames; ///< Of the page that is open.
    std::vector<Opened> m_opened;
    QString m_session;
    QString m_id;
    int m_number = 0;
    QHash<QString, QSet<QString>> m_globals;
    std::unique_ptr<Page> m_page;
};

void Touches::run()
{
    static constexpr std::array<Approach, 14> approaches
    {{
        { "nothing at all (control)", [](Touches&, const QString&) { return true; } },
        { "a real click (control)", [](Touches& one, const QString& tries) { return one.click(tries); } },
        { "ExecuteScript in the page", [](Touches& one, const QString&) { return one.script(); } },
        { "ExecuteScript in the frame of the same site", [](Touches& one, const QString&) { return one.frameScript(u"same"_s); } },
        { "ExecuteScript in the frame of another site", [](Touches& one, const QString&) { return one.frameScript(u"other"_s); } },
        { "DevTools Runtime.evaluate", [](Touches& one, const QString&) { return one.evaluate(false); } },
        { "DevTools Runtime.evaluate with userGesture", [](Touches& one, const QString&) { return one.evaluate(true); } },
        { "DevTools Runtime.evaluate in the frame of another site", [](Touches& one, const QString&) { return one.evaluateElsewhere(); } },
        { "DevTools Runtime.callFunctionOn in the frame of the same site", [](Touches& one, const QString&) { return one.callInFrame(); } },
        { "DevTools Input.dispatchKeyEvent", [](Touches& one, const QString&) { return one.key(); } },
        { "PostWebMessageAsJson to the page", [](Touches& one, const QString&) { return one.message(); } },
        { "PostWebMessageAsJson to the frame of the same site", [](Touches& one, const QString&) { return one.message(u"same"_s); } },
        { "PostWebMessageAsJson to the frame of another site", [](Touches& one, const QString&) { return one.message(u"other"_s); } },
        { "AddScriptToExecuteOnDocumentCreated", [](Touches& one, const QString&) { return one.everyPage(); }, true },
    }};
    static constexpr std::array<Approach, 7> tellTales
    {{
        { "nothing at all", [](Touches&, const QString&) { return true; } },
        { "ExecuteScript", [](Touches& one, const QString&) { return one.script(); } },
        { "DevTools Runtime.evaluate", [](Touches& one, const QString&) { return one.evaluate(false); } },
        { "DevTools Runtime.evaluate in the frame of another site", [](Touches& one, const QString&) { return one.evaluateElsewhere(); } },
        { "DevTools Runtime.callFunctionOn in the frame of the same site", [](Touches& one, const QString&) { return one.callInFrame(); } },
        { "DevTools Runtime.enable", [](Touches& one, const QString&) { return one.m_page->devTools(L"Runtime.enable", {}).has_value(); } },
        { "DevTools Network.getAllCookies", [](Touches& one, const QString&) { return cookiesOf(*one.m_page).has_value(); } },
    }};
    // The keyboard and the foreground belong to one of them at a time.
    while (m_lab.boxesLeft > 0 && m_lab.now() < m_lab.plan().boxEnd) { rest(100); }
    const qint64 end = m_lab.plan().boxEnd + (m_lab.asks('D') ? OthersMs : 0);
    // Another page keeps the browser process, so that every round starts quickly.
    m_keeper = m_browser.open(u"app-keeper"_s);
    for (int round = 0; round < m_lab.plan().touchRounds; ++round)
    {
        for (const Approach& approach : approaches)
        {
            for (const QString& tries : { u"main"_s, u"same"_s, u"other"_s, u"full"_s })
            {
                if (m_lab.now() > end) { m_lab.note(u"touches"_s, u"out of time in round %1"_s.arg(round + 1)); return; }
                one(approach, tries);
            }
        }
        if (round > 1) { continue; }
        for (const Approach& approach : tellTales) { signs(approach, false); }
        signs(tellTales.front(), true);
    }
    m_lab.note(u"touches"_s, u"finished"_s);
}

// ------------------------------------------------------------------------------------- J: held by a frame that hangs

void measureHeld(Lab& lab)
{
    constexpr int HeldMs = 5000;   // The app replaces a page after 2 s.
    constexpr int BusyMs = 10000;  // Not for ever, or it would hang on in the process that the next round's frame gets.
    const QString name = u"held"_s;
    const QString elsewhere = lab.address(u"/held?role=next"_s);
    Browser browser(lab, name);
    // On the screen, as the page that somebody sends home, but behind the windows that wait for a click.
    SetWindowPos(browser.parking, HWND_BOTTOM, 20, 20, 480, 340, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const std::unique_ptr<Page> keeper = browser.open(u"app-keeper"_s);
    const auto open = [&](bool hangs) -> std::unique_ptr<Page>
    {
        const QString frame = lab.address(u"/held?role=frame&busy=%1"_s.arg(hangs ? BusyMs : 0), u"localhost"_s);
        auto page = browser.open(u"app-held"_s);
        if (!page) { return page; }
        page->controller->put_IsVisible(TRUE);
        page->load(lab.address(u"/held?role=main&frame="_s + QString::fromLatin1(QUrl::toPercentEncoding(frame))));
        return page;
    };
    // As src/engine/common/DevToolsInquiry.h asks a page what it holds.
    const auto ask = [](Page& page)
    {
        const auto attach = [&page](bool on)
        {
            return page.devTools(L"Target.setAutoAttach", { { u"autoAttach"_s, on }, { u"waitForDebuggerOnStart"_s, false }, { u"flatten"_s, true } }).has_value();
        };
        return attach(true) && page.devTools(L"Runtime.evaluate", { { u"expression"_s, u"document.title"_s } }).has_value() && attach(false);
    };
    const auto one = [&](bool hangs, bool asked, bool byProgram)
    {
        const QString words = u"%1 sends the page elsewhere, %2, its frame of another site %3"_s.arg(byProgram ? u"the program"_s : u"the page itself"_s,
            asked ? u"after a question over DevTools"_s : u"nothing asked over DevTools"_s, hangs ? u"hangs"_s : u"lets it go (control)"_s);
        const auto page = open(hangs);
        if (!page || !page->hear(u"armed"_s, LoadMs) || (asked && !ask(*page)))
        {
            lab.change(lab.at(u"J"_s, words), [](Case& changed) { ++changed.stuck; });
            return;
        }
        QElapsedTimer clock;
        clock.start();
        if (byProgram) { page->core->Navigate(wide(elsewhere)); }
        else { page->tell({ { u"to"_s, elsewhere } }); }
        const bool gone = page->hear(u"loaded"_s, HeldMs).has_value();
        lab.time(u"J"_s, words + u", until it is there"_s, gone ? static_cast<int>(clock.elapsed()) : -1);
        lab.count(u"J"_s, words, !gone);
        if (gone || !byProgram) { return; }
        // What the app does then. Pages of one profile share the process of a site, so the new frame may wait for the old one.
        clock.start();
        const auto fresh = open(false);
        const bool there = fresh && fresh->hear(u"armed"_s, HeldMs).has_value();
        lab.time(u"J"_s, u"a new page beside the one that is held, until its frame is there"_s, there ? static_cast<int>(clock.elapsed()) : -1);
    };
    for (int round = 0; round < lab.plan().heldRounds; ++round)
    {
        for (const bool hangs : { false, true })
        {
            for (const bool asked : { false, true })
            {
                for (const bool byProgram : { true, false })
                {
                    if (lab.now() > lab.plan().sharedEnd) { lab.note(name, u"out of time in round %1"_s.arg(round + 1)); return; }
                    one(hangs, asked, byProgram);
                }
            }
        }
    }
    lab.note(name, u"finished"_s);
}

// ------------------------------------------------------------------------- L: session cookies while the pages of a profile change

/** What becomes of the session cookies when the page, its window and the next page come and go in this order. */
class Changes
{
public:
    enum class Window { None, ByPage, ByUs };
    /** What happens, in this order. */
    enum class Act { Ask, AskAndCloseOpener, AskAndCloseWindow, CloseOpener, CloseWindow, Rest };

    struct Course
    {
        const char* words;
        Window window;
        bool hangs;
        std::vector<Act> acts;
        bool isQuiet = false;                               ///< Nobody looks before the end.
        int times = 1;                                      ///< In each turn.
    };

    Changes(Lab& lab, int number) : m_lab(lab), m_name(u"change-%1"_s.arg(number + 1)), m_first(number * 4), m_browser(lab, m_name) {}

    static constexpr auto Nothing = "control: nothing is closed, and the page is asked again";
    static constexpr auto Everything = "control: everything is closed, then a new page";
    static constexpr auto AsSeen = "as the app did it: hanging page closed while the new one is made, then its window";
    static constexpr auto AsSeenQuiet = "as the app did it, nobody looks before the end";
    static constexpr auto NotHanging = "as the app did it, but nothing hangs";
    static constexpr auto OurWindow = "as the app did it, but the window is a page that we made by ourselves";
    static constexpr auto NoWindow = "without a window: hanging page closed when the new one is there";
    static constexpr auto AppNow = "the app now: hanging page and its window closed when the new page is there";
    static constexpr auto WindowFirst = "the same, the window first";
    static constexpr auto WindowWhile = "the window closed while the new page is made, then the hanging page";
    static constexpr auto OpenerOnly = "the hanging page closed, its window stays, no new page";
    static constexpr auto OpenerOnlyCalm = "the page closed, its window stays, nothing hangs, no new page";
    static constexpr auto OpenerOnlyOurs = "the page closed, a page that we made by ourselves stays, no new page";
    static constexpr auto WindowOnly = "the window closed, its page stays, nothing hangs, no new page";
    static constexpr auto WindowOnlyHanging = "the window closed, its hanging page stays, no new page";
    static constexpr auto LaterAsked = "the hanging page closed, 300 ms, then a new page, then the window closed";

    static const std::vector<Course>& courses()
    {
        using enum Act;
        static const std::vector<Course> all
        {
            { AsSeen, Window::ByPage, true, { AskAndCloseOpener, CloseWindow }, false, 2 },
            { Nothing, Window::ByPage, false, {} },
            { AppNow, Window::ByPage, true, { Ask, CloseOpener, CloseWindow }, false, 2 },
            { OpenerOnly, Window::ByPage, true, { CloseOpener } },
            { AsSeenQuiet, Window::ByPage, true, { AskAndCloseOpener, CloseWindow }, true, 2 },
            { NoWindow, Window::None, true, { Ask, CloseOpener } },
            { WindowOnly, Window::ByPage, false, { CloseWindow } },
            { NotHanging, Window::ByPage, false, { AskAndCloseOpener, CloseWindow } },
            { Everything, Window::ByPage, false, { CloseOpener, CloseWindow, Ask } },
            { OpenerOnlyCalm, Window::ByPage, false, { CloseOpener } },
            { OurWindow, Window::ByUs, true, { AskAndCloseOpener, CloseWindow } },
            { WindowFirst, Window::ByPage, true, { Ask, CloseWindow, CloseOpener } },
            { OpenerOnlyOurs, Window::ByUs, false, { CloseOpener } },
            { WindowWhile, Window::ByPage, true, { AskAndCloseWindow, CloseOpener } },
            { WindowOnlyHanging, Window::ByPage, true, { CloseWindow } },
            { LaterAsked, Window::ByPage, true, { CloseOpener, Rest, Ask, CloseWindow } },
        };
        return all;
    }

    void run()
    {
        // As in the app, another profile keeps the browser process.
        const std::unique_ptr<Page> keeper = m_browser.open(u"app-keeper"_s);
        const std::vector<Course>& all = courses();
        for (int turn = 0; turn < m_lab.plan().changeRounds; ++turn)
        {
            for (std::size_t step = 0; step < all.size(); ++step)
            {
                const Course& course = all.at((step + static_cast<std::size_t>(m_first)) % all.size());
                for (int time = 0; time < course.times; ++time)
                {
                    if (m_lab.now() > m_lab.plan().changeEnd) { m_lab.note(m_name, u"out of time in turn %1"_s.arg(turn + 1)); return; }
                    if (m_lab.hopeless(m_lab.at(u"L"_s, QLatin1StringView(course.words)))) { continue; }
                    m_browser.problems.clear();
                    if (one(course)) { continue; }
                    const QString why = m_browser.problems.join(u", "_s);
                    m_lab.note(m_name, u"stuck in \"%1\": %2"_s.arg(QLatin1StringView(course.words), why));
                    m_lab.change(m_lab.at(u"L"_s, QLatin1StringView(course.words)), [&](Case& changed) { ++changed.stuck; ++changed.outcomes[why]; });
                    m_opener.reset();
                    m_window.reset();
                    m_next.reset();
                    m_browser.forget();
                }
            }
        }
        m_lab.note(m_name, u"finished"_s);
    }

    static void explain(Lab& lab);

private:
    /** What a page's profile has at a moment. */
    struct Seen
    {
        QSet<QString> session;                              ///< Those of this round, without ours.
        bool hasLasting = false;
        bool hasOurs = false;
    };

    static constexpr auto OurAddress = "https://here.comms-hub.invalid/"_L1; ///< As in src/engine/common/SessionCookies.cpp.

    bool failed(const QString& why)
    {
        m_browser.problems.append(why);
        return false;
    }

    std::optional<Seen> look(Page& page)
    {
        const auto cookies = cookiesOf(page);
        if (!cookies) { return std::nullopt; }
        Seen seen;
        for (const QJsonValue& cookie : *cookies)
        {
            const QString name = cookie["name"_L1].toString();
            if (cookie["domain"_L1].toString() == QUrl(OurAddress).host()) { seen.hasOurs = true; }
            else if (cookie["value"_L1].toString() != m_round) { continue; }
            else if (cookie["session"_L1].toBool()) { seen.session.insert(name); }
            else if (name == "lasting"_L1) { seen.hasLasting = true; }
        }
        return seen;
    }
    /** What a look costs is only known on Windows, also of a page that hangs. */
    std::optional<Seen> timedLook(Page& page, const QString& which)
    {
        QElapsedTimer clock;
        clock.start();
        const auto seen = look(page);
        m_lab.time(u"L"_s, u"reading the cookies through "_s + which, seen ? static_cast<int>(clock.elapsed()) : -1);
        return seen;
    }

    /** The question that the app asks most: it must show our cookie and none of the others. */
    void askForOurs(Page& page)
    {
        QElapsedTimer clock;
        clock.start();
        const auto answer = page.devTools(L"Network.getCookies", { { u"urls"_s, QJsonArray { QString(OurAddress) } } });
        const QJsonArray found = answer ? answer->value("cookies"_L1).toArray() : QJsonArray();
        m_lab.time(u"L"_s, u"asking a page that hangs for our cookie alone"_s, answer ? static_cast<int>(clock.elapsed()) : -1);
        m_lab.count(u"L"_s, u"asked for our cookie alone, Edge shows just that one"_s, found.size() == 1 && found.first()["name"_L1] == "here"_L1);
    }

    /** Through one page, or whichever is there. The first moment at which something is missing is the one that counts. */
    void watch(const QString& moment, const Course& course)
    {
        if (course.isQuiet || m_lost) { return; }
        Page* const page = m_next ? m_next.get() : m_window ? m_window.get() : m_opener.get();
        if (page) { compare(*page, moment + (m_next ? u", through the new page"_s : m_window ? u", through the window"_s : u", through the page"_s)); }
    }
    void compare(Page& page, const QString& moment)
    {
        const auto seen = look(page);
        if (!seen) { m_browser.problems.append(moment + u": no answer"_s); return; }
        m_last = *seen;
        const QSet<QString> gone = QSet<QString>(m_before.session).subtract(seen->session);
        if (!gone.isEmpty() && !m_lost)
        {
            m_lost = moment;
            m_gone = gone;
        }
        // Any moment will do for this one: the two have to go together.
        if (seen->hasOurs == !gone.isEmpty()) { m_isOursWrong = true; }
    }

    /** As the page asked for it: its window.open() goes on with a page of ours in the same profile. */
    bool openWindow(const Course& course)
    {
        const QString address = m_lab.address(u"/change?role=window"_s);
        if (course.window == Window::ByUs)
        {
            m_window = m_browser.open(m_profile);
            return m_window && m_window->load(address) ? true : failed(u"the window did not load"_s);
        }
        m_asked.reset();
        m_opener->events.add<&ICoreWebView2::add_NewWindowRequested, &ICoreWebView2::remove_NewWindowRequested>(m_opener->core, m_opener->scope,
            [this](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args)
            {
                args->put_Handled(TRUE);
                if (!m_asked && SUCCEEDED(args->GetDeferral(m_deferral.put()))) { m_asked = ComPtr<ICoreWebView2NewWindowRequestedEventArgs>(args); }
            });
        m_opener->tell({ { u"order"_s, u"window"_s }, { u"address"_s, address } });
        if (!pump([this] { return static_cast<bool>(m_asked); }, AnswerMs)) { return failed(u"the page opened no window"_s); }
        m_window = m_browser.open(m_profile);
        const HRESULT given = m_window ? m_asked->put_NewWindow(m_window->core.get()) : E_FAIL;
        m_deferral->Complete();
        m_asked.reset();
        m_deferral.reset();
        if (FAILED(given)) { return failed(u"Edge did not take our page for the window: "_s + code(given)); }
        return m_window->hear(u"loaded"_s, LoadMs) ? true : failed(u"the window did not load"_s);
    }

    void closeOpener()
    {
        QElapsedTimer clock;
        clock.start();
        m_opener.reset();
        m_lab.time(u"L"_s, m_isHanging ? u"closing a page that hangs"_s : u"closing a page"_s, static_cast<int>(clock.elapsed()));
    }

    /** `meanwhile` comes 8 ms after the question, as in the app. */
    bool askForNext(const std::function<void()>& meanwhile)
    {
        m_next = m_browser.open(m_profile, true, [&] { if (meanwhile) { rest(8); meanwhile(); } });
        return m_next ? true : failed(u"no new page"_s);
    }

    bool act(Act what, const Course& course)
    {
        switch (what)
        {
        case Act::Ask:
            if (!askForNext({})) { return false; }
            watch(u"the new page was there"_s, course);
            return true;
        case Act::AskAndCloseOpener:
            if (!askForNext([&] { closeOpener(); watch(u"the page had closed"_s, course); })) { return false; }
            watch(u"the new page was there"_s, course);
            return true;
        case Act::AskAndCloseWindow:
            if (!askForNext([&] { m_window.reset(); watch(u"the window had closed"_s, course); })) { return false; }
            watch(u"the new page was there"_s, course);
            return true;
        case Act::CloseOpener:
            closeOpener();
            watch(u"the page had closed"_s, course);
            return true;
        case Act::CloseWindow:
            m_window.reset();
            watch(u"the window had closed"_s, course);
            return true;
        case Act::Rest:
            rest(300);
            watch(u"300 ms more"_s, course);
            return true;
        }
        return true;
    }

    bool one(const Course& course)
    {
        const QString words = QLatin1StringView(course.words);
        // Each of these profiles has been closed for a while when its turn comes again.
        m_profile = u"app-%1-%2"_s.arg(m_name).arg(m_rounds % 6);
        m_round = u"%1-%2"_s.arg(m_name).arg(++m_rounds);
        m_before = m_last = Seen();
        m_lost.reset();
        m_gone.clear();
        m_isOursWrong = false;
        m_isHanging = false;

        m_opener = m_browser.open(m_profile);
        if (!m_opener || !m_opener->load(m_lab.address(u"/change?round="_s + m_round))) { return failed(u"the first page did not load"_s); }
        const QJsonObject ours { { u"name"_s, u"here"_s }, { u"value"_s, u"1"_s }, { u"url"_s, QString(OurAddress) }, { u"path"_s, u"/"_s },
                                 { u"secure"_s, true }, { u"httpOnly"_s, true } };
        const bool isOursSet = m_opener->devTools(L"Network.setCookies", { { u"cookies"_s, QJsonArray { ours } } }).has_value();
        if (course.window != Window::None && !openWindow(course)) { return false; }
        const auto before = look(*m_opener);
        if (!before || before->session.size() != 4) { return failed(u"%1 session cookies in place of 4"_s.arg(before ? before->session.size() : -1)); }
        m_before = *before;
        m_lab.count(u"L"_s, u"our cookie was set and is seen"_s, isOursSet && before->hasOurs);
        const DWORD browser = m_opener->browser();
        const DWORD drawnBy = m_browser.rendererOf(*m_opener);
        if (course.window != Window::None)
        {
            const DWORD windowBy = m_browser.rendererOf(*m_window);
            const QString whose = course.window == Window::ByPage ? u"the window that it opened"_s : u"one that we made by ourselves"_s;
            m_lab.count(u"L"_s, u"a page and %1 are drawn by one process"_s.arg(whose), drawnBy != 0 && drawnBy == windowBy);
        }
        if (course.hangs)
        {
            m_opener->tell({ { u"order"_s, u"hang"_s } });
            if (!m_opener->hear(u"hanging"_s, AnswerMs)) { return failed(u"the page did not hang"_s); }
            m_isHanging = true;
            rest(100);
            if (!course.isQuiet)
            {
                m_lab.count(u"L"_s, u"a page that hangs answers no script for 200 ms"_s,
                            !m_opener->devTools(L"Runtime.evaluate", { { u"expression"_s, u"1"_s } }, 200).has_value());
                if (!timedLook(*m_opener, u"a page that hangs"_s)) { m_browser.problems.append(u"the page that hangs has no cookies to tell of"_s); }
                askForOurs(*m_opener);
            }
        }
        else if (!course.isQuiet) { timedLook(*m_opener, u"a page"_s); }
        const Process renderer(drawnBy);

        for (const Act what : course.acts) { if (!act(what, course)) { return false; } }

        Page* const last = m_next ? m_next.get() : m_window ? m_window.get() : m_opener.get();
        const QString who = m_next ? u"the new page"_s : m_window ? u"the window"_s : u"the page"_s;
        // What the server gets is what counts for a sign-in. A window that shares the process of a page that hangs does not load.
        const bool loads = m_next || (!m_isHanging && last);
        QString local;
        if (loads)
        {
            const auto loaded = last->load(m_lab.address(u"/change"_s), AnswerMs);
            if (!loaded) { m_browser.problems.append(who + u" did not load"_s); }
            else
            {
                local = loaded->value("local"_L1).toString();
                const QStringList sent = loaded->value("sent"_L1).toString().split(u"; "_s);
                const bool isComplete = std::ranges::all_of(m_before.session, [&](const QString& name) { return sent.contains(name + u'=' + m_round); });
                if (!isComplete && !m_lost) { m_lost = u"it was all over, in the first request of "_s + who; }
            }
        }
        // Edge may take its time to drop them.
        for (const int ms : { 0, 30, 100, 300, 600 })
        {
            rest(ms);
            const bool wasLost = m_lost.has_value();
            compare(*last, u"it was all over, "_s + who + u" had %1"_s.arg(ms == 0 ? u"loaded"_s : u"waited"_s));
            if (!wasLost && m_lost) { m_lab.time(u"L"_s, u"from the end of a round's steps until something is missing"_s, ms); }
        }
        if (course.hangs && !m_opener) { m_lab.time(u"L"_s, u"the process of the page that hung is gone 1 s later (0: yes)"_s, renderer.ended() ? 0 : -1); }

        const bool isLost = m_lost.has_value();
        QStringList outcomes;
        if (isLost)
        {
            outcomes.append(u"first missed when "_s + *m_lost);
            outcomes.append(m_last.session.isEmpty() ? u"all four gone"_s : u"some of the four gone"_s);
            outcomes.append(m_last.hasLasting ? u"the lasting one still there"_s : u"the lasting one gone as well"_s);
            if (last->browser() != browser) { outcomes.append(u"in another browser process"_s); }
        }
        m_lab.change(m_lab.at(u"L"_s, words), [&](Case& changed)
        {
            ++changed.rounds;
            if (isLost)
            {
                ++changed.count;
                ++changed.outcomes[outcomes.join(u", "_s)];
            }
            for (const QString& problem : std::as_const(m_browser.problems)) { ++changed.outcomes[problem]; }
        });
        m_lab.count(u"L"_s, u"our cookie went and stayed together with the others"_s, !m_isOursWrong);
        if (isLost && m_lab.mayTell(m_lab.at(u"L"_s, words)))
        {
            QStringList gone = m_gone.values();
            gone.sort();
            const QString names = gone.isEmpty() ? u"not in the list of cookies, only in the request"_s : gone.join(u' ');
            const QString stored = !loads ? u"not asked"_s : local.isEmpty() ? u"empty"_s : local == m_round ? u"as it was"_s : u"of an earlier round"_s;
            m_lab.print(u"LOSS L %1 | %2 | gone: %3 | our cookie %4 | localStorage %5 | drawn by process %6 | browser %7, now %8"_s
                            .arg(words, outcomes.join(u", "_s), names, m_last.hasOurs ? u"there"_s : u"gone"_s, stored)
                            .arg(drawnBy).arg(browser).arg(last->browser()));
        }
        m_opener.reset();
        m_window.reset();
        m_next.reset();
        return true;
    }

    Lab& m_lab;
    const QString m_name;
    const int m_first;
    Browser m_browser;
    QString m_profile;
    QString m_round;
    int m_rounds = 0;
    Seen m_before;
    Seen m_last;
    std::optional<QString> m_lost;                          ///< When it was first missed.
    QSet<QString> m_gone;
    bool m_isOursWrong = false;
    bool m_isHanging = false;
    ComPtr<ICoreWebView2NewWindowRequestedEventArgs> m_asked; ///< By the page, for a window.
    ComPtr<ICoreWebView2Deferral> m_deferral;
    std::unique_ptr<Page> m_opener;                         ///< After the browser, so they go before it.
    std::unique_ptr<Page> m_window;
    std::unique_ptr<Page> m_next;
};

/** Puts the cases side by side. The conclusions are only as good as the controls. */
void Changes::explain(Lab& lab)
{
    const auto share = [&lab](const char* words)
    {
        int rounds = 0;
        int count = 0;
        lab.change(lab.at(u"L"_s, QLatin1StringView(words)), [&](const Case& known) { rounds = known.rounds; count = known.count; });
        return std::pair(count, rounds);
    };
    const auto text = [&share](const char* words)
    {
        const auto [count, rounds] = share(words);
        return u"%1 of %2"_s.arg(count).arg(rounds);
    };
    const auto loses = [&share](const char* words) { return share(words).first > 0; };
    const auto say = [&lab](const QString& line) { lab.print(u"L SAYS: "_s + line); };

    lab.print(u"\n== L, put side by side"_s);
    const auto [kept, keptOf] = share(Nothing);
    const auto [all, allOf] = share(Everything);
    const bool isSound = keptOf > 0 && allOf > 0 && kept == 0 && all == allOf;
    say(isSound ? u"the controls are as they should be: nothing closed loses nothing, everything closed loses them every time."_s
                : u"THE CONTROLS ARE WRONG (nothing closed: %1, everything closed: %2). Nothing below proves anything."_s.arg(text(Nothing), text(Everything)));
    const bool isSeen = loses(AsSeen) || loses(AsSeenQuiet);
    say(u"what the app did lost them in %1, and in %2 with nobody looking. %3"_s.arg(text(AsSeen), text(AsSeenQuiet),
        isSeen ? u"So it is Edge, and not the self-test."_s : u"IT WAS NOT SEEN HERE, so the cases below only show what is harmless."_s));
    say(u"the page closed while its window stays, no new page: %1 hanging, %2 not hanging. %3"_s.arg(text(OpenerOnly), text(OpenerOnlyCalm),
        loses(OpenerOnly) || loses(OpenerOnlyCalm) ? u"So a window does not keep the session for the page that opened it, new page or not."_s
                                                   : u"So the window keeps the session, and the close of the page alone is not it."_s));
    say(u"the same with a page that we made by ourselves in place of the window: %1. %2"_s.arg(text(OpenerOnlyOurs),
        loses(OpenerOnlyOurs) ? u"So any page beside others takes the session with it."_s
                              : u"If the line before says that they are lost, it is because the page opened the window."_s));
    say(u"the window closed while its page stays: %1 not hanging, %2 hanging. %3"_s.arg(text(WindowOnly), text(WindowOnlyHanging),
        loses(WindowOnly) || loses(WindowOnlyHanging) ? u"SO EVERY WINDOW THAT CLOSES COSTS A SIGN-IN that lives in a session cookie."_s
                                                      : u"So a window may close by itself."_s));
    say(u"without hanging: %1, with our own page as the window: %2, without a window: %3. Where it is 0, that is what it takes."_s
            .arg(text(NotHanging), text(OurWindow), text(NoWindow)));
    say(u"both closed only when the new page is there: %1, the window first: %2. %3"_s.arg(text(AppNow), text(WindowFirst),
        loses(AppNow) || loses(WindowFirst) ? u"SO THE NEW ORDER ALONE IS NOT ENOUGH, and the app has to put them back, which it does."_s
                                            : u"So the new order of the app would do, and putting them back is for what nobody has seen."_s));
    say(u"the window closed first, while the new page is made: %1. The new page asked for 300 ms after the page had closed: %2."_s
            .arg(text(WindowWhile), text(LaterAsked)));
    int wrong = 0;
    int unset = 0;
    lab.change(lab.at(u"L"_s, u"our cookie went and stayed together with the others"_s), [&](const Case& known) { wrong = known.rounds - known.count; });
    lab.change(lab.at(u"L"_s, u"our cookie was set and is seen"_s), [&](const Case& known) { unset = known.rounds - known.count; });
    say(wrong == 0 && unset == 0 ? u"our cookie was always there, and went whenever the others went. The app can go by it."_s
                                 : u"OUR COOKIE IS NO GOOD SIGN: not there %1 times, and %2 times it said something else than the others. "
                                   u"The app's repair needs another one."_s.arg(unset).arg(wrong));
}

// ------------------------------------------------------------------------------ M: a page that is opened for a moment, again and again

/** One thread for all of it, so that the memory of the three browser processes is measured at the same moments. */
class Openings
{
public:
    /** Before the first, and the rest of them over the whole run. */
    static constexpr int Samples = 11;
    static constexpr double TooMuchMb = 60.0;               ///< What an open mail costs.

    Openings(Lab& lab, const QString& switches)
        : m_lab(lab), m_app(lab, u"opened"_s, switches), m_control(lab, u"opened-control"_s, switches), m_idle(lab, u"opened-idle"_s, switches)
    {
    }

    void run()
    {
        for (Place* place : { &m_app, &m_control, &m_idle })
        {
            place->keeper = place->browser.open(u"app-keeper"_s);
            if (place->keeper && place->keeper->load(m_lab.address(u"/page"_s))) { continue; }
            m_lab.note(u"openings"_s, u"no page. "_s + place->browser.problems.join(u", "_s));
            return;
        }
        sample();
        const int openings = m_lab.plan().openings;
        const int step = std::max(1, openings / (Samples - 1));
        for (int number = 1; number <= openings; ++number)
        {
            if (m_lab.now() > m_lab.plan().openEnd) { m_lab.note(u"openings"_s, u"out of time in number %1"_s.arg(number)); break; }
            if (!visit(m_app, AppWords, true)) { break; }
            // A few are enough to see that it loses them.
            if (number <= std::max(step, 3) && !visit(m_control, ControlWords, false)) { break; }
            if (number % step == 0) { sample(); }
        }
        sum();
    }

private:
    static constexpr auto AppWords = "as the app does it: wait for the file, knock, write the session cookies back"_L1;
    static constexpr auto ControlWords = "control: nothing written back"_L1;
    static constexpr auto Lasting = "lasting"_L1;
    static constexpr std::array SessionNames { "visit"_L1, "__Host-visit"_L1, "__Host-part"_L1, "by-page"_L1 };

    struct Place
    {
        Place(Lab& lab, const QString& name, const QString& switches) : browser(lab, name, switches) {}

        Browser browser;
        std::unique_ptr<Page> keeper;                       ///< The page of another app, in a profile of its own.
        QString cookieFile;
        QJsonArray session;                                 ///< As it was read right before the last close.
        int opened = 0;
        int stuck = 0;
        std::vector<Usage> usage;
    };

    /** False: it makes no sense to go on. */
    bool visit(Place& place, QLatin1StringView words, bool givesBack)
    {
        place.browser.problems.clear();
        QStringList wrong;
        const bool isWhole = visitOnce(place, givesBack, &wrong);
        const QStringList problems = std::exchange(place.browser.problems, {});
        m_lab.change(m_lab.at(u"M"_s, words), [&](Case& result)
        {
            if (isWhole) { ++result.rounds; } else { ++result.stuck; }
            if (!wrong.isEmpty()) { ++result.count; }
            for (const QString& one : wrong + problems) { ++result.outcomes[one]; }
        });
        if (!wrong.isEmpty() && givesBack)
        {
            const QString onTheWay = problems.isEmpty() ? u"nothing"_s : problems.join(u", "_s);
            m_lab.print(u"LOSS M, opening %1: %2. On the way: %3"_s.arg(place.opened).arg(wrong.join(u", "_s), onTheWay));
        }
        if (isWhole) { return true; }
        m_lab.note(u"openings"_s, u"stuck in number %1: %2"_s.arg(place.opened).arg(problems.join(u", "_s)));
        // Whatever it has now, the next one is compared with nothing.
        place.opened = 0;
        place.session = {};
        return ++place.stuck < MaxStuck;
    }

    bool visitOnce(Place& place, bool givesBack, QStringList* wrong)
    {
        const auto failed = [&place](const QString& why) { place.browser.problems.append(why); return false; };
        QElapsedTimer clock;
        clock.start();
        const std::unique_ptr<Page> page = knockedPage(place);
        if (!page) { return false; }
        if (givesBack)
        {
            const QStringList refused = setCookies(*page, std::exchange(place.session, {}), true);
            if (!refused.isEmpty()) { place.browser.problems.append(u"Edge refused to take back "_s + refused.join(u", "_s)); }
        }
        // First only asked, as a mail's page comes with what it has and gets its new cookies later.
        const auto loaded = page->load(address({}));
        if (!loaded) { return failed(u"the page did not load"_s); }
        m_lab.time(u"M"_s, u"from the question about the file to the loaded page"_s, static_cast<int>(clock.elapsed()));
        if (place.opened > 0) { *wrong = compare(loaded->value("sent"_L1).toString(), valueOfOpening(place.opened)); }

        const QString value = valueOfOpening(++place.opened);
        if (!page->load(address(value))) { return failed(u"the page did not load again"_s); }
        const auto all = cookiesOf(*page);
        if (!all) { return failed(u"DevTools did not list the cookies"_s); }
        const auto isNew = [&all, &value](QLatin1StringView name)
        {
            return std::ranges::any_of(*all, [&](const QJsonValue& cookie) { return cookie["name"_L1] == name && cookie["value"_L1] == value; });
        };
        if (!isNew(Lasting) || !std::ranges::all_of(SessionNames, isNew)) { return failed(u"Edge did not take every new cookie"_s); }
        place.session = sessionOnly(*all);
        return true;
    }

    /** See src/engine/common/ProfileKeeper.h. */
    std::unique_ptr<Page> knockedPage(Place& place)
    {
        constexpr std::array PausesMs { 250, 1000, 2000 };
        for (std::size_t attempt = 0;; ++attempt)
        {
            const bool isFree = place.cookieFile.isEmpty() || waitUntilFree(place.cookieFile, HoldLimitMs);
            if (!isFree) { place.browser.problems.append(u"the cookie file was still open after 5 s"_s); }
            auto page = place.browser.open(u"app-checked"_s);
            if (!page) { return nullptr; }
            if (place.cookieFile.isEmpty())
            {
                const auto profile = page->profile();
                place.cookieFile = readText(profile.get(), &ICoreWebView2Profile::get_ProfilePath) + u"\\Network\\Cookies"_s;
                if (!setMarker(*page)) { place.browser.problems.append(u"no marker"_s); return nullptr; }
                return page;
            }
            const auto all = cookiesOf(*page);
            if (!all) { place.browser.problems.append(u"DevTools did not list the cookies"_s); return nullptr; }
            const auto isMarker = [](const QJsonValue& cookie) { return cookie["domain"_L1].toString() == "marker.invalid"_L1; };
            const bool isThere = std::ranges::any_of(*all, isMarker);
            if (isThere || attempt == PausesMs.size()) { return page; }
            place.browser.problems.append(u"no store in attempt %1"_s.arg(attempt + 1));
            page.reset();
            rest(PausesMs.at(attempt));
        }
    }

    static QString valueOfOpening(int number) { return u"opening-%1"_s.arg(number); }
    QString address(const QString& value) const
    {
        return u"https://app.lab.test/change"_s + (value.isEmpty() ? QString() : u"?round="_s + value);
    }

    /** What the server got. */
    static QStringList compare(const QString& sent, const QString& value)
    {
        QStringList wrong;
        const QStringList cookies = sent.split(u"; "_s);
        const auto look = [&](QLatin1StringView name)
        {
            const auto found = std::ranges::find_if(cookies, [&name](const QString& cookie) { return cookie.section(u'=', 0, 0) == name; });
            if (found == cookies.end()) { wrong.append(name + u" gone"_s); }
            else if (found->section(u'=', 1) != value) { wrong.append(name + u" an older one"_s); }
        };
        look(Lasting);
        for (const QLatin1StringView name : SessionNames) { look(name); }
        return wrong;
    }

    void sample()
    {
        constexpr int CalmMs = 3000;
        rest(CalmMs);
        QStringList parts;
        for (Place* place : { &m_app, &m_idle })
        {
            const DWORD browser = place->keeper->browser();
            const Usage& all = place->usage.emplace_back(usageOf(treeOf(browser)));
            const Usage alone = usageOf({ browser });
            parts.append(u"%1 MB private (%2 of it in the browser process itself), %3 MB private working set, %4 processes"_s.arg(all.privateMb, 0, 'f', 1)
                             .arg(alone.privateMb, 0, 'f', 1).arg(all.workingMb, 0, 'f', 1).arg(all.processes));
        }
        m_openedAt.push_back(m_app.opened);
        m_lab.cost(u"COST M after %1 openings : %2 | one in which nobody opens anything: %3"_s.arg(m_app.opened).arg(parts.first(), parts.last()));
    }

    /** More than before the first, and without what the one that nobody uses has grown meanwhile. */
    double growth(double Usage::*figure, std::size_t from) const
    {
        const auto grown = [&](const Place& place) { return place.usage.back().*figure - place.usage.at(from).*figure; };
        return grown(m_app) - grown(m_idle);
    }

    void sum()
    {
        const auto say = [this](const QString& line) { m_lab.cost(u"M SAYS: "_s + line); };
        const auto read = [this](QLatin1StringView words)
        {
            Case known;
            m_lab.change(m_lab.at(u"M"_s, words), [&known](const Case& one) { known = one; });
            return known;
        };
        const Case app = read(AppWords);
        const Case control = read(ControlWords);
        int lastingLost = 0;
        for (const QString& how : { u" gone"_s, u" an older one"_s }) { lastingLost += control.outcomes.value(Lasting + how); }
        // The first one has nothing to lose.
        const bool isSound = control.rounds > 1 && control.count == control.rounds - 1 && lastingLost == 0;
        say(isSound ? u"the control is as it should be: with nothing written back the session cookies are gone every time, and the lasting one is there."_s
                    : u"THE CONTROL IS WRONG (%1 of %2, the lasting one %3 times). What is said about cookies proves nothing."_s
                          .arg(control.count).arg(control.rounds).arg(lastingLost));
        say(app.count == 0 ? u"no old and no missing cookie in %1 openings."_s.arg(app.rounds)
                           : u"A SIGN-IN WAS LOST in %1 of %2 openings. The checks may not go out on Windows like this."_s.arg(app.count).arg(app.rounds));
        if (app.stuck > 0) { say(u"it got stuck %1 times. After that the browser process may be another one."_s.arg(app.stuck)); }
        const int opened = m_openedAt.back();
        if (app.stuck > 0 || opened <= 0 || m_openedAt.size() < 3) { say(u"nothing about memory."_s); return; }

        const std::size_t half = m_openedAt.size() / 2;
        const double privateMb = growth(&Usage::privateMb, 0);
        const double workingMb = growth(&Usage::workingMb, 0);
        say(u"in %1 openings Edge has grown by %2 MB private and %3 MB private working set, more than the one that nobody used. Of that %4 and %5 MB "
            u"since number %6."_s.arg(opened).arg(privateMb, 0, 'f', 1).arg(workingMb, 0, 'f', 1).arg(growth(&Usage::privateMb, half), 0, 'f', 1)
                .arg(growth(&Usage::workingMb, half), 0, 'f', 1).arg(m_openedAt.at(half)));
        const int planned = m_lab.plan().openings;
        if (opened < planned) { say(u"ONLY %1 OF %2 OPENINGS, so this is no answer yet."_s.arg(opened).arg(planned)); }
        const bool isTooMuch = std::max(privateMb, workingMb) > TooMuchMb;
        say(isTooMuch ? u"THAT IS MORE THAN %1 MB, what an open mail costs. The checks may not go out on Windows like this."_s.arg(TooMuchMb)
                      : u"that is less than %1 MB, what an open mail costs."_s.arg(TooMuchMb));
    }

    Lab& m_lab;
    Place m_app;
    Place m_control;
    Place m_idle;
    std::vector<int> m_openedAt;                            ///< One for each time that the memory was measured.
};

// ----------------------------------------------------------------------------------- G: session cookies over a closed profile

/** How they are read before the close and written back afterwards. */
enum class Carry { Nothing, Manager, ByDomain, ByAddress };

struct CarryWay
{
    Carry carry;
    const char* words;
};

/** One profile whose session cookies are read, lost with the profile, and written back. */
class Jars
{
public:
    Jars(Lab& lab, const QString& name, bool secure, const QString& switches)
        : m_lab(lab), m_name(name), m_secure(secure), m_browser(lab, name, switches)
    {
    }

    void run()
    {
        static constexpr std::array<CarryWay, 4> ways
        {{
            { Carry::ByAddress, "read and written by DevTools, cookies of one host by their address" },
            { Carry::ByDomain, "read and written by DevTools, cookies of one host by their domain" },
            { Carry::Manager, "read and written by the CookieManager" },
            { Carry::Nothing, "nothing written back (control)" },
        }};
        m_keeper = m_browser.open(u"app-keeper"_s);
        for (int round = 0; round < m_lab.plan().jarRounds; ++round)
        {
            for (const CarryWay& way : ways)
            {
                if (m_lab.now() > m_lab.plan().sharedEnd) { m_lab.note(m_name, u"out of time in round %1"_s.arg(round + 1)); return; }
                const QString title = (m_secure ? u"https, "_s : u"http://...localhost, "_s) + QLatin1StringView(way.words);
                Case& result = m_lab.at(u"G"_s, title);
                if (m_lab.hopeless(result)) { continue; }
                m_browser.problems.clear();
                if (one(way.carry, title)) { continue; }
                const QString why = m_browser.problems.join(u", "_s);
                m_lab.note(m_name, u"stuck in \"%1\": %2"_s.arg(title, why));
                m_lab.change(result, [&](Case& changed) { ++changed.stuck; ++changed.outcomes[why]; });
                m_page.reset();
                m_browser.forget();
            }
        }
        if (m_browser.problems.isEmpty()) { tryBadOne(); }
        if (m_browser.problems.isEmpty()) { tryBothDomains(); }
        m_lab.note(m_name, u"finished"_s);
    }

private:
    /** Who gets to see the cookies. By place: "name=value" of each. And what the browser lists. */
    struct Seen
    {
        QMap<QString, QSet<QString>> places;
        QJsonArray listed;
    };
    /** A cookie as the CookieManager tells of it. */
    struct Told
    {
        QString name;
        QString value;
        QString domain;
        QString path;
        bool httpOnly;
        bool secure;
        COREWEBVIEW2_COOKIE_SAME_SITE_KIND sameSite;
    };

    QString host() const { return m_secure ? u"app.lab.test"_s : u"app.localhost"_s; }
    QString address(const QString& path, const QString& host) const { return m_secure ? u"https://"_s + host + path : m_lab.address(path, host); }
    QString own(const QString& path) const { return address(path, host()); }
    QString other(const QString& path) const { return address(path, m_secure ? u"www.elsewhere.test"_s : u"127.0.0.1"_s); }

    bool failed(const QString& why)
    {
        m_browser.problems.append(why);
        return false;
    }
    bool goTo(const QString& address, QJsonObject* found = nullptr)
    {
        const auto loaded = m_page->load(address);
        if (!loaded) { return failed(u"the page did not load"_s); }
        if (found) { *found = *loaded; }
        return true;
    }
    static QSet<QString> pairs(const QString& header)
    {
        const QStringList list = header.split(u"; "_s, Qt::SkipEmptyParts);
        return { list.cbegin(), list.cend() };
    }

    bool ask(const QJsonObject& places, Seen* seen)
    {
        m_page->tell({ { u"order"_s, u"look"_s }, { u"places"_s, places } });
        const auto answer = m_page->hear(u"seen"_s, AnswerMs);
        if (!answer) { return failed(u"the page did not ask for its cookies"_s); }
        const QJsonObject found = answer->value("seen"_L1).toObject();
        for (auto one = found.begin(); one != found.end(); ++one) { seen->places.insert(one.key(), pairs(one.value().toString())); }
        return true;
    }

    /** Looks from every place. The list comes first, since a page that loads may set cookies of its own accord. */
    std::optional<Seen> look()
    {
        Seen seen;
        const auto listed = cookiesOf(*m_page);
        if (!listed) { failed(u"DevTools did not list the cookies"_s); return std::nullopt; }
        seen.listed = *listed;
        QJsonObject loaded;
        if (!goTo(own(u"/jar"_s), &loaded)) { return std::nullopt; }
        seen.places.insert(u"the first request"_s, pairs(loaded["sent"_L1].toString()));
        seen.places.insert(u"document.cookie"_s, pairs(loaded["own"_L1].toString()));
        if (!ask({ { u"a request to /deep"_s, own(u"/deep/cookies"_s) }, { u"a request to a subdomain"_s, address(u"/cookies"_s, u"sub."_s + host()) } }, &seen) ||
            !goTo(other(u"/jar"_s)) || !ask({ { u"a request from another site"_s, own(u"/cookies"_s) } }, &seen))
        {
            return std::nullopt;
        }
        m_page->forget();
        m_page->tell({ { u"order"_s, u"go"_s }, { u"address"_s, own(u"/jar"_s) } });
        const auto followed = m_page->hear(u"loaded"_s, LoadMs);
        if (!followed) { failed(u"the link from another site led nowhere"_s); return std::nullopt; }
        seen.places.insert(u"a link from another site"_s, pairs(followed->value("sent"_L1).toString()));
        return seen;
    }

    bool bake(int number)
    {
        const auto order = [&](const QString& address, const QString& script)
        {
            m_page->tell({ { u"order"_s, u"bake"_s }, { u"address"_s, address }, { u"script"_s, script } });
            return m_page->hear(u"baked"_s, AnswerMs).has_value() || failed(u"the page did not set its cookies"_s);
        };
        const QString script = u"script=%1; Path=/; SameSite=None; Secure"_s.arg(valueOf(QLatin1StringView(ScriptKey), number));
        return goTo(other(u"/jar"_s)) && order(own(u"/bake?elsewhere=1&number=%1"_s.arg(number)), {}) &&
               goTo(own(u"/jar"_s)) && order(own(u"/bake?number=%1"_s.arg(number)), script);
    }

    std::optional<std::vector<Told>> readByManager()
    {
        std::optional<std::vector<Told>> told;
        const auto manager = m_page->cookies();
        if (!manager) { return told; }
        answered<ICoreWebView2GetCookiesCompletedHandler>(AnswerMs, [&](auto* handler) { return manager->GetCookies(L"", handler); },
            [&told](HRESULT result, ICoreWebView2CookieList* list)
            {
                if (FAILED(result) || !list) { return; }
                told.emplace();
                const UINT32 count = readValue(list, &ICoreWebView2CookieList::get_Count, UINT32 { 0 });
                for (UINT32 index = 0; index < count; ++index)
                {
                    ComPtr<ICoreWebView2Cookie> cookie;
                    if (FAILED(list->GetValueAtIndex(index, cookie.put())) || !readFlag(cookie.get(), &ICoreWebView2Cookie::get_IsSession)) { continue; }
                    told->push_back({ readText(cookie.get(), &ICoreWebView2Cookie::get_Name), readText(cookie.get(), &ICoreWebView2Cookie::get_Value),
                                      readText(cookie.get(), &ICoreWebView2Cookie::get_Domain), readText(cookie.get(), &ICoreWebView2Cookie::get_Path),
                                      readFlag(cookie.get(), &ICoreWebView2Cookie::get_IsHttpOnly), readFlag(cookie.get(), &ICoreWebView2Cookie::get_IsSecure),
                                      readValue(cookie.get(), &ICoreWebView2Cookie::get_SameSite, COREWEBVIEW2_COOKIE_SAME_SITE_KIND_LAX) });
                }
            });
        return told;
    }
    QStringList writeByManager(const std::vector<Told>& cookies)
    {
        QStringList refused;
        const auto manager = m_page->cookies();
        for (const Told& one : cookies)
        {
            ComPtr<ICoreWebView2Cookie> cookie;
            if (!manager || FAILED(manager->CreateCookie(wide(one.name), wide(one.value), wide(one.domain), wide(one.path), cookie.put())) || !cookie ||
                FAILED(cookie->put_IsHttpOnly(one.httpOnly ? TRUE : FALSE)) || FAILED(cookie->put_IsSecure(one.secure ? TRUE : FALSE)) ||
                FAILED(cookie->put_SameSite(one.sameSite)) || FAILED(manager->AddOrUpdateCookie(cookie.get())))
            {
                refused.append(one.name);
            }
        }
        readByManager(); // AddOrUpdateCookie() does not answer, so the question after it has to.
        return refused;
    }

    /** False when the round came to nothing. */
    bool one(Carry carry, const QString& title)
    {
        const int number = ++m_number;
        m_page = m_browser.open(u"app-jar"_s);
        if (!m_page || !bake(number)) { return false; }
        const auto profile = m_page->profile();
        const QString file = readText(profile.get(), &ICoreWebView2Profile::get_ProfilePath) + u"\\Network\\Cookies"_s;
        const auto before = look();
        if (!before) { return false; }

        QJsonArray kept;
        std::vector<Told> told;
        QElapsedTimer clock;
        clock.start();
        if (carry == Carry::Manager)
        {
            auto all = readByManager();
            if (!all) { return failed(u"the CookieManager gave no list"_s); }
            told = std::move(*all);
        }
        else if (carry != Carry::Nothing)
        {
            const auto all = cookiesOf(*m_page);
            if (!all) { return failed(u"DevTools did not list the cookies"_s); }
            kept = sessionOnly(*all);
        }
        const auto readMs = static_cast<int>(clock.elapsed());
        m_page->close();
        if (!waitUntilFree(file, HoldLimitMs)) { return failed(u"the cookie file was still open after 5 s"_s); }
        m_page = m_browser.open(u"app-jar"_s);
        if (!m_page) { return false; }
        clock.start();
        const QStringList refused = carry == Carry::Manager ? writeByManager(told) : setCookies(*m_page, kept, carry == Carry::ByAddress);
        if (carry != Carry::Nothing)
        {
            m_lab.time(u"G"_s, title + u", reading"_s, readMs);
            m_lab.time(u"G"_s, title + u", writing back"_s, static_cast<int>(clock.elapsed()));
        }
        const auto after = look();
        if (!after) { return false; }
        compare(title, number, *before, *after, refused);
        m_page.reset();
        return true;
    }

    static QJsonObject withValue(const QJsonArray& listed, const QString& value)
    {
        for (const QJsonValue& cookie : listed) { if (cookie["value"_L1].toString().contains(value)) { return cookie.toObject(); } }
        return {};
    }
    static bool holds(const QSet<QString>& pairs, const QString& value)
    {
        return std::ranges::any_of(pairs, [&value](const QString& pair) { return pair.contains(value); });
    }

    void compare(const QString& title, int number, const Seen& before, const Seen& after, const QStringList& refused)
    {
        QStringList exact;
        QStringList gone;
        QStringList story;
        QStringList never;
        for (std::size_t index = 0; index <= Jar.size() + 1; ++index)
        {
            const QLatin1StringView key(index < Jar.size() ? Jar.at(index).key : index == Jar.size() ? ScriptKey : LastingKey);
            const QString value = valueOf(key, number);
            const QJsonObject was = withValue(before.listed, value);
            const QJsonObject is = withValue(after.listed, value);
            QStringList wrong;
            // One that Edge does not take on this address says nothing about the way back.
            if (was.isEmpty()) { never.append(key); continue; }
            if (is.isEmpty() && std::ranges::none_of(after.places, [&](const auto& pairs) { return holds(pairs, value); })) { gone.append(key); continue; }
            if (is.isEmpty()) { wrong.append(u"not listed"_s); }
            for (auto field = was.begin(); field != was.end() && !is.isEmpty(); ++field)
            {
                if (is.value(field.key()) == field.value()) { continue; }
                wrong.append(u"%1 is %2 and was %3"_s.arg(field.key(), textOf(is.value(field.key())), textOf(field.value())));
            }
            for (auto field = is.begin(); field != is.end(); ++field)
            {
                if (!was.contains(field.key())) { wrong.append(u"%1 is %2 and was not given"_s.arg(field.key(), textOf(field.value()))); }
            }
            for (auto place = before.places.begin(); place != before.places.end(); ++place)
            {
                const bool had = holds(place.value(), value);
                if (had == holds(after.places.value(place.key()), value)) { continue; }
                wrong.append((had ? u"missing in "_s : u"new in "_s) + place.key());
            }
            if (wrong.isEmpty()) { exact.append(key); }
            else if (key != QLatin1StringView(LastingKey)) { story.append(key + u": "_s + wrong.join(u", "_s)); }
            else { m_browser.problems.append(u"the lasting cookie: "_s + wrong.join(u", "_s)); }
        }
        const QStringList problems = std::exchange(m_browser.problems, {});
        m_lab.change(m_lab.at(u"G"_s, title), [&](Case& result)
        {
            ++result.rounds;
            if (!story.isEmpty() || !gone.isEmpty()) { ++result.count; }
            if (!exact.isEmpty()) { ++result.outcomes[u"exactly as before: "_s + exact.join(u", "_s)]; }
            if (!gone.isEmpty()) { ++result.outcomes[u"gone: "_s + gone.join(u", "_s)]; }
            if (!never.isEmpty()) { ++result.outcomes[u"Edge never took these, so they prove nothing: "_s + never.join(u", "_s)]; }
            if (!refused.isEmpty()) { ++result.outcomes[u"refused when written back: "_s + refused.join(u", "_s)]; }
            for (const QString& one : std::as_const(story)) { ++result.outcomes[one]; }
            for (const QString& one : problems) { ++result.outcomes[one]; }
        });
    }
    static QString textOf(const QJsonValue& value)
    {
        const QByteArray text = QJsonDocument(QJsonArray { value }).toJson(QJsonDocument::Compact);
        return value.isUndefined() ? u"not given"_s : QString::fromUtf8(text.sliced(1, text.size() - 2)).left(80);
    }

    /** What one cookie that Edge refuses does to those in the same call. */
    void tryBadOne()
    {
        m_page = m_browser.open(u"app-jar-bad"_s);
        if (!m_page) { return; }
        const QJsonObject good { { u"name"_s, u"good"_s }, { u"value"_s, u"1"_s }, { u"url"_s, u"https://lab.invalid/"_s } };
        // This name promises that there is no domain.
        const QJsonObject bad { { u"name"_s, u"__Host-bad"_s }, { u"value"_s, u"1"_s }, { u"domain"_s, u".lab.invalid"_s }, { u"path"_s, u"/"_s },
                                { u"secure"_s, true } };
        const bool taken = m_page->devTools(L"Network.setCookies", { { u"cookies"_s, QJsonArray { bad, good } } }).has_value();
        const auto listed = cookiesOf(*m_page);
        if (!listed) { return; }
        const bool there = std::ranges::any_of(*listed, [](const QJsonValue& cookie) { return cookie["name"_L1].toString() == "good"_L1; });
        m_lab.count(u"G"_s, u"one bad cookie takes the others of the same call along"_s, !there, taken ? u"the call succeeded"_s : u"the call failed"_s);
        m_page.reset();
    }

    /** DevTools has two commands to list all cookies and two to set some. From a page, only one of each means its own profile. */
    void tryBothDomains()
    {
        m_page = m_browser.open(u"app-jar-domains"_s);
        if (!m_page) { return; }
        const auto set = [this](const wchar_t* method, const QString& name)
        {
            const QJsonObject cookie { { u"name"_s, name }, { u"value"_s, u"1"_s }, { u"url"_s, u"https://lab.invalid/"_s } };
            return m_page->devTools(method, { { u"cookies"_s, QJsonArray { cookie } } }).has_value();
        };
        const auto lists = [this](const wchar_t* method, const QString& name)
        {
            const auto answer = m_page->devTools(method, {});
            const QJsonArray all = answer ? answer->value("cookies"_L1).toArray() : QJsonArray();
            return std::ranges::any_of(all, [&name](const QJsonValue& cookie) { return cookie["name"_L1].toString() == name; });
        };
        const bool hasNetwork = set(L"Network.setCookies", u"by-network"_s);
        const bool hasStorage = set(L"Storage.setCookies", u"by-storage"_s);
        m_lab.count(u"G"_s, u"Network.setCookies means the page's own profile"_s, lists(L"Network.getAllCookies", u"by-network"_s),
                    hasNetwork ? u"the call succeeded"_s : u"the call failed"_s);
        m_lab.count(u"G"_s, u"Storage.setCookies means the page's own profile"_s, lists(L"Network.getAllCookies", u"by-storage"_s),
                    hasStorage ? u"the call succeeded"_s : u"the call failed"_s);
        m_lab.count(u"G"_s, u"Storage.getCookies means the page's own profile"_s, lists(L"Storage.getCookies", u"by-network"_s), {});
        m_page.reset();
    }

    Lab& m_lab;
    const QString m_name;
    const bool m_secure;
    Browser m_browser;
    std::unique_ptr<Page> m_keeper;
    std::unique_ptr<Page> m_page;
    int m_number = 0;
};

// ---------------------------------------------------------------------------------------------- apartments, jobs and crashes

/** A single-threaded apartment for as long as it lives. */
class Apartment
{
public:
    Apartment() : m_result(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
    ~Apartment() { if (SUCCEEDED(m_result)) { CoUninitialize(); } }
    Apartment(const Apartment&) = delete;
    Apartment& operator=(const Apartment&) = delete;

private:
    const HRESULT m_result;
};

/** Ends every process that this one has started when it ends, however that happens. */
class Leash
{
public:
    Leash() : m_job(CreateJobObjectW(nullptr, nullptr))
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        m_holds = m_job && SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
                  AssignProcessToJobObject(m_job, GetCurrentProcess());
    }
    // The handle stays open on purpose. Windows closes it when this process is gone, and that ends the others.
    Leash(const Leash&) = delete;
    Leash& operator=(const Leash&) = delete;

    bool holds() const { return m_holds; }

private:
    HANDLE m_job;
    bool m_holds = false;
};

/** Names an address by its module. Uses no memory management: that could be what broke. */
int writePlace(char* out, std::size_t size, const void* address)
{
    HMODULE module = nullptr;
    std::array<char, MAX_PATH> path {};
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCWSTR>(address), &module))
    {
        GetModuleFileNameA(module, path.data(), static_cast<DWORD>(path.size() - 1));
    }
    const char* const folder = std::strrchr(path.data(), '\\');
    return std::snprintf(out, size, "%s + 0x%llx", folder ? folder + 1 : "no module",
                         static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(address) - reinterpret_cast<ULONG_PTR>(module)));
}

/**
 * A crash inside Edge's part of this process may not take the results along. The thread that crashed says so and stands
 * still for good, which counts as hung; the others go on. Nothing here may use memory management: it could be what broke.
 */
class CrashGuard
{
public:
    CrashGuard()
    {
        s_mainThread = GetCurrentThreadId();
        SetUnhandledExceptionFilter(&onCrash);
    }

private:
    static LONG WINAPI onCrash(EXCEPTION_POINTERS* crash)
    {
        const DWORD thread = GetCurrentThreadId();
        std::array<char, 300> place {};
        writePlace(place.data(), place.size(), crash->ExceptionRecord->ExceptionAddress);
        std::array<char, 400> line {};
        const int length = std::snprintf(line.data(), line.size(), "CRASH: code 0x%08lx in %s, thread %lu%s\n",
                                         static_cast<unsigned long>(crash->ExceptionRecord->ExceptionCode), place.data(),
                                         static_cast<unsigned long>(thread), thread == s_mainThread ? ", the main one" : "");
        DWORD written = 0;
        if (length > 0) { WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line.data(), static_cast<DWORD>(length), &written, nullptr); }
        if (thread == s_mainThread) { return EXCEPTION_EXECUTE_HANDLER; }
        Sleep(INFINITE);
        return EXCEPTION_EXECUTE_HANDLER;
    }

    static inline DWORD s_mainThread = 0;
};

/** Ends this process without the farewells of its libraries. One of them may wait for a thread that no longer runs. */
void endNow(int exitCode)
{
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(exitCode));
}

// ------------------------------------------------------------------------------------------------- K: what stops the program

constexpr auto ChildSwitch = "--stops"_L1;

/**
 * K, in the child: what it writes down as it goes, for its parent to read however the child has ended. In a file, since the
 * processes of Edge would inherit a pipe and keep it open.
 */
class Diary
{
public:
    static QString pathIn(const QString& folder) { return folder + u"\\diary.txt"_s; }

    static bool open(const QString& folder)
    {
        s_file = CreateFileW(wide(pathIn(folder)), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        AddVectoredExceptionHandler(1, &onException);
        // Or a debugger might hold the child until its time is up. Edge's library puts one of its own in place of this.
        SetUnhandledExceptionFilter(&onCrash);
        return s_file != INVALID_HANDLE_VALUE;
    }

    static void write(const char* kind, const char* words = "")
    {
        std::array<char, 700> line {};
        const int length = std::snprintf(line.data(), line.size(), "%s %s\n", kind, words);
        DWORD written = 0;
        // snprintf() says how long it would have been.
        const std::size_t bytes = length > 0 ? std::min(static_cast<std::size_t>(length), line.size() - 1) : 0;
        WriteFile(s_file, line.data(), static_cast<DWORD>(bytes), &written, nullptr);
    }
    /** What comes next. The last one is where the child ended. */
    static void step(const char* words) { write("step", words); }
    /** From here on, silence is a result. Before, the PC may only be slow. */
    static void ready() { write("ready"); }

    /** A call that may be the last one. */
    template <class Call>
    static void attempt(const char* name, Call call)
    {
        step(name);
        const HRESULT result = call();
        write("note", qUtf8Printable(QLatin1StringView(name) + u' ' + code(result)));
    }

    /** The round says nothing about Edge. */
    static void need(bool given, const QString& otherwise)
    {
        if (given) { return; }
        write("none", qUtf8Printable(otherwise));
        endNow(3);
    }

private:
    /** Only takes notes, since somebody may still handle it. Uses no memory management. */
    static LONG CALLBACK onException(EXCEPTION_POINTERS* raised)
    {
        const DWORD kind = raised->ExceptionRecord->ExceptionCode;
        // A failed check ends in a breakpoint. C++ exceptions and words to a debugger come through here as well.
        if (kind != EXCEPTION_BREAKPOINT && (kind >> 28) != 0xC) { return EXCEPTION_CONTINUE_SEARCH; }
        const void* const address = raised->ExceptionRecord->ExceptionAddress;
        std::array<char, 600> words {};
        int length = writePlace(words.data(), words.size(), address);
        // All checks of a library may end at one address, so who called says more.
        constexpr int Callers = 3;
        std::array<void*, 60> stack {};
        const int depth = RtlCaptureStackBackTrace(0, static_cast<DWORD>(stack.size()), stack.data(), nullptr);
        const int top = static_cast<int>(std::find(stack.begin(), stack.begin() + depth, address) - stack.begin());
        for (int caller = top + 1; caller < std::min(depth, top + 1 + Callers) && length > 0 && length < 400; ++caller)
        {
            length += std::snprintf(words.data() + length, words.size() - static_cast<std::size_t>(length), " < ");
            length += writePlace(words.data() + length, words.size() - static_cast<std::size_t>(length), stack.at(static_cast<std::size_t>(caller)));
        }
        write("crash", words.data());
        return EXCEPTION_CONTINUE_SEARCH;
    }

    static LONG WINAPI onCrash(EXCEPTION_POINTERS* crash)
    {
        TerminateProcess(GetCurrentProcess(), crash->ExceptionRecord->ExceptionCode);
        return EXCEPTION_EXECUTE_HANDLER;
    }

    static inline HANDLE s_file = INVALID_HANDLE_VALUE;
};

/** What a page is asked before its frame ends. */
enum class Asked { Never, ByScripts, Evaluate, Attach, Everything };
/** What the program does in the event with which a frame ends. All but the last two let go of the frame in there. */
enum class AtEnd { RemoveBoth, RemoveDestroyedFirst, OnlyFrameCreated, OnlyDestroyed, RemoveNothing, RemoveLater, ReleaseLater };
/** When the handler of any other object goes that tells of its own end. Never: the object is let go of in the event all the same. */
enum class Removal { InEvent, Later, Never, ReleaseLater };
/** After what a page is closed. */
enum class ClosesAfter { None, WindowCloseRequested, NavigationCompleted, DevToolsAnswer, RendererGone, BrowserGone };
/** How. The first two in the middle of it. The last two on the next turn: with all handlers taken off first, or as the app does it. */
enum class Closes { InEvent, InEventHandlersOn, Later, AsTheApp };

/** What may matter about a page whose frame ends. */
struct Setting
{
    bool shown = false;
    Asked asked = Asked::Everything;
    bool objects = true;     ///< Has a beforeunload handler.
    bool byDevTools = false; ///< DevTools' Page.reload in place of Reload().
    bool edgeBoxes = false;  ///< alert() and the like open boxes of Edge's own.
};
constexpr Setting InTheCrash {};
constexpr Setting BeforeIt { .shown = true, .asked = Asked::ByScripts, .objects = false, .byDevTools = true, .edgeBoxes = true };

/** K, in the child: one page, set up as the app does it, one event, and what is done in it. */
class Trial
{
public:
    Trial(Lab& lab, int place) : m_lab(lab), m_browser(lab, u"data"_s)
    {
        // Side by side with those of the other children: Edge counts a page behind another window as hidden.
        m_window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"Lab", WS_POPUP, 20 + (place % 2) * 500,
                                   20 + (place / 2) * 360, 480, 320, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    }
    ~Trial()
    {
        m_frames.clear();
        m_page.reset();
        if (m_window) { DestroyWindow(m_window); }
    }
    Trial(const Trial&) = delete;
    Trial& operator=(const Trial&) = delete;

    /** The page is loaded again, and its frame ends with the old document. */
    void endFrame(const Setting& setting, AtEnd atEnd)
    {
        m_atEnd = atEnd;
        openWithFrames(setting, u"/stops?frames=1"_s, 1);
        const int before = m_completed;
        reload(setting.byDevTools);
        Diary::need(wait([this] { return m_heard > 0; }, EventMs), u"the end of the frame was never reported"_s);
        Diary::step("the new document loads");
        if (!wait([&] { return m_completed > before; }, EventMs)) { Diary::write("note", "the page never came back"); }
    }

    void endNotification(Removal removal)
    {
        m_removal = removal;
        act(u"notify"_s);
    }

    void endDownload(Removal removal)
    {
        m_removal = removal;
        act(u"download"_s);
    }

    void endProfile(Removal removal)
    {
        m_removal = removal;
        open(false);
        m_profile.object = m_page->profile().as<ICoreWebView2Profile8>();
        const auto deleted = makeCallback<ICoreWebView2ProfileDeletedEventHandler>(m_scope, [this](ICoreWebView2Profile*, IUnknown*)
        {
            later([this] { Diary::step("Close() after the event"); leaveHandlers(); m_page->close(); });
            leave(m_profile, &ICoreWebView2Profile8::remove_Deleted, "remove_Deleted");
        });
        Diary::need(m_profile.object && SUCCEEDED(m_profile.object->add_Deleted(deleted.get(), &m_profile.token)),
                    u"no profile that can be deleted"_s);
        Diary::ready();
        Diary::attempt("Delete()", [profile = m_profile.object] { return profile->Delete(); });
        hearIt();
    }

    void closeAfter(ClosesAfter event, Closes how)
    {
        m_closesAfter = event;
        m_closes = how;
        m_atEnd = AtEnd::ReleaseLater;
        if (event == ClosesAfter::WindowCloseRequested) { act(u"close"_s); return; }
        open(false);
        if (event == ClosesAfter::NavigationCompleted)
        {
            Diary::ready();
            m_page->core->Navigate(wide(m_lab.address(u"/stops"_s)));
        }
        else if (event == ClosesAfter::DevToolsAnswer)
        {
            // As the app reads the cookies of an app that goes to sleep.
            load(u"/stops"_s);
            Diary::ready();
            const auto answer = makeCallback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
                m_scope, [this](HRESULT, LPCWSTR) { onEvent(ClosesAfter::DevToolsAnswer); });
            m_page->core->CallDevToolsProtocolMethod(L"Network.getAllCookies", L"{}", answer.get());
        }
        else
        {
            load(u"/stops?frames=1&does=tell"_s);
            Diary::need(wait([this] { return static_cast<bool>(m_notification.object); }, EventMs), u"no notification came"_s);
            m_page->core->ExecuteScript(L"setTimeout(() => confirm('Lab'), 0);", nullptr);
            Diary::need(wait([this] { return static_cast<bool>(m_question); }, EventMs), u"the page asked nothing"_s);
            const Process victim(event == ClosesAfter::RendererGone ? m_browser.rendererOf(*m_page) : m_page->browser(), PROCESS_TERMINATE);
            Diary::need(victim.get(), u"the process of the page was not found"_s);
            Diary::ready();
            TerminateProcess(victim.get(), 1);
        }
        hearIt();
    }

    void closeWhileFramesEnd(bool afterTheFirst)
    {
        m_atEnd = AtEnd::ReleaseLater;
        openWithFrames(InTheCrash, u"/stops?frames=2&deep=1"_s, 4);
        reload(false);
        if (afterTheFirst) { hearIt(); }
        closeAsTheApp();
    }

    /** A page that cannot be made, because its profile is being deleted. The answer to that is about the last there is of an environment. */
    void failToOpen(bool atOnce)
    {
        endProfile(Removal::ReleaseLater);
        // At once: when its browser process has ended as well, the profile can be made anew.
        wait([this] { return !m_page->controller; }, AfterMs);
        HRESULT result = S_OK;
        bool answered = false;
        const auto completed = makeCallback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            m_scope, [&, atOnce](HRESULT outcome, ICoreWebView2Controller*)
            {
                answered = true;
                result = outcome;
                if (SUCCEEDED(outcome)) { return; }
                if (!atOnce) { later([this] { Diary::step("releasing the environment on the next turn"); m_browser.forget(); }); return; }
                Diary::step("releasing the environment in the answer");
                m_browser.forget();
                Diary::step("in Edge, after the answer");
            });
        Diary::step("asking for a page in a deleted profile");
        const HRESULT asked = m_browser.ask(u"app-stops"_s, completed.get());
        const bool came = SUCCEEDED(asked) && wait([&] { return answered; }, EventMs);
        Diary::need(came, u"no answer, "_s + code(asked));
        Diary::need(FAILED(result), u"the page was made"_s);
        Diary::write("note", qUtf8Printable(code(result)));
        wait([] { return false; }, AfterMs);
        m_scope.cancel(); // What the handler refers to ends here.
    }

    void removeAfterClose(bool ofTheFrame)
    {
        m_atEnd = AtEnd::ReleaseLater;
        openWithFrames(InTheCrash, u"/stops?frames=1"_s, 1);
        const std::shared_ptr<Followed> frame = m_frames.front();
        const auto closing = std::exchange(m_page->controller, {});
        Diary::attempt("Close()", [&] { return closing->Close(); });
        if (ofTheFrame)
        {
            m_page->events.abandon();
            removeFrameCreated(*frame);
            removeDestroyed(*frame);
            return;
        }
        Diary::step("removing the page's handlers after Close()");
        m_page->events.clear();
    }

    /** What an event has done may show only later. Then everything is given back, as when the program ends. */
    void finish()
    {
        wait([] { return false; }, AfterMs);
        Diary::step("a while later");
        wait([] { return false; }, AfterMs);
        Diary::step("closing the page at the end");
        dropFrames();
        if (m_page) { leaveHandlers(); m_page->close(); }
        wait([] { return false; }, AfterMs);
        Diary::step("the end");
    }

private:
    static constexpr int EventMs = 8000;
    static constexpr int AfterMs = 300;

    template <class Object>
    struct Held
    {
        ComPtr<Object> object;
        EventRegistrationToken token {};
    };
    struct Followed
    {
        ComPtr<ICoreWebView2Frame> object;
        ComPtr<ICoreWebView2Frame7> nesting;
        EventRegistrationToken destroyed {};
        EventRegistrationToken frameCreated {};
    };

    /** For the next turn of the message loop, as a queued call in the app: no event of Edge's is on the stack then. */
    void later(std::function<void()> call) { m_later.push_back(std::move(call)); }
    bool wait(const std::function<bool()>& done, int ms)
    {
        return pump([&]
        {
            for (const auto& call : std::exchange(m_later, {})) { call(); }
            return done();
        }, ms);
    }

    /** No handler is taken off, but none is heard any more. */
    void leaveHandlers()
    {
        m_page->scope.cancel();
        m_page->events.abandon();
    }

    /** As View::closePage() and Runtime::closeSoon() do it. `asBefore`: as they did it before the crash. */
    void closeAsTheApp(bool asBefore = false)
    {
        // What has gone with its browser gets no more calls.
        const bool mayCall = asBefore || m_closesAfter != ClosesAfter::BrowserGone;
        if (mayCall && m_notification.object)
        {
            Diary::attempt("ReportClosed()", [this] { return m_notification.object->ReportClosed(); });
        }
        if (mayCall && m_question) { Diary::attempt("Complete()", [this] { return m_question->Complete(); }); }
        if (asBefore)
        {
            Diary::step("removing the page's handlers");
            m_page->events.clear();
        }
        else { leaveHandlers(); }
        Diary::step("letting go of the frames, the notification and the question");
        dropFrames();
        m_notification.object.reset();
        m_question.reset();
        m_page->core.reset();
        if (mayCall)
        {
            Diary::step("parking the page");
            m_page->controller->put_IsVisible(FALSE);
            m_page->controller->put_ParentWindow(m_browser.parking);
        }
        later([this] { Diary::step("Close()"); m_page->close(); });
    }

    void hearIt()
    {
        Diary::step("waiting for the event");
        Diary::need(wait([this] { return m_heard > 0; }, EventMs), u"the event never came"_s);
    }

    /** Lets the page do this by itself. */
    void act(const QString& deed)
    {
        open(false);
        load(u"/stops?does="_s + deed);
        Diary::ready();
        hearIt();
    }

    void open(bool edgeBoxes)
    {
        QString problem;
        Diary::need(m_lab.start(&problem), problem);
        Diary::step("opening the page");
        m_page = m_browser.open(u"app-stops"_s, edgeBoxes);
        Diary::need(m_page != nullptr, u"no page: "_s + m_browser.problems.join(u", "_s));
        ComPtr<ICoreWebView2Settings> settings;
        m_page->core->get_Settings(settings.put());
        settings->put_IsWebMessageEnabled(FALSE); // As in the app: the channel would give each frame more to end.
        subscribe();
        answered<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(AnswerMs,
            [this](auto* handler) { return m_page->core->AddScriptToExecuteOnDocumentCreated(L"window.lab = () => null;", handler); },
            [](HRESULT, LPCWSTR) {});
        SetWindowPos(m_window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        m_page->controller->put_ParentWindow(m_window);
        m_page->controller->put_IsVisible(TRUE);
    }

    void load(const QString& path)
    {
        Diary::step("loading the page");
        const int before = m_completed;
        const bool goes = SUCCEEDED(m_page->core->Navigate(wide(m_lab.address(path))));
        Diary::need(goes && wait([&] { return m_completed > before; }, LoadMs), u"the page did not load"_s);
    }

    void openWithFrames(const Setting& setting, const QString& path, std::size_t frames)
    {
        open(setting.edgeBoxes);
        load(path + (setting.objects ? u"&objects=1"_s : QString()));
        const bool came = wait([&] { return m_frames.size() == frames; }, EventMs);
        Diary::need(came, u"%1 frames were reported and not %2"_s.arg(m_frames.size()).arg(frames));
        if (!setting.shown)
        {
            // As the app puts a page away.
            Diary::step("hiding the page");
            m_page->controller->put_IsVisible(FALSE);
            m_page->controller->put_ParentWindow(m_browser.parking);
            const auto memory = m_page->core.as<ICoreWebView2_19>();
            if (memory) { memory->put_MemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW); }
        }
        wait([] { return false; }, AfterMs);
        ask(setting.asked);
        Diary::ready();
    }

    /** ExecuteScript in the page and in each frame, as the app did it before. */
    void askByScripts()
    {
        const auto run = [](auto* target)
        {
            bool came = false;
            answered<ICoreWebView2ExecuteScriptCompletedHandler>(AnswerMs,
                [target](auto* handler) { return target->ExecuteScript(L"document.title", handler); },
                [&came](HRESULT result, LPCWSTR) { came = SUCCEEDED(result); });
            Diary::need(came, u"no answer to a script"_s);
        };
        Diary::step("asking by ExecuteScript");
        run(m_page->core.get());
        for (const auto& frame : std::vector(m_frames)) { run(frame->object.as<ICoreWebView2Frame2>().get()); }
    }

    /** Over DevTools as src/engine/common/DevToolsInquiry.cpp does it, which does not wait for the last two answers either. */
    void ask(Asked asked)
    {
        if (asked == Asked::Never) { return; }
        if (asked == Asked::ByScripts) { askByScripts(); return; }
        Diary::step("asking over DevTools");
        const auto call = [this](const wchar_t* method, const QJsonObject& parameters, int ms = AnswerMs)
        { return m_page->devTools(method, parameters, ms).value_or(QJsonObject()); };
        const auto attach = [&](bool on, int ms)
        {
            QJsonObject parameters { { u"autoAttach"_s, on }, { u"waitForDebuggerOnStart"_s, false }, { u"flatten"_s, true } };
            if (on) { parameters.insert(u"filter"_s, QJsonArray { QJsonObject { { u"type"_s, u"iframe"_s }, { u"exclude"_s, false } } }); }
            call(L"Target.setAutoAttach", parameters, ms);
        };
        const bool everything = asked == Asked::Everything;
        if (everything) { listenTo(L"Target.attachedToTarget"); listenTo(L"Target.detachedFromTarget"); }
        if (asked != Asked::Evaluate) { attach(true, AnswerMs); }
        const QJsonObject answer = call(L"Runtime.evaluate", { { u"expression"_s, u"document.title"_s }, { u"returnByValue"_s, true },
                                                               { u"userGesture"_s, false }, { u"silent"_s, true } });
        Diary::need(!answer.isEmpty(), u"no answer over DevTools"_s);
        if (everything)
        {
            const QJsonArray frames = call(L"Page.getFrameTree", {})["frameTree"_L1]["childFrames"_L1].toArray();
            for (const QJsonValue& frame : frames)
            {
                const QJsonValue owner = call(L"DOM.getFrameOwner", { { u"frameId"_s, frame["frame"_L1]["id"_L1] } })["backendNodeId"_L1];
                const QJsonValue element = call(L"DOM.describeNode", { { u"backendNodeId"_s, owner } })["node"_L1];
                const QJsonValue document = element["contentDocument"_L1]["backendNodeId"_L1];
                const QJsonValue object = call(L"DOM.resolveNode", { { u"backendNodeId"_s, document }, { u"objectGroup"_s, u"hub"_s } })["object"_L1];
                const QJsonObject title = call(L"Runtime.callFunctionOn", { { u"objectId"_s, object["objectId"_L1] }, { u"returnByValue"_s, true },
                    { u"functionDeclaration"_s, u"function() { return document.title; }"_s }, { u"userGesture"_s, false }, { u"silent"_s, true } });
                Diary::need(!title.isEmpty(), u"no answer over DevTools from the frame"_s);
            }
        }
        if (asked != Asked::Evaluate) { attach(false, 0); }
        if (everything) { call(L"Runtime.releaseObjectGroup", { { u"objectGroup"_s, u"hub"_s } }, 0); }
    }

    void listenTo(const wchar_t* event)
    {
        ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> receiver;
        m_page->core->GetDevToolsProtocolEventReceiver(event, receiver.put());
        m_page->events.add<&ICoreWebView2DevToolsProtocolEventReceiver::add_DevToolsProtocolEventReceived,
                           &ICoreWebView2DevToolsProtocolEventReceiver::remove_DevToolsProtocolEventReceived>(
            receiver, m_page->scope, [](auto*...) {});
    }

    void reload(bool byDevTools)
    {
        Diary::step("loading the page again");
        if (byDevTools) { m_page->devTools(L"Page.reload", { { u"ignoreCache"_s, true } }, 0); }
        else { m_page->core->Reload(); }
        Diary::step("waiting for the end of the frame");
    }

    /** The handlers the app has on a page, most of them with nothing to do. */
    void subscribe()
    {
        const auto& core = m_page->core;
        const auto& controller = m_page->controller;
        const CallbackScope& scope = m_page->scope;
        Registrations& events = m_page->events;
        const auto quiet = [](auto*...) {};
        events.add<&ICoreWebView2::add_NavigationStarting, &ICoreWebView2::remove_NavigationStarting>(core, scope, quiet);
        events.add<&ICoreWebView2::add_ContentLoading, &ICoreWebView2::remove_ContentLoading>(core, scope, quiet);
        events.add<&ICoreWebView2::add_NavigationCompleted, &ICoreWebView2::remove_NavigationCompleted>(core, scope, [this](auto*...)
        {
            ++m_completed;
            onEvent(ClosesAfter::NavigationCompleted);
        });
        events.add<&ICoreWebView2::add_SourceChanged, &ICoreWebView2::remove_SourceChanged>(core, scope, quiet);
        events.add<&ICoreWebView2::add_HistoryChanged, &ICoreWebView2::remove_HistoryChanged>(core, scope, quiet);
        events.add<&ICoreWebView2::add_DocumentTitleChanged, &ICoreWebView2::remove_DocumentTitleChanged>(core, scope, quiet);
        events.add<&ICoreWebView2::add_NewWindowRequested, &ICoreWebView2::remove_NewWindowRequested>(core, scope, quiet);
        events.add<&ICoreWebView2::add_PermissionRequested, &ICoreWebView2::remove_PermissionRequested>(
            core, scope, [](ICoreWebView2*, auto* args) { args->put_State(COREWEBVIEW2_PERMISSION_STATE_ALLOW); });
        events.add<&ICoreWebView2::add_ScriptDialogOpening, &ICoreWebView2::remove_ScriptDialogOpening>(
            core, scope, [this](ICoreWebView2*, ICoreWebView2ScriptDialogOpeningEventArgs* args)
            {
                ComPtr<ICoreWebView2Deferral> deferral;
                args->GetDeferral(deferral.put());
                if (readValue(args, &ICoreWebView2ScriptDialogOpeningEventArgs::get_Kind, COREWEBVIEW2_SCRIPT_DIALOG_KIND_ALERT)
                    == COREWEBVIEW2_SCRIPT_DIALOG_KIND_CONFIRM)
                {
                    m_question = deferral;
                    return;
                }
                Diary::write("note", "asked whether the page may go");
                later([held = ComPtr<ICoreWebView2ScriptDialogOpeningEventArgs>(args), deferral]
                {
                    held->Accept();
                    if (deferral) { deferral->Complete(); }
                });
            });
        events.add<&ICoreWebView2::add_ProcessFailed, &ICoreWebView2::remove_ProcessFailed>(
            core, scope, [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args)
            {
                const auto kind = readValue(args, &ICoreWebView2ProcessFailedEventArgs::get_ProcessFailedKind,
                                            COREWEBVIEW2_PROCESS_FAILED_KIND_UNKNOWN_PROCESS_EXITED);
                if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) { onEvent(ClosesAfter::RendererGone); }
                if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) { onEvent(ClosesAfter::BrowserGone); }
            });
        events.add<&ICoreWebView2::add_WindowCloseRequested, &ICoreWebView2::remove_WindowCloseRequested>(
            core, scope, [this](auto*...) { onEvent(ClosesAfter::WindowCloseRequested); });
        events.add<&ICoreWebView2_4::add_FrameCreated, &ICoreWebView2_4::remove_FrameCreated>(
            core, scope, [this](ICoreWebView2*, ICoreWebView2FrameCreatedEventArgs* args) { follow(args); });
        events.add<&ICoreWebView2_4::add_DownloadStarting, &ICoreWebView2_4::remove_DownloadStarting>(
            core, scope, [this](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) { onDownload(args); });
        events.add<&ICoreWebView2_24::add_NotificationReceived, &ICoreWebView2_24::remove_NotificationReceived>(core.as<ICoreWebView2_24>(), scope,
            [this](ICoreWebView2*, ICoreWebView2NotificationReceivedEventArgs* args) { onNotification(args); });
        events.add<&ICoreWebView2Controller::add_ZoomFactorChanged, &ICoreWebView2Controller::remove_ZoomFactorChanged>(controller, scope, quiet);
        events.add<&ICoreWebView2Controller::add_AcceleratorKeyPressed, &ICoreWebView2Controller::remove_AcceleratorKeyPressed>(
            controller, scope, quiet);
        events.add<&ICoreWebView2Controller::add_MoveFocusRequested, &ICoreWebView2Controller::remove_MoveFocusRequested>(controller, scope, quiet);
    }

    void follow(ICoreWebView2FrameCreatedEventArgs* args)
    {
        const auto followed = std::make_shared<Followed>();
        if (FAILED(args->get_Frame(followed->object.put())) || !followed->object) { return; }
        ICoreWebView2Frame* const frame = followed->object.get();
        const auto destroyed = makeCallback<ICoreWebView2FrameDestroyedEventHandler>(m_scope, [this, frame](auto*...) { onFrameEnd(frame); });
        if (FAILED(frame->add_Destroyed(destroyed.get(), &followed->destroyed))) { return; }
        followed->nesting = followed->object.as<ICoreWebView2Frame7>();
        const auto created = makeCallback<ICoreWebView2FrameChildFrameCreatedEventHandler>(
            m_scope, [this](ICoreWebView2Frame*, ICoreWebView2FrameCreatedEventArgs* child) { follow(child); });
        Diary::need(followed->nesting && SUCCEEDED(followed->nesting->add_FrameCreated(created.get(), &followed->frameCreated)),
                    u"this Edge is too old to tell of frames in frames"_s);
        m_frames.push_back(followed);
    }

    static void removeFrameCreated(const Followed& frame)
    { Diary::attempt("remove_FrameCreated", [&] { return frame.nesting->remove_FrameCreated(frame.frameCreated); }); }
    static void removeDestroyed(const Followed& frame)
    { Diary::attempt("remove_Destroyed", [&] { return frame.object->remove_Destroyed(frame.destroyed); }); }

    void onFrameEnd(const ICoreWebView2Frame* frame)
    {
        const auto found = std::ranges::find_if(m_frames, [frame](const auto& known) { return known->object.get() == frame; });
        if (found == m_frames.end()) { return; }
        ++m_heard;
        const std::shared_ptr<Followed> gone = std::move(*found);
        m_frames.erase(found);
        switch (m_atEnd)
        {
        case AtEnd::RemoveBoth: // Newest first, as the app did.
            removeFrameCreated(*gone);
            removeDestroyed(*gone);
            break;
        case AtEnd::RemoveDestroyedFirst:
            removeDestroyed(*gone);
            removeFrameCreated(*gone);
            break;
        case AtEnd::OnlyFrameCreated: removeFrameCreated(*gone); break;
        case AtEnd::OnlyDestroyed: removeDestroyed(*gone); break;
        case AtEnd::RemoveNothing: break;
        case AtEnd::RemoveLater:
            later([gone] { removeFrameCreated(*gone); removeDestroyed(*gone); });
            return;
        case AtEnd::ReleaseLater:
            later([gone] { Diary::step("releasing the frame on the next turn"); gone->nesting.reset(); gone->object.reset(); });
            return;
        }
        Diary::step("releasing the frame in its event");
        gone->nesting.reset();
        gone->object.reset();
        Diary::step("in Edge, after the frame's event");
    }

    void onNotification(ICoreWebView2NotificationReceivedEventArgs* args)
    {
        args->put_Handled(TRUE);
        if (FAILED(args->get_Notification(m_notification.object.put())) || !m_notification.object) { return; }
        const auto closed = makeCallback<ICoreWebView2NotificationCloseRequestedEventHandler>(m_scope, [this](auto*...)
        { leave(m_notification, &ICoreWebView2Notification::remove_CloseRequested, "remove_CloseRequested"); });
        m_notification.object->add_CloseRequested(closed.get(), &m_notification.token);
        m_notification.object->ReportShown();
    }

    void onDownload(ICoreWebView2DownloadStartingEventArgs* args)
    {
        args->put_Handled(TRUE);
        args->put_ResultFilePath(wide(m_lab.folder(u"download.txt"_s)));
        if (FAILED(args->get_DownloadOperation(m_download.object.put())) || !m_download.object) { return; }
        const auto changed = makeCallback<ICoreWebView2StateChangedEventHandler>(m_scope, [this](auto*...)
        {
            const auto state = readValue(m_download.object.get(), &ICoreWebView2DownloadOperation::get_State, COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS);
            if (state != COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED) { return; }
            leave(m_download, &ICoreWebView2DownloadOperation::remove_StateChanged, "remove_StateChanged");
        });
        m_download.object->add_StateChanged(changed.get(), &m_download.token);
    }

    /** In the event of an object that ends. */
    template <class Object>
    void leave(Held<Object>& held, HRESULT (STDMETHODCALLTYPE Object::*remove)(EventRegistrationToken), const char* name)
    {
        ++m_heard;
        Held<Object> own = std::exchange(held, {});
        const auto removeIt = [own, remove, name] { Diary::attempt(name, [&] { return (own.object.get()->*remove)(own.token); }); };
        if (m_removal == Removal::Later) { later(removeIt); return; }
        if (m_removal == Removal::ReleaseLater) { later([own] { Diary::step("releasing the object on the next turn"); }); return; }
        if (m_removal == Removal::InEvent) { removeIt(); }
        Diary::step("in Edge, after the event of the object");
    }

    void onEvent(ClosesAfter event)
    {
        if (m_closesAfter != event) { return; }
        ++m_heard;
        if (m_closes == Closes::AsTheApp || m_closes == Closes::Later)
        {
            later([this] { closeAsTheApp(m_closes == Closes::Later); });
            return;
        }
        if (m_closes == Closes::InEvent)
        {
            Diary::step("removing the page's handlers in the event");
            m_page->events.clear();
        }
        else { leaveHandlers(); }
        Diary::step("Close() in the event");
        m_page->close();
        Diary::step("in Edge, after the event with the Close()");
    }

    void dropFrames()
    {
        m_scope.cancel();
        m_frames.clear();
    }

    Lab& m_lab;
    Browser m_browser;
    HWND m_window = nullptr;
    std::unique_ptr<Page> m_page;
    std::vector<std::shared_ptr<Followed>> m_frames;
    Held<ICoreWebView2Notification> m_notification;
    ComPtr<ICoreWebView2Deferral> m_question; ///< The page waits for the answer to its confirm().
    Held<ICoreWebView2DownloadOperation> m_download;
    Held<ICoreWebView2Profile8> m_profile;
    AtEnd m_atEnd = AtEnd::RemoveNothing;
    Removal m_removal = Removal::Never;
    ClosesAfter m_closesAfter = ClosesAfter::None;
    Closes m_closes = Closes::AsTheApp;
    int m_heard = 0;     ///< Events that the case is about.
    int m_completed = 0; ///< Navigations.
    std::vector<std::function<void()>> m_later;
    CallbackScope m_scope; ///< Of everything but the page's own handlers.
};

/** One case of K. Parent and child know it by its number in the list. */
struct StopCase
{
    QString words;
    std::function<void(Trial&)> body;
    int limitMs = 20000;
};

std::vector<StopCase> stopCases()
{
    std::vector<StopCase> cases
    {
        { u"control: a child that stops on purpose"_s, [](Trial&) { Diary::ready(); Diary::step("stopping on purpose"); __debugbreak(); } },
        { u"control: a child that hangs"_s, [](Trial&) { Diary::ready(); Diary::step("hanging on purpose"); for (;;) { Sleep(1000); } }, 3000 },
        { u"control: a child that does nothing"_s, [](Trial&) {} },
    };
    const auto add = [&cases](const QString& words, std::function<void(Trial&)> body) { cases.push_back({ words, std::move(body) }); };
    const auto frame = [&add](const QString& words, const Setting& setting, AtEnd atEnd = AtEnd::RemoveBoth)
    { add(u"frame, "_s + words, [setting, atEnd](Trial& trial) { trial.endFrame(setting, atEnd); }); };
    const auto with = [](Setting setting, auto member, auto value) { setting.*member = value; return setting; };

    const QString crash = u"as in the crash"_s;
    frame(crash, InTheCrash);
    frame(crash + u", but shown"_s, with(InTheCrash, &Setting::shown, true));
    frame(crash + u", but never asked over DevTools"_s, with(InTheCrash, &Setting::asked, Asked::Never));
    frame(crash + u", but asked by ExecuteScript in the page and in the frame"_s, with(InTheCrash, &Setting::asked, Asked::ByScripts));
    frame(crash + u", but asked with Runtime.evaluate only"_s, with(InTheCrash, &Setting::asked, Asked::Evaluate));
    frame(crash + u", but asked with Target.setAutoAttach and Runtime.evaluate only"_s, with(InTheCrash, &Setting::asked, Asked::Attach));
    frame(crash + u", but without beforeunload"_s, with(InTheCrash, &Setting::objects, false));
    frame(crash + u", but by DevTools' Page.reload"_s, with(InTheCrash, &Setting::byDevTools, true));
    frame(crash + u", but with Edge's own boxes"_s, with(InTheCrash, &Setting::edgeBoxes, true));

    const QString before = u"as before the crash"_s;
    frame(before, BeforeIt);
    frame(before + u", but hidden"_s, with(BeforeIt, &Setting::shown, false));
    frame(before + u", but never asked"_s, with(BeforeIt, &Setting::asked, Asked::Never));
    frame(before + u", but asked with Runtime.evaluate only"_s, with(BeforeIt, &Setting::asked, Asked::Evaluate));
    frame(before + u", but asked everything over DevTools"_s, with(BeforeIt, &Setting::asked, Asked::Everything));
    // To Edge a script is a click, and after one its own box would hold the page until somebody answers.
    frame(before + u", but with beforeunload and without Edge's own boxes"_s,
          with(with(BeforeIt, &Setting::objects, true), &Setting::edgeBoxes, false));
    frame(before + u", but by Reload()"_s, with(BeforeIt, &Setting::byDevTools, false));
    frame(before + u", but without Edge's own boxes"_s, with(BeforeIt, &Setting::edgeBoxes, false));

    frame(crash + u", but remove_FrameCreated only"_s, InTheCrash, AtEnd::OnlyFrameCreated);
    frame(crash + u", but remove_Destroyed only"_s, InTheCrash, AtEnd::OnlyDestroyed);
    frame(crash + u", but remove_Destroyed before remove_FrameCreated"_s, InTheCrash, AtEnd::RemoveDestroyedFirst);
    frame(crash + u", but both removed on the next turn"_s, InTheCrash, AtEnd::RemoveLater);
    frame(crash + u", but nothing removed and the frame released in its event"_s, InTheCrash, AtEnd::RemoveNothing);
    frame(crash + u", but nothing removed and the frame released on the next turn (the app now)"_s, InTheCrash, AtEnd::ReleaseLater);

    const auto ends = [&add](const QString& words, void (Trial::*end)(Removal))
    {
        const auto one = [&](const QString& how, Removal removal) { add(words + how, [end, removal](Trial& trial) { (trial.*end)(removal); }); };
        one(u", handler removed in that event"_s, Removal::InEvent);
        one(u", handler removed on the next turn"_s, Removal::Later);
        one(u", nothing removed and the object released in that event"_s, Removal::Never);
        one(u", nothing removed and the object released on the next turn (the app now)"_s, Removal::ReleaseLater);
    };
    ends(u"notification closed by its page"_s, &Trial::endNotification);
    ends(u"profile deleted"_s, &Trial::endProfile);
    ends(u"download completed"_s, &Trial::endDownload);

    const auto close = [&add](const QString& words, ClosesAfter event, Closes how = Closes::InEvent)
    { add(words, [event, how](Trial& trial) { trial.closeAfter(event, how); }); };
    close(u"page closed in its WindowCloseRequested"_s, ClosesAfter::WindowCloseRequested);
    close(u"page closed in its NavigationCompleted"_s, ClosesAfter::NavigationCompleted);
    close(u"page closed in the answer to a DevTools command"_s, ClosesAfter::DevToolsAnswer);
    close(u"page closed in the answer to a DevTools command, its handlers left on"_s, ClosesAfter::DevToolsAnswer, Closes::InEventHandlersOn);
    close(u"page closed on the next turn after the answer to a DevTools command (the app now)"_s, ClosesAfter::DevToolsAnswer, Closes::AsTheApp);
    close(u"renderer process gone, page closed in that event"_s, ClosesAfter::RendererGone);
    close(u"renderer process gone, page closed on the next turn (the app now)"_s, ClosesAfter::RendererGone, Closes::AsTheApp);
    close(u"browser process gone, page closed in that event"_s, ClosesAfter::BrowserGone);
    close(u"browser process gone, all handlers removed, notification and question closed and the page with them on the next turn"_s, ClosesAfter::BrowserGone, Closes::Later);
    close(u"browser process gone, no more calls but Close() on the next turn (the app now)"_s, ClosesAfter::BrowserGone, Closes::AsTheApp);
    add(u"page that cannot be made, its environment released in that answer"_s, [](Trial& trial) { trial.failToOpen(true); });
    add(u"page that cannot be made, its environment released on the next turn (the app now)"_s, [](Trial& trial) { trial.failToOpen(false); });
    add(u"page closed right after its Reload() (the app now)"_s, [](Trial& trial) { trial.closeWhileFramesEnd(false); });
    add(u"page closed when the first of its frames has ended (the app now)"_s, [](Trial& trial) { trial.closeWhileFramesEnd(true); });
    add(u"handlers of a page removed after its Close()"_s, [](Trial& trial) { trial.removeAfterClose(false); });
    add(u"handlers of a frame removed after the Close() of its page"_s, [](Trial& trial) { trial.removeAfterClose(true); });
    return cases;
}

/** K, in the child: a single round of a single case. `words`: its number, a folder, and a place on the screen. */
int answerAsChild(const QStringList& words)
{
    const std::vector<StopCase> cases = stopCases();
    const std::size_t number = words.value(0).toUInt();
    if (words.size() != 3 || number >= cases.size() || !Diary::open(words.at(1))) { return 1; }
    Lab lab(QuickPlan, u"K"_s, words.at(1));
    {
        const Apartment apartment;
        Trial trial(lab, words.at(2).toInt());
        cases.at(number).body(trial);
        trial.finish();
    }
    Diary::write("done");
    endNow(0);
    return 0;
}

/** K, in the parent: a child at work. */
class Child
{
public:
    Child(std::size_t number, const StopCase& work, const QString& folder, int place)
        : m_words(work.words), m_folder(folder), m_limitMs(work.limitMs), m_job(CreateJobObjectW(nullptr, nullptr))
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        QDir().mkpath(folder);
        const QString program = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        std::wstring line = (u"\""_s + program + u"\" "_s + ChildSwitch + u' ' + QString::number(number) + u" \""_s + folder + u"\" "_s
                             + QString::number(place)).toStdWString();
        STARTUPINFOW start {};
        start.cb = sizeof(start);
        PROCESS_INFORMATION made {};
        m_clock.start();
        // Not a step before it is in its job, or what it starts would not be.
        if (!CreateProcessW(wide(program), line.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &start, &made))
        {
            return;
        }
        m_process = made.hProcess;
        AssignProcessToJobObject(m_job, m_process);
        ResumeThread(made.hThread);
        CloseHandle(made.hThread);
    }
    ~Child()
    {
        if (m_process) { CloseHandle(m_process); }
        CloseHandle(m_job);
    }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;

    bool isOver() const { return hasEnded() || m_clock.hasExpired(m_limitMs); }

    /** Ends what is left of it, and says what became of it. */
    void settle(Lab& lab)
    {
        const bool ended = hasEnded();
        DWORD exitCode = 0;
        if (ended && m_process) { GetExitCodeProcess(m_process, &exitCode); }
        const qint64 ms = m_clock.elapsed();
        const int left = endAll();

        QString step = u"the start"_s;
        QString place;
        QString nothing;
        QStringList notes;
        bool ready = false;
        bool done = false;
        QFile diary(Diary::pathIn(m_folder));
        if (diary.open(QIODevice::ReadOnly))
        {
            for (const QString& line : QString::fromUtf8(diary.readAll()).split(u'\n', Qt::SkipEmptyParts))
            {
                const QString kind = line.section(u' ', 0, 0);
                const QString words = line.section(u' ', 1);
                if (kind == "step"_L1) { step = words; }
                else if (kind == "crash"_L1) { place = words; }
                else if (kind == "none"_L1) { nothing = words; }
                else if (kind == "note"_L1 && !notes.contains(words)) { notes.append(words); }
                ready = ready || kind == "ready"_L1;
                done = done || kind == "done"_L1;
            }
            diary.close();
        }
        QDir(m_folder).removeRecursively(); // Some 20 MB each.

        if (!m_process) { nothing = u"no child was started"_s; }
        else if (!ended && !ready) { nothing = u"not ready in time, at: "_s + step; }
        const bool stopped = nothing.isEmpty() && ended && !done;
        QString outcome = ended && !stopped ? u"went on"_s
                                            : (ended ? u"stopped, "_s + code(static_cast<HRESULT>(exitCode)) : u"hung"_s) + u", at: "_s + step
                                                  + (place.isEmpty() ? QString() : u", in "_s + place);
        if (!notes.isEmpty()) { outcome += u" ("_s + notes.join(u", "_s) + u')'; }
        if (left > 0) { outcome += u", and %1 processes would not end"_s.arg(left); }
        if (!nothing.isEmpty())
        {
            lab.change(lab.at(u"K"_s, m_words), [&](Case& result) { ++result.stuck; ++result.outcomes[u"no result: "_s + nothing]; });
        }
        else { lab.count(u"K"_s, m_words, stopped, outcome); }
        lab.note(u"stops"_s, u"%1: %2 [%3 ms]"_s.arg(m_words, nothing.isEmpty() ? outcome : u"no result: "_s + nothing).arg(ms));
    }

private:
    bool hasEnded() const { return !m_process || WaitForSingleObject(m_process, 0) == WAIT_OBJECT_0; }

    /** Returns how many are still there after a while. Those would hold the files. */
    int endAll()
    {
        TerminateJobObject(m_job, 1);
        if (m_process) { TerminateProcess(m_process, 1); } // Should it not have got into its job.
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION count {};
        for (int waited = 0; waited < 3000; waited += 10)
        {
            const BOOL known = QueryInformationJobObject(m_job, JobObjectBasicAccountingInformation, &count, sizeof(count), nullptr);
            if (!known || count.ActiveProcesses == 0) { return 0; }
            Sleep(10);
        }
        return static_cast<int>(count.ActiveProcesses);
    }

    const QString m_words;
    const QString m_folder;
    const int m_limitMs;
    const HANDLE m_job;
    HANDLE m_process = nullptr;
    QElapsedTimer m_clock;
};

/** All cases once, then all of them again: when the time is up, each has about the same number of rounds. */
void measureStops(Lab& lab)
{
    constexpr int MostChildren = 4;
    const std::vector<StopCase> cases = stopCases();
    for (const StopCase& one : cases) { lab.at(u"K"_s, one.words); } // Listed in this order, even without a round.
    const std::size_t all = cases.size() * static_cast<std::size_t>(lab.plan().stopRounds);
    std::vector<std::unique_ptr<Child>> children(static_cast<std::size_t>(std::clamp(QThread::idealThreadCount(), 2, MostChildren)));
    QElapsedTimer clock;
    clock.start();
    std::size_t next = 0;
    for (bool busy = true; busy;)
    {
        busy = false;
        for (std::size_t place = 0; place < children.size(); ++place)
        {
            std::unique_ptr<Child>& child = children.at(place);
            if (child && child->isOver()) { child->settle(lab); child.reset(); }
            if (!child && next < all && !clock.hasExpired(lab.plan().stopTime))
            {
                const std::size_t number = next % cases.size();
                child = std::make_unique<Child>(number, cases.at(number), lab.folder(u"stops-%1"_s.arg(next)), static_cast<int>(place));
                ++next;
            }
            busy = busy || child;
        }
        Sleep(20);
    }
    lab.note(u"stops"_s, next < all ? u"out of time after %1 of %2 rounds"_s.arg(next).arg(all)
                                    : u"finished after %1 s"_s.arg(clock.elapsed() / 1000));
}

// --------------------------------------------------------------------------------------------------------------- the run

/** How busy the PC was since the last question. Times measured on a busy one are too long. */
class Load
{
public:
    int percent()
    {
        FILETIME idle {};
        FILETIME kernel {}; // Includes the idle time.
        FILETIME user {};
        GetSystemTimes(&idle, &kernel, &user);
        const quint64 total = number(kernel) + number(user);
        const quint64 calm = number(idle);
        const quint64 passed = total - std::exchange(m_total, total);
        const quint64 rested = calm - std::exchange(m_calm, calm);
        return passed == 0 ? 0 : static_cast<int>(100 - 100 * rested / passed);
    }

private:
    static quint64 number(const FILETIME& time) { return (static_cast<quint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime; }

    quint64 m_total = 0;
    quint64 m_calm = 0;
};

struct Worker
{
    QString name;
    std::atomic<DWORD> thread { 0 };
    std::atomic<bool> done { false };
    std::thread body;
};

class Run
{
public:
    Run(const Plan& plan, const QString& groups) : m_lab(plan, groups) {}

    int go()
    {
        QString problem;
        if (!m_lab.start(&problem)) { m_lab.print(u"The lab cannot start: "_s + problem); return 1; }
        MEMORYSTATUSEX memory {};
        memory.dwLength = sizeof(memory);
        GlobalMemoryStatusEx(&memory);
        m_lab.print(u"WebView2 lab on %1, %2 processors, %3 GB, screen %4 x %5, switches \"%6\"%7"_s.arg(QSysInfo::prettyProductName())
                        .arg(QThread::idealThreadCount()).arg(memory.ullTotalPhys / 1000000000).arg(GetSystemMetrics(SM_CXSCREEN))
                        .arg(GetSystemMetrics(SM_CYSCREEN)).arg(QString::fromWCharArray(AppSwitches),
                                                                m_leash.holds() ? QString() : u" (no job object: leftovers are ended by hand)"_s));
        m_lab.print(u"Questions: "_s + m_lab.groups());
        startLanes();
        startOthers();
        waitForAll();
        if (m_lab.asks('K'))
        {
            if (!m_workers.empty()) { m_lab.printResults(u"INTERIM RESULTS without K, repeated at the end"_s); }
            measureStops(m_lab);
        }
        m_lab.printPictures();
        m_lab.printResults(u"RESULTS"_s);
        if (m_lab.asks('L')) { Changes::explain(m_lab); }
        if (std::ranges::any_of(m_workers, [](const Worker& worker) { return !worker.done; }))
        {
            endLeftovers(0);
            endNow(2);
        }
        for (Worker& worker : m_workers) { worker.body.join(); }
        endLeftovers(15000);
        QElapsedTimer clock;
        clock.start();
        while (!m_lab.removeFolder() && clock.elapsed() < 10000) { Sleep(250); }
        return 0;
    }

private:
    void work(const QString& name, int delayMs, std::function<void()> job)
    {
        Worker& worker = m_workers.emplace_back();
        worker.name = name;
        worker.body = std::thread([this, &worker, delayMs, run = std::move(job)]
        {
            {
                const Apartment apartment;
                worker.thread = GetCurrentThreadId();
                rest(delayMs);
                try { run(); }
                catch (const std::exception& error) { m_lab.note(worker.name, u"ended by an exception: "_s + QString::fromUtf8(error.what())); }
                catch (...) { m_lab.note(worker.name, u"ended by an exception"_s); }
            }
            worker.done = true;
        });
    }

    /** The lanes that need a quiet PC wait until the others have counted down. */
    void lane(const LaneJob& job, int delayMs)
    {
        if (!job.alone) { ++m_lab.sharedLeft; }
        work(job.name, delayMs, [this, job]
        {
            Lane one(m_lab, job);
            one.run();
            if (job.alone) { return; }
            // Its pages stay open until all are done, or the last ones would be alone in their browser process.
            --m_lab.sharedLeft;
            const qint64 left = m_lab.plan().sharedEnd + OthersMs - m_lab.now();
            pump([this] { return m_lab.sharedLeft == 0; }, static_cast<int>(std::max<qint64>(0, left)));
        });
    }

    void startLanes()
    {
        const Plan& plan = m_lab.plan();
        // Each group has a browser process of its own. The first lane starts it, and the others find it running.
        const auto start = [this](LaneJob job, int number, int delayMs)
        {
            job.name += u'-' + QString::number(number + 1);
            job.ways = chosen(m_lab, std::move(job.ways));
            if (!job.ways.empty()) { lane(job, delayMs); }
        };
        for (int number = 0; number < SharedLanes; ++number)
        {
            LaneJob job;
            job.name = job.folder = u"shared"_s;
            job.setting = SharedSetting;
            job.keeper = number == 0;
            job.ways = sharedWays();
            job.first = number * 2;
            job.rotations = plan.sharedRotations;
            job.end = plan.sharedEnd;
            job.watches = m_lab.asks('C') ? plan.watches : 0;
            job.settle = plan.settle;
            start(job, number, number == 0 ? 0 : 10000 + number * 200);
        }
        if (m_lab.asks('A'))
        {
            // What a person has: two apps in one browser process, one of which sleeps and wakes.
            LaneJob job;
            job.name = job.folder = u"pair"_s;
            job.setting = u"one other page open and quiet"_s;
            job.keeper = true;
            job.ways = { closingWays().at(0), closingWays().at(1), { "A", ControlWords, &sameAgain, 5 } };
            job.rotations = plan.pairRotations;
            job.end = plan.sharedEnd;
            job.settle = plan.settle;
            start(job, 0, 2000);
        }
        for (int number = 0; number < LongLanes && m_lab.asks('A'); ++number)
        {
            // As close as possible to the round in which the app's self-test lost its cookie, 13 s after it had been set.
            LaneJob job;
            job.name = u"long"_s;
            job.folder = u"long-%1"_s.arg(number + 1);
            job.setting = u"one other page open and quiet, closed after %1 s"_s.arg(plan.longSettle / 1000);
            job.keeper = true;
            job.ways = { closingWays().at(1) };
            job.rotations = plan.longRotations;
            job.end = plan.sharedEnd;
            job.watches = m_lab.asks('C') ? plan.watches : 0;
            job.settle = plan.longSettle;
            start(job, number, 6000 + number * 6000);
        }
        for (int number = 0; number < SwitchLanes && m_lab.asks('B'); ++number)
        {
            LaneJob job;
            job.name = job.folder = u"switch"_s;
            job.switches = KeepProfilesSwitch;
            job.setting = u"profiles kept by a switch"_s;
            job.baseline = SharedSetting;
            job.keeper = number == 0;
            job.ways = { { "B", AtOnceWords, &atOnce }, { "B", "new page when the renderer process has ended", &afterRenderer },
                         { "B", "new page after 1000 ms", &after<1000> } };
            job.first = number;
            job.rotations = plan.switchRotations;
            job.end = plan.sharedEnd;
            job.settle = plan.settle;
            start(job, number, 4000 + number * 10000);
        }
        for (int number = 0; number < AloneLanes; ++number)
        {
            LaneJob job;
            job.name = u"alone"_s;
            job.folder = u"alone-%1"_s.arg(number + 1);
            job.setting = u"no other page open"_s;
            job.alone = true;
            job.ways = aloneWays();
            job.first = number * 2;
            job.rotations = plan.aloneRotations;
            job.end = plan.aloneEnd;
            job.watches = m_lab.asks('C') ? plan.watches : 0;
            job.settle = plan.settle;
            start(job, number, 20000 + number * 2000);
        }
    }

    void startOthers()
    {
        static constexpr std::array<BoxState, 4> states
        {{
            { Shown::Visible, "boxes-visible", "visible" },
            { Shown::Hidden, "boxes-hidden", "hidden and parked" },
            { Shown::Minimised, "boxes-minimised", "in a minimised window" },
            { Shown::MinimisedAndHidden, "boxes-minimised-hidden", "in a minimised window with IsVisible off" },
        }};
        if (m_lab.asks('D'))
        {
            m_lab.boxesLeft = static_cast<int>(states.size());
            int delay = 8000;
            for (const BoxState& state : states)
            {
                work(QLatin1StringView(state.name), delay, [this, state] { Boxes(m_lab, state).run(); --m_lab.boxesLeft; });
                delay += 1500;
            }
        }
        if (m_lab.asks('B'))
        {
            work(u"cost"_s, 16000, [this] { measureCost(m_lab, u"normal"_s, {}, true); });
            work(u"cost-switch"_s, 18000, [this] { measureCost(m_lab, u"kept-by-switch"_s, KeepProfilesSwitch, false); });
        }
        if (m_lab.asks('E')) { work(u"downloads"_s, 22000, [this] { measureDownloads(m_lab); }); }
        if (m_lab.asks('F')) { work(u"touches"_s, 4000, [this] { Touches(m_lab).run(); }); }
        for (int number = 0; number < ChangeLanes && m_lab.asks('L'); ++number)
        {
            work(u"change-%1"_s.arg(number + 1), number * 1500, [this, number] { Changes(m_lab, number).run(); });
        }
        if (m_lab.asks('J')) { work(u"held"_s, 12000, [this] { measureHeld(m_lab); }); }
        if (m_lab.asks('G')) { work(u"jar-http"_s, 6000, [this] { Jars(m_lab, u"jar-http"_s, false, {}).run(); }); }
        if (!m_lab.asks('G') && !m_lab.asks('M')) { return; }
        if (m_lab.ports().secure == 0) { m_lab.note(u"lab"_s, u"no https server on this PC, so G knows http only, and M nothing"_s); return; }
        // These names exist nowhere, and nobody vouches for the server.
        const QString here = u" --ignore-certificate-errors --host-resolver-rules=\"MAP *.test 127.0.0.1:%1\""_s.arg(m_lab.ports().secure);
        if (m_lab.asks('G')) { work(u"jar-https"_s, 8000, [this, here] { Jars(m_lab, u"jar-https"_s, true, here).run(); }); }
        if (m_lab.asks('M')) { work(u"openings"_s, 0, [this, here] { Openings(m_lab, here).run(); }); }
    }

    void waitForAll()
    {
        constexpr qint64 LastOneMs = 60000;
        qint64 lanesDone = -1;
        qint64 told = 0;
        bool shown = false;
        const bool hasLanes = m_lab.sharedLeft > 0;
        Load load;
        for (;;)
        {
            Sleep(100);
            QStringList left;
            bool lanes = false;
            for (const Worker& worker : m_workers)
            {
                if (worker.done) { continue; }
                left.append(u"%1 (thread %2)"_s.arg(worker.name).arg(worker.thread.load()));
                lanes = lanes || worker.name.startsWith("shared"_L1) || worker.name.startsWith("alone"_L1) || worker.name == "openings"_L1;
            }
            if (left.isEmpty()) { return; }
            const qint64 now = m_lab.now();
            if (lanes) { lanesDone = -1; }
            else if (lanesDone < 0) { lanesDone = now; }
            if (now - told > 60000) { told = now; m_lab.note(u"lab"_s, u"processors %1 % busy; still at work: %2"_s.arg(load.percent()).arg(left.join(u", "_s))); }
            // Most of what matters is known by now, and a crash later on may not take it away.
            if (!shown && ((hasLanes && m_lab.sharedLeft == 0) || now > m_lab.plan().sharedEnd + OthersMs))
            {
                shown = true;
                m_lab.printResults(u"INTERIM RESULTS, repeated at the end"_s);
            }
            // One that hangs in a call to Edge may not keep the rest waiting until the very end.
            if (now > m_lab.plan().limit || (lanesDone >= 0 && now - lanesDone > LastOneMs && now > m_lab.plan().boxEnd + LastOneMs))
            {
                m_lab.note(u"lab"_s, u"HUNG and left behind: "_s + left.join(u", "_s));
                return;
            }
        }
    }

    /** A browser process normally ends a moment after its last page. Those that need more than `ms` in all are ended. */
    void endLeftovers(int ms)
    {
        QElapsedTimer clock;
        clock.start();
        int ended = 0;
        for (const DWORD browser : m_lab.browsers())
        {
            for (const DWORD id : treeOf(browser))
            {
                const Process process(id, SYNCHRONIZE | PROCESS_TERMINATE);
                if (!process.get() || !isEdge(id) || process.ended(static_cast<DWORD>(std::max<qint64>(0, ms - clock.elapsed())))) { continue; }
                TerminateProcess(process.get(), 1);
                ++ended;
            }
        }
        m_lab.print(u"  Edge processes that had to be ended: %1. Finished after %2 s."_s.arg(ended).arg(m_lab.now() / 1000));
    }

    static bool isEdge(DWORD id)
    {
        const Process process(id, PROCESS_QUERY_LIMITED_INFORMATION);
        std::array<wchar_t, 1024> path {};
        DWORD size = static_cast<DWORD>(path.size());
        return process.get() && QueryFullProcessImageNameW(process.get(), 0, path.data(), &size) &&
               QString::fromWCharArray(path.data()).endsWith("msedgewebview2.exe"_L1, Qt::CaseInsensitive);
    }

    const Leash m_leash;
    Lab m_lab;
    std::deque<Worker> m_workers; ///< A deque, because threads keep the address of theirs.
};

} // namespace

} // namespace hub::webview2

int main(int argc, char** argv)
{
    using namespace hub::webview2;
    QCoreApplication app(argc, argv);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX); // Nobody is there to close a box about a crash.
    if (app.arguments().value(1) == ChildSwitch) { return answerAsChild(app.arguments().sliced(2)); }
    constexpr auto Known = "ABCDEFGHIJKLM"_L1;
    constexpr auto Usual = "FGHIJ"_L1;
    constexpr auto Short = "FGHIJKLM"_L1;
    QString groups;
    bool quick = false;
    for (const QString& word : app.arguments().sliced(1))
    {
        if (word == "--quick"_L1) { quick = true; continue; }
        if (word.compare("all"_L1, Qt::CaseInsensitive) == 0) { groups = Known; continue; }
        for (const QChar letter : word.toUpper())
        {
            if (Known.contains(letter)) { groups += letter; }
            else if (letter.isLetterOrNumber() || letter == u'-')
            {
                std::printf("Usage: webview2_lab [letters of the questions, A to M, or all] [--quick]\n");
                return 1;
            }
        }
    }
    if (groups.isEmpty()) { groups = Usual; }
    const bool isShort = std::ranges::all_of(groups, [&](QChar letter) { return Short.contains(letter); });

    const CrashGuard guard;
    timeBeginPeriod(1); // Or every short wait takes 16 ms.
    const int result = Run(quick ? QuickPlan : isShort ? ShortPlan : FullPlan, groups).go();
    timeEndPeriod(1);
    endNow(result);
    return result;
}
