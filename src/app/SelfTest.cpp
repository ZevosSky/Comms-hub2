/**
 * @file SelfTest.cpp
 * @brief The self-test: a loopback web server, pages that do as they are told and report back, and the checks.
 *
 * The app under test is a complete HubApp with two apps at the same address. The pages ask the server for their next
 * command and report over HTTP, so nothing has to be injected into them and both engines run the same test.
 * A third app is there so that the other two can sleep at once, and a fourth has an https address with a certificate that
 * has to be refused. On Windows another program takes the cookies of a fifth. Gmail and Calendar are sent to the same server,
 * because they share a profile. Another program that would like to have what is in the folder is this one once more: see
 * SelfTestGuest.h.
 *
 * A sign-in counts as kept only when the cookies come with the page's very first request. A server that misses them there
 * answers with its sign-in page, even if the engine finds them a moment later.
 *
 * With encrypted sign-ins it turns that on before the first start of the app, and off and on again at the end. No keyring is asked: the key
 * lies in the temporary folder. On Windows a profile is encrypted once its app has slept for a while, which is short for the last checks. To
 * end the program by force while it does that, this one starts itself once more: see workAndEnd().
 *
 * A page that owes an answer: silenceOf() says what can be told from outside, and the page itself names the storage that keeps it waiting or
 * refuses. COMMSHUB_SELF_TEST_WAKINGS=200 lets an app with something in every storage wake so many times, or as often as there is time for:
 * see storesAndWakes().
 *
 * If a page misses something, the lines before the FAIL say what it has instead and what lies on the disk: see SelfTestStorage.h. The lines
 * after it say whether the same app keeps what it stores the next time. Each app counts its sign-ins, and theirs are the only values it ever has.
 *
 * COMMSHUB_SELF_TEST_STORAGE=mended or =unmended does something else, for the lab: see losesNothing().
 */
#include "app/SelfTest.h"

#include "app/HubApp.h"
#include "app/ProfileVault.h"
#include "app/SelfTestStorage.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "core/Version.h"
#include "engine/common/BrowserLife.h"
#include "engine/common/StorageLogs.h"
#include "platform/OwnMemory.h"
#include "vault/VaultMount.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QLoggingCategory>
#include <QMouseEvent>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
// After it, which it needs.
#include <tlhelp32.h>
#else
#include <csignal>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int StepMs = 30000;      ///< The longest any single step may take. A page has needed 10 s on a slow machine.
constexpr int StillMs = 10000;     ///< A page that says nothing for this long stands still.
constexpr int RunMs = 290000;      ///< Steps stop waiting after this. Linux needs half a minute, a busy PC with Windows several times that.
constexpr int TurnMs = 20;         ///< Between two looks whether something has happened.
constexpr int AnswerMs = 3000;     ///< How long to ask for a page's processes when there may be none.
constexpr int WatchdogMs = 300000; ///< The process is ended from another thread after this, whatever hangs.
constexpr int LastRoundMs = RunMs - 110000; ///< No waking for the lab after this. What follows one that fails takes time, and so do the next checks.
constexpr int LastTryMs = RunMs - 75000;    ///< And nothing more is tried on a page that has failed.
constexpr int Cycles = 10;
constexpr int Wakings = 10;
constexpr int DoubleWakings = 5;
constexpr int SharedWakings = 2;
constexpr int Restarts = 3;
constexpr int BackMs = 3000;       ///< For session cookies that Edge drops while a page is open. The program notices, but a second later.
constexpr int StaleMs = 2500;      ///< What is known of Edge's processes is never older, see Runtime::refreshProcesses().
constexpr int BusyMs = 700;        ///< Long enough for an engine to read a short answer and to say all that it has to say about it.
constexpr int ThinkMs = 500;       ///< Somebody reads a question.
constexpr int CopyMs = 500;        ///< For Edge to hand out the cookies of a profile.
constexpr int PutAwayMs = 500;     ///< Until an app that sleeps is encrypted, and really ten minutes.
[[maybe_unused]] constexpr std::chrono::seconds EncryptAll(20);
[[maybe_unused]] constexpr int LastMomentsMs = 2000; ///< Once a page waits. Time for it to be asked for too early. Edge gives up after 5 s.
constexpr int EndedInTheMiddle = 77;
constexpr int OnceMoreMs = RunMs - 45000;  ///< After this nothing more is tried with an app that has lost something.
constexpr int LastLossMs = RunMs - 100000; ///< No round of losesNothing() begins after this. What follows a loss takes time.
constexpr QLatin1StringView EndedWhileWriting("ended while it wrote"); ///< In what beginNewLogs() notes,
constexpr QLatin1StringView HalfIsOff("half a record is taken off");  ///< and only if that was half a record, and there is none any more.
constexpr char WorkVariable[] = "COMMSHUB_SELF_TEST_WORK"; ///< See workAndEnd().
constexpr char StorageVariable[] = "COMMSHUB_SELF_TEST_STORAGE"; ///< See losesNothing().
constexpr int MaxRequestBytes = 32 * 1024;
constexpr int MaxSockets = 64;
#ifdef Q_OS_WIN
constexpr bool OnWindows = true;
#else
constexpr bool OnWindows = false;
#endif
constexpr int Rebuildings = OnWindows ? 6 : 1; ///< With a pop-out open. Edge once dropped the session cookies in one of two.

constexpr char DownloadBytes[] = "Comms Hub self-test download\n";

/** Asks for commands until the server goes away. `app` tells the two apps apart; everything else about them is equal. */
constexpr char PageHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Self-test</title>
<textarea id="editor" aria-label="Message"></textarea>
<iframe src="/frame" title="A page inside the page"></iframe>
<script>
"use strict";
const app = new URLSearchParams(location.search).get("app");
const editor = document.getElementById("editor");
const allowed = Notification.permission; // As pages read it: once, while they load.
const database = () => new Promise((done, failed) => {
    const opening = indexedDB.open("hub", 1);
    opening.onupgradeneeded = () => opening.result.createObjectStore("kept");
    opening.onsuccess = () => done(opening.result);
    opening.onerror = () => failed(opening.error);
});
// A store that never answers keeps the page from saying anything. So nobody waits for one for ever, and what is missing has a name.
const inTime = (what, work) => Promise.race([work, new Promise((done, failed) => setTimeout(() => failed("no answer when " + what), 9000))]);
const row = async () => {
    const base = await inTime("opening IndexedDB", database());
    const value = await inTime("reading IndexedDB", new Promise((done, failed) => {
        const asked = base.transaction("kept").objectStore("kept").get("value");
        asked.onsuccess = () => done(asked.result);
        asked.onerror = () => failed(asked.error);
    }));
    base.close();
    return value;
};
const copy = async () => {
    const found = await inTime("asking Cache Storage", caches.match("/kept"));
    return found ? inTime("reading from Cache Storage", found.text()) : "";
};
const worker = async () => (await inTime("asking for the service worker", navigator.serviceWorker.getRegistration()))?.active ? "worker" : "";
const told = (work) => work().catch((error) => "(" + error + ")");
const kept = async () => [await told(row), await told(copy), await told(worker)].join("|"); // One by one, as most pages do it.
const report = (key, value) => fetch("/report?" + new URLSearchParams({ app, key, value }), { cache: "no-store" });
const stored = () => localStorage.getItem("hub") ?? ""; // The server adds the cookies: it sees more of them than a page.
// Another host, and so another site, as the one that signs somebody in often is.
const beside = (path, more) => fetch(location.origin.replace("127.0.0.1", "localhost") + path + "?" + new URLSearchParams({ app, value: stored(), ...more }),
                                     { mode: "no-cors", credentials: "include", cache: "no-store" });
const object = (event) => event.preventDefault();
const follow = (href, download) => {
    const link = document.createElement("a");
    link.href = href;
    if (download) { link.download = ""; }
    document.body.append(link);
    link.click();
    link.remove();
};
const commands = {
    ping: () => report("ping", "pong"),
    session: () => report("session", stored()),
    signIn: async () => {
        // Another one each time: what is left of an earlier one must not pass for it.
        const value = app + "." + Math.random().toString(36).slice(2);
        document.cookie = "hub=" + value + "; Max-Age=3600; Path=/; SameSite=Lax";
        await fetch("/sign-in?" + new URLSearchParams({ app, value }), { cache: "no-store" });
        localStorage.setItem("hub", value);
        report("signedIn", stored());
    },
    storeOnce: () => {
        localStorage.setItem("once", app + "." + Math.random().toString(36).slice(2));
        commands.once();
    },
    once: () => report("once", localStorage.getItem("once") ?? "nothing"),
    store: async () => {
        const base = await inTime("opening IndexedDB", database());
        await inTime("writing to IndexedDB", new Promise((done, failed) => {
            const change = base.transaction("kept", "readwrite");
            change.objectStore("kept").put(stored(), "value");
            change.oncomplete = done;
            change.onabort = () => failed(change.error);
        }));
        base.close();
        const cache = await inTime("opening Cache Storage", caches.open("hub"));
        await inTime("writing to Cache Storage", cache.put("/kept", new Response(stored())));
        await inTime("registering the service worker", navigator.serviceWorker.register("/worker.js"));
        await inTime("waiting for the service worker", navigator.serviceWorker.ready);
        await report("kept", await kept());
    },
    kept: async () => { await report("kept", await kept()); }, // Awaited, or nobody hears of an answer that did not arrive.
    empty: async () => {
        for (const one of await inTime("asking for the service workers", navigator.serviceWorker.getRegistrations())) {
            await inTime("giving up the service worker", one.unregister());
        }
        await inTime("emptying Cache Storage", caches.delete("hub"));
        await inTime("deleting IndexedDB", new Promise((done, failed) => {
            const going = indexedDB.deleteDatabase("hub");
            going.onsuccess = done;
            going.onerror = () => failed(going.error);
        }));
        await report("empty", "done");
    },
    signInBeside: async () => {
        await beside("/sign-in", {});
        beside("/report", { key: "beside" });
    },
    seeBeside: () => beside("/report", { key: "beside" }),
    draft: () => {
        editor.focus();
        report("draft", String(document.execCommand("insertText", false, "An unsent message")));
    },
    veto: () => {
        editor.value = "";
        addEventListener("beforeunload", object);
        report("veto", "armed");
    },
    agree: () => {
        removeEventListener("beforeunload", object);
        report("agree", "gone");
    },
    frames: async () => {
        // Frames in frames. Some go again, the others end with the page.
        const made = [];
        for (let count = 0; count < 3; ++count) {
            const frame = document.createElement("iframe");
            frame.srcdoc = "<iframe src='/frame'></iframe>";
            await new Promise((done) => {
                frame.onload = done;
                document.body.append(frame);
            });
            made.push(frame);
        }
        made.pop();
        for (const frame of made) { frame.remove(); }
        report("frames", String(window.frames.length));
    },
    alert: () => {
        alert("Self-test");
        report("answer", "nothing");
    },
    confirm: () => report("answer", String(confirm("Self-test"))),
    prompt: () => report("answer", String(prompt("Self-test", "suggested"))),
    stranger: () => new Promise((done) => {
        const frame = document.createElement("iframe");
        addEventListener("message", (event) => {
            if (event.source === frame.contentWindow) { frame.remove(); done(); }
        });
        frame.src = location.origin.replace("127.0.0.1", "localhost") + "/stranger?app=" + app;
        document.body.append(frame);
    }),
    leave: () => { location.reload(); },
    private: () => { location.href = "/private?app=" + app; },
    order: () => {
        const form = document.createElement("form");
        form.method = "post";
        form.innerHTML = "<input name='order' value='1'>";
        document.body.append(form);
        form.submit();
    },
    hang: () => {
        report("hang", "now"); // Not awaited: whoever hears it may count on a page that hangs already.
        for (;;) {}
    },
    touched: () => report("touched", [window, frames[0]].map((one) => one.navigator.userActivation.hasBeenActive).join(" ")),
    popup: () => {
        const popup = window.open("/popup?app=" + app, "_blank", "width=420,height=320");
        report("popup", popup ? "opened" : "refused");
    },
    allowed: () => report("allowed", allowed),
    permit: async () => { report("permission", await Notification.requestPermission()); },
    notify: () => { window.sample = new Notification("Self-test", { body: "Sample" }); },
    unnotify: () => {
        window.sample.close();
        report("unnotify", "closed");
    },
    mail: () => { location.href = "mailto:self-test@example.invalid"; },
    elsewhere: () => { window.open("https://example.invalid/page", "_blank"); },
    download: () => follow("/file", true),
    nearby: () => {
        const frame = document.createElement("iframe");
        frame.src = "/public"; // What it finds out comes as a message.
        document.body.append(frame);
    },
    drop: () => {
        const frame = document.createElement("iframe");
        frame.src = location.origin.replace("127.0.0.1", "localhost") + "/drop";
        document.body.append(frame);
    }
};
addEventListener("message", (event) => {
    if (event.origin === location.origin && typeof event.data === "string") { report("message", event.data); }
});
(async () => {
    await report("loaded", stored());
    let trouble = ""; // What went wrong since the last request. Who waits for an answer would never hear of it.
    for (let failures = 0; failures < 50;) {
        let name = "next";
        try {
            const reply = await fetch("/next?" + new URLSearchParams({ app, trouble }), { cache: "no-store" });
            trouble = "";
            name = await reply.text();
            if (Object.hasOwn(commands, name)) { await commands[name](); }
            failures = 0;
        } catch (error) {
            trouble = name + ": " + error;
            ++failures;
            await new Promise((resolve) => setTimeout(resolve, 100));
        }
    }
})();
</script>
)html";

constexpr char PopupHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Self-test pop-out</title>
<script>
"use strict";
if (window.opener) {
    window.opener.postMessage("pop-out " + document.cookie, location.origin);
    const app = new URLSearchParams(location.search).get("app");
    const report = (value) => fetch("/report?" + new URLSearchParams({ app, key: "location", value }), { cache: "no-store" });
    // Asked from here because engines keep this question back while a page is not visible.
    navigator.geolocation.getCurrentPosition(() => report("granted"), (error) => report("error " + error.code));
    fetch("/wait?app=" + app, { cache: "no-store" }).then(() => window.close(), () => {});
}
</script>
)html";

/** Only for who has typed a name and a password into the box that its server makes the program show. */
constexpr char PrivateHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Self-test private</title>
<script>
"use strict";
const app = new URLSearchParams(location.search).get("app");
fetch("/report?" + new URLSearchParams({ app, key: "private", value: "in" }), { cache: "no-store" }).finally(() => location.replace("/app?app=" + app));
</script>
)html";

/** What the same server sends with its question, for who does not answer it. */
constexpr char RefusedHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Self-test refused</title>
<script>
"use strict";
const app = new URLSearchParams(location.search).get("app");
fetch("/report?" + new URLSearchParams({ app, key: "private", value: "out" }), { cache: "no-store" });
</script>
)html";

/** Another host, and so another site. It wants what is typed to go to itself. */
constexpr char StrangerHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Self-test stranger</title>
<script>
"use strict";
const app = new URLSearchParams(location.search).get("app");
const value = String(prompt("Your password?", "suggested"));
fetch("/report?" + new URLSearchParams({ app, key: "stranger", value }), { cache: "no-store" }).finally(() => parent.postMessage("done", "*"));
</script>
)html";

/** Treated as a page from the internet, because the server says so. It wants something from this computer. */
constexpr char PublicHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Self-test public</title>
<script>
"use strict";
fetch(location.origin.replace("127.0.0.1", "localhost") + "/nearby", { mode: "no-cors", cache: "no-store" })
    .then(() => parent.postMessage("reached", location.origin), () => parent.postMessage("refused", location.origin));
</script>
)html";

/** From another site as well. It saves one file after another. */
constexpr char DropHtml[] = R"html(<!doctype html>
<meta charset="utf-8">
<title>Self-test drop</title>
<script>
"use strict";
let count = 0;
const next = setInterval(() => {
    const link = document.createElement("a");
    link.href = "/file";
    link.download = "";
    document.body.append(link);
    link.click();
    if (++count === 3) { clearInterval(next); }
}, 300);
</script>
)html";

constexpr char FrameHtml[] = "<!doctype html>\n<meta charset=\"utf-8\">\n<title>Self-test frame</title>\n";

/** The identity of the https server below, made for this test: nobody vouches for it, so its key need not be a secret. */
constexpr char CertificateDer[] =
    "MIIBojCCAUegAwIBAgIUOigmH/VyhAELvWjMjP/zrEx9j1gwCgYIKoZIzj0EAwIwHjEcMBoGA1UEAwwTQ29tbXMgSHViIHNlbGYtdGVzdDAgFw"
    "0yNjEyMjcwOTQzMzNaGA8yMTI2MTIwMzA5NDMzM1owHjEcMBoGA1UEAwwTQ29tbXMgSHViIHNlbGYtdGVzdDBZMBMGByqGSM49AgEGCCqGSM49"
    "AwEHA0IABGW9l6FGMjy+oE1IeJiH/zhUiPOw6lpUr6DImig0d+mHJaaqUDz019oLiV2mrp6jARG1YCoxE5Tb/fsIWzFUXxGjYTBfMB0GA1UdDg"
    "QWBBRSr+JqBtS9M4jOOc7DDNGvSG5O8TAfBgNVHSMEGDAWgBRSr+JqBtS9M4jOOc7DDNGvSG5O8TAPBgNVHREECDAGhwR/AAABMAwGA1UdEwEB"
    "/wQCMAAwCgYIKoZIzj0EAwIDSQAwRgIhAJYgJSNn/V+pf9IaVAtlLlOF4+/7u/jh/a2rFEUU9D0EAiEAxaVgIqXwmjCGqRyINz7ctuowkfTdXe"
    "pmqHb0WolFFdw=";
constexpr char KeyDer[] =
    "MHcCAQEEIA1EnlakII67TG9QXh76CncXxHd46XHs9MiEK6O6fN+woAoGCCqGSM49AwEHoUQDQgAEZb2XoUYyPL6gTUh4mIf/OFSI87DqWlSvoM"
    "iaKDR36YclpqpQPPTX2guJXaaunqMBEbVgKjETlNv9+whbMVRfEQ==";

/** Just enough HTTP for the pages above. Listens on 127.0.0.1 only, for as long as the test runs. */
class PageServer : public QObject
{
public:
    PageServer()
    {
        m_server.setMaxPendingConnections(MaxSockets);
        connect(&m_server, &QTcpServer::newConnection, this, [this]()
        {
            while (QTcpSocket* socket = m_server.nextPendingConnection()) { serve(socket); }
        });
    }

    ~PageServer() override
    {
        // Sockets are children of the server and tell nobody any more.
        for (QTcpSocket* socket : m_server.findChildren<QTcpSocket*>()) { socket->disconnect(this); }
    }

    bool listen() { return m_server.listen(QHostAddress::LocalHost); }
    QUrl address(const QString& app) const
    {
        return QUrl(u"http://127.0.0.1:%1/app?app=%2"_s.arg(QString::number(m_server.serverPort()), app));
    }

    /** What a page said under a name, taken out so that the next wait needs a new answer. */
    std::optional<QString> take(const QString& app, const QString& key)
    {
        const auto known = m_reports.constFind(app + u'.' + key);
        if (known == m_reports.cend()) { return std::nullopt; }
        const QString value = *known;
        m_reports.erase(known);
        return value;
    }

    /** Hands `command` to the page's open request, or keeps it for its next one. */
    void tell(const QString& app, const QByteArray& command)
    {
        m_commands[app].append(command);
        deliver(app);
    }

    void forget(const QString& app)                 ///< Its page is gone, or is going.
    {
        m_commands.remove(app);
        m_waiting.remove(app);
        m_talks.remove(app);
    }
    int visits(const QString& app) const { return m_visits.value(app); }
    int orders() const { return m_orders; }

    /** What was heard of an app's pages last, and what they were told: for a page that owes an answer. */
    QString lastOf(const QString& app) const
    {
        const Talk talk = m_talks.value(app);
        QStringList words { u"it has asked for nothing"_s };
        if (talk.asked.isValid()) { words = { u"its last request was %1, %2 ms ago"_s.arg(talk.request).arg(talk.asked.elapsed()) }; }
        if (talk.handed.isValid()) { words.append(u"\"%1\" was handed to it %2 ms ago"_s.arg(talk.command).arg(talk.handed.elapsed())); }
        if (talk.isLoadedAnew) { words.append(u"and it was loaded anew after that"_s); }
        if (const qsizetype left = m_commands.value(app).size(); left > 0) { words.append(u"%1 commands were not fetched"_s.arg(left)); }
        if (!talk.trouble.isEmpty()) { words.append(u"it says \"%1\""_s.arg(talk.trouble)); }
        return words.join(u", "_s);
    }

    void releasePopup(const QString& app)
    {
        if (const QPointer<QTcpSocket> socket = m_popups.take(app)) { reply(*socket, "text/plain", "close"); }
    }

private:
    struct Talk
    {
        QString request;
        QElapsedTimer asked;
        QString command;
        QElapsedTimer handed;
        QString trouble;                           ///< The page's own words for what has gone wrong since.
        bool isLoadedAnew = false;                 ///< Since the command was handed to it, which is gone with the page before.
    };

    /** URLSearchParams writes a space as "+". */
    static QString valueIn(const QUrlQuery& query, const QString& name)
    {
        return QUrl::fromPercentEncoding(query.queryItemValue(name, QUrl::FullyEncoded).replace(u'+', u' ').toUtf8());
    }

    void serve(QTcpSocket* socket)
    {
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]()
        {
            if (socket->bytesAvailable() > MaxRequestBytes) { socket->abort(); return; }
            // The whole head has to be there. Only an order has a body, and that comes last.
            const QByteArray request = socket->peek(MaxRequestBytes);
            const bool isOrder = request.startsWith("POST ");
            if (!(isOrder ? request.endsWith("\r\n\r\norder=1") : request.contains("\r\n\r\n"))) { return; }
            if (isOrder) { ++m_orders; }
            const QList<QByteArray> line = socket->readLine().split(' ');
            QByteArray cookies;
            bool isSignedIn = false;
            while (socket->canReadLine())
            {
                const QByteArray header = socket->readLine();
                if (header.toLower().startsWith("cookie:")) { cookies = header.mid(7).trimmed(); }
                if (header.toLower().startsWith("authorization:")) { isSignedIn = header.mid(14).trimmed() == "Basic " + QByteArray("ann:secret").toBase64(); }
            }
            socket->readAll();
            if (line.size() == 3 && (isOrder || line.at(0) == "GET")) { answer(*socket, QUrl::fromEncoded(line.at(1)), QString::fromLatin1(cookies), isSignedIn); }
            else { socket->abort(); }
        });
    }

    void answer(QTcpSocket& socket, const QUrl& target, const QString& cookies, bool isSignedIn)
    {
        const QUrlQuery query(target);
        const QString app = query.queryItemValue(u"app"_s);
        const QString path = target.path();
        if (!app.isEmpty())
        {
            Talk& talk = m_talks[app];
            talk.request = path == "/report"_L1 ? path + u" of "_s + query.queryItemValue(u"key"_s) : path;
            talk.asked.start();
            if (const QString trouble = valueIn(query, u"trouble"_s); !trouble.isEmpty()) { talk.trouble = trouble; }
            if (path == "/app"_L1) { talk.isLoadedAnew = talk.handed.isValid(); }
        }
        if (path == "/app"_L1)
        {
            m_firstCookies.insert(app, cookies);
            ++m_visits[app];
            reply(socket, "text/html", PageHtml);
        }
        else if (path == "/frame"_L1) { reply(socket, "text/html", FrameHtml); }
        else if (path == "/stranger"_L1) { reply(socket, "text/html", StrangerHtml); }
        else if (path == "/drop"_L1) { reply(socket, "text/html", DropHtml); }
        else if (path == "/public"_L1) { reply(socket, "text/html", PublicHtml, "Content-Security-Policy: treat-as-public-address\r\n"); }
        else if (path == "/private"_L1)
        {
            if (isSignedIn) { reply(socket, "text/html", PrivateHtml); }
            else
            {
                reply(socket, "text/html", RefusedHtml, "WWW-Authenticate: Basic realm=\"self-test\"\r\n", "401 Unauthorized");
                socket.flush();
                // As on a busy PC: what the engine makes of it, the question and all the rest, reaches the program at once.
                std::this_thread::sleep_for(std::chrono::milliseconds(BusyMs));
            }
        }
        else if (path == "/sign-in"_L1)
        {
            // Without an end, as many a server does it: such a cookie is gone when the browser ends, and not a moment before.
            const QByteArray value = query.queryItemValue(u"value"_s).toLatin1();
            reply(socket, "text/plain", "ok", "Set-Cookie: visit=" + value + "; Path=/; SameSite=Lax; HttpOnly\r\n"
                                              "Set-Cookie: __Host-visit=" + value + "; Path=/; SameSite=None; Secure; HttpOnly\r\n"
                                              "Set-Cookie: __Host-part=" + value + "; Path=/; SameSite=None; Secure; HttpOnly; Partitioned\r\n");
        }
        else if (path == "/popup"_L1)
        {
            m_reports.insert(app + u".popupHad"_s, cookies);
            reply(socket, "text/html", PopupHtml);
        }
        else if (path == "/report"_L1)
        {
            const QString key = query.queryItemValue(u"key"_s);
            QString value = valueIn(query, u"value"_s);
            // These are about the sign-in. The first one says what the page itself was asked for with, not this report.
            if (key == "loaded"_L1)
            {
                m_waiting.remove(app);              // The page before a reload asked once more on its way out. It would take the next command along.
                value.prepend(m_firstCookies.value(app) + u'|');
            }
            else if (key == "session"_L1 || key == "signedIn"_L1 || key == "beside"_L1) { value.prepend(cookies + u'|'); }
            m_reports.insert(app + u'.' + key, value);
            reply(socket, "text/plain", "ok");
        }
        else if (path == "/next"_L1)
        {
            m_waiting.insert(app, &socket);
            deliver(app);
        }
        else if (path == "/worker.js"_L1) { reply(socket, "text/javascript", "addEventListener('message', () => {});\n"); }
        else if (path == "/wait"_L1) { m_popups.insert(app, &socket); }
        else if (path == "/file"_L1)
        {
            // A name that tries to climb out of the folder.
            reply(socket, "application/octet-stream", DownloadBytes, "Content-Disposition: attachment; filename=\"../../self-test.txt\"\r\n");
        }
        else { reply(socket, "text/plain", {}, {}, "404 Not Found"); }
    }

    void deliver(const QString& app)
    {
        const QPointer<QTcpSocket> socket = m_waiting.value(app);
        QList<QByteArray>& commands = m_commands[app];
        if (!socket || socket->state() != QAbstractSocket::ConnectedState || commands.isEmpty()) { return; }
        m_waiting.remove(app);
        const QByteArray command = commands.takeFirst();
        Talk& talk = m_talks[app];
        talk.command = QString::fromLatin1(command);
        talk.handed.start();
        talk.trouble.clear();
        talk.isLoadedAnew = false;
        reply(*socket, "text/plain", command);
    }

    static void reply(QTcpSocket& socket, const QByteArray& type, const QByteArray& body, const QByteArray& headers = {},
                      const QByteArray& status = "200 OK")
    {
        socket.write("HTTP/1.1 " + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size())
                     + "\r\nCache-Control: no-store\r\nConnection: close\r\n" + headers + "\r\n" + body);
        socket.disconnectFromHost();
    }

    QTcpServer m_server;
    QHash<QString, QString> m_reports;             ///< "app.key": the last value. The pages know a dozen keys.
    QHash<QString, QString> m_firstCookies;        ///< What came with the last request for the app's page.
    QHash<QString, QList<QByteArray>> m_commands;
    QHash<QString, QPointer<QTcpSocket>> m_waiting;
    QHash<QString, QPointer<QTcpSocket>> m_popups;
    QHash<QString, Talk> m_talks;
    QHash<QString, int> m_visits;                  ///< How often the app's page was asked for.
    int m_orders = 0;                              ///< How often a form was sent.
};

/** An https address on 127.0.0.1 with a certificate that must not be accepted. Only counts what happens to it. */
class UntrustedServer : public QObject
{
public:
    UntrustedServer()
    {
        QSslConfiguration identity = QSslConfiguration::defaultConfiguration();
        identity.setLocalCertificate(QSslCertificate(QByteArray::fromBase64(CertificateDer), QSsl::Der));
        identity.setPrivateKey(QSslKey(QByteArray::fromBase64(KeyDer), QSsl::Ec, QSsl::Der));
        m_server.setSslConfiguration(identity);
        connect(&m_server, &QSslServer::startedEncryptionHandshake, this, [this]() { m_visited = true; });
        connect(&m_server, &QTcpServer::pendingConnectionAvailable, this, [this]()
        {
            while (QTcpSocket* socket = m_server.nextPendingConnection())
            {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this]() { m_trusted = true; });
            }
        });
    }

    bool listen() { return QSslSocket::supportsSsl() && m_server.listen(QHostAddress::LocalHost); }
    QUrl address() const { return QUrl(u"https://127.0.0.1:%1/"_s.arg(m_server.serverPort())); }
    bool visited() const { return m_visited; }
    bool trusted() const { return m_trusted; } ///< Somebody sent a request in spite of the certificate.

private:
    QSslServer m_server;
    bool m_visited = false;
    bool m_trusted = false;
};

/** Ends the process when the test hangs, for example inside the engine. */
class Watchdog
{
public:
    Watchdog() : m_thread([this]() { run(); }) {}
    ~Watchdog()
    {
        {
            const std::lock_guard lock(m_mutex);
            m_done = true;
        }
        m_wake.notify_all();
        m_thread.join();
    }
    Watchdog(const Watchdog&) = delete;
    Watchdog& operator=(const Watchdog&) = delete;

private:
    void run()
    {
        std::unique_lock lock(m_mutex);
        if (m_wake.wait_for(lock, std::chrono::milliseconds(WatchdogMs), [this]() { return m_done; })) { return; }
        std::fputs("FAIL  the self-test stopped responding and was ended\n", stdout);
        std::fflush(stdout);
        std::_Exit(3);
    }

    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_done = false;
    std::thread m_thread; ///< Last: it uses the members above.
};

bool isRunning(qint64 pid)
{
#ifdef Q_OS_WIN
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process) { return GetLastError() == ERROR_ACCESS_DENIED; }
    const bool running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return running;
#else
    QFile stat(u"/proc/%1/stat"_s.arg(pid));
    if (!stat.open(QIODevice::ReadOnly)) { return false; }
    // "pid (name) state ...": a zombie holds no memory, only its exit code.
    const QByteArray line = stat.readAll();
    return line.mid(line.lastIndexOf(')') + 2, 1) != "Z";
#endif
}

/** When it began, in the system's own count, or 0. Its number may belong to another program by now: Windows is quick to give them out again. */
quint64 startOf(qint64 pid)
{
#ifdef Q_OS_WIN
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!process) { return 0; }
    FILETIME began {}, ended {}, inside {}, outside {};
    const bool known = GetProcessTimes(process, &began, &ended, &inside, &outside) != FALSE;
    CloseHandle(process);
    return known ? (static_cast<quint64>(began.dwHighDateTime) << 32) | began.dwLowDateTime : 0;
#else
    QFile stat(u"/proc/%1/stat"_s.arg(pid));
    if (!stat.open(QIODevice::ReadOnly)) { return 0; }
    const QByteArray line = stat.readAll();
    return line.mid(line.lastIndexOf(')') + 2).split(' ').value(19).toULongLong(); // The 22nd of all.
#endif
}

#ifdef Q_OS_WIN
/** In the file that tells the next browser what to open by itself. It has the key of all cookies, so it is not written anew from what was read. */
bool callLastUsed(const QString& path, const QString& profile)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite)) { return false; }
    QByteArray text = file.readAll();
    const auto group = [&text]() { return QJsonDocument::fromJson(text).object().value("profile"_L1).toObject(); };
    const QByteArray name = "\"last_used\":\"";
    const QJsonValue old = group().value("last_used"_L1);
    if (old.isString()) { text.replace(name + old.toString().toUtf8() + '"', name + profile.toUtf8() + '"'); }
    else { text.replace("\"profile\":{", "\"profile\":{" + name + profile.toUtf8() + "\","); }
    const qsizetype open = text.indexOf("\"last_active_profiles\":[");
    if (open >= 0) { text.remove(text.indexOf('[', open) + 1, text.indexOf(']', open) - text.indexOf('[', open) - 1); }
    const QJsonObject now = group();
    return now.value("last_used"_L1).toString() == profile && now.value("last_active_profiles"_L1).toArray().isEmpty()
        && file.resize(0) && file.seek(0) && file.write(text) == text.size() && file.flush();
}
#endif

/** Its file, for a report. */
QString programOf(qint64 pid)
{
#ifdef Q_OS_WIN
    wchar_t name[MAX_PATH] {};
    DWORD size = MAX_PATH;
    if (const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid)))
    {
        if (!QueryFullProcessImageNameW(process, 0, name, &size)) { size = 0; }
        CloseHandle(process);
    }
    return QFileInfo(QDir::fromNativeSeparators(QString::fromWCharArray(name))).fileName();
#else
    return QFileInfo(QFile::symLinkTarget(u"/proc/%1/exe"_s.arg(pid))).fileName();
#endif
}

/** The browsers that endBrowserOf() has ended. One that ends and is not among them is a fault. */
QSet<qint64> endedBrowsers;

/** With Windows the browser that this page belongs to, and so every page. Elsewhere that is this program, so only the page's own process. */
void endBrowserOf(qint64 page)
{
#ifdef Q_OS_WIN
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE) { return; }
    PROCESSENTRY32W one {};
    one.dwSize = sizeof(one);
    BOOL more = Process32FirstW(all, &one);
    while (more && one.th32ProcessID != static_cast<DWORD>(page)) { more = Process32NextW(all, &one); }
    CloseHandle(all);
    if (!more || one.th32ParentProcessID == GetCurrentProcessId()) { return; }
    if (const HANDLE browser = OpenProcess(PROCESS_TERMINATE, FALSE, one.th32ParentProcessID))
    {
        endedBrowsers.insert(one.th32ParentProcessID);
        TerminateProcess(browser, 1);
        CloseHandle(browser);
    }
#else
    kill(static_cast<pid_t>(page), SIGKILL);
#endif
}

/** Keeps the app's windows off the screen while pages and widgets see them as open, which some web features wait for. */
class WindowHider : public QObject
{
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Polish
            && (qobject_cast<PopupWindow*>(watched) || qobject_cast<MainWindow*>(watched) || qobject_cast<Box*>(watched)))
        {
            static_cast<QWidget*>(watched)->setAttribute(Qt::WA_DontShowOnScreen);
        }
        return false;
    }
};

class SelfTest
{
public:
    explicit SelfTest(bool isToEncrypt) : m_isToEncrypt(isToEncrypt) {}
    int run();

private:
    using Check = QString (SelfTest::*)(); ///< Returns what went wrong; empty when nothing did.

    void print(const QString& line);
    void check(const QString& name, Check step);
    bool waitFor(const std::function<bool()>& done, int timeoutMs = StepMs, int turnMs = TurnMs);
    std::optional<QString> hear(const QString& app, const QString& key, int timeoutMs = StepMs);
    std::optional<QString> ask(const QString& app, const QByteArray& command, const QString& key, int timeoutMs = StepMs);
    QString silenceOf(const QString& app);
    QString signIn(const QString& app);
    /** What of its last sign-in an app has not got, in words. Empty when all is there. */
    QStringList missing(const QString& app, const QString& found, bool isNewSession = false) const;
    static QString namesIn(const QString& found);
    QString signInOf(const QString& app, const QString& value) const;
    QString profileOf(const QString& app) const;
    void describeLoss(const QString& app, const QString& found);
    void describeStorageOf(const QString& app);
    void triesOnceMore();
    QString keepsSession(const QString& app);
    QString fallAsleep(const QString& app, int turnMs = TurnMs);
    QString comesBack(const QString& app, bool isNewSession = false);
    void expect(const QStringList& apps);
    bool click(const QString& app);
    bool isAlerting(const QString& app) const;
    void replacePage(const QString& app);
    GuestState question(const QString& app, bool askUnload = true);
    bool processesGone(const QSet<qint64>& processes);
    QList<qint64> processesOf(const QString& id, int timeoutMs = StepMs);
    void notePages();
    QString erase(const QString& app);
    QString endHub();
    bool isEncrypted(const QString& app) const;
    /** The files in which this word can be read, with one or two bytes for each letter. */
    static QStringList filesWith(const QString& folder, const QString& word);

    QString readsPictures();
    QString startApp();
    QString keepsProcessesApart();
    std::unique_ptr<QProcess> startGuest(const QStringList& words);
    bool hasEnded(const QProcess& guest);
    QString keepsOthersOut();
    QString keepsTheFolder();
    QString openHub();
    QString openVault();
    QString turnOn();
    bool isEncrypting() const;
    QString isolatesSessions();
    QString asksThePage();
    QString opensPopup();
    QString countsNotification();
    QString measuresMemory();
    QString interceptsLinks();
    bool pressInMessage(const QString& label);
    QStringList savedFiles() const;
    bool hasSaved(qsizetype count);                        ///< So many, and each of them is whole.
    QString savesDownload();
    QString holdsStrangersFiles();
    QString sleepsAndWakes();
    QString survivesCycles();
    QString survivesCrash();
    QString survivesHalfARecord();
    struct Losses { int ends = 0; int logs = 0; int lists = 0; int newest = 0; };
    QString endsByForce(Losses& seen);
    QString losesNothing();
    QString showSecond();
    QString storesOnce();
    QString stillHas(const QString& app);
    QString endsAndStarts(const std::function<QString()>& between);
    QString wakesAtOnce();
    QString judgeNotes();
    QString wakesTwo();
    QString sharesOneSignIn();
    QString takesTheFile();
    QString saysWhoHasTheFile();
    QString changesTheEngine();
    QString startsAgain();
    QString rebuildsPage();
    QString asksBeforeAForm();
    QString refusesCertificate();
    QString survivesFrames();
    QString erasesData();
    QString keepsWhatIsStored();
    QString findsAll(const QString& app, const QString& all);
    QString storesAndWakes(const QString& all, bool isToPause);
    bool wasBeside(const QString& app, qsizetype since) const;
    QString forgetsWhatIsEncrypted();
    QString endsInTheMiddle();
    QString waitsForTheLastBrowser();
    QString turnsItOffAndOn();
    QString countsNoClick();
    QString asksOnScreen();
    QString asksForAPassword();
    QString asksForThisComputer();
    QString neverWaitsForBoxes();
    QString leavesUnseen();
    QString closesCleanly();

    static void keepNote(QtMsgType type, const QMessageLogContext& context, const QString& message);
    static QString brokenBrowsers();

    static inline QStringList s_notes;
    static inline QStringList s_breaks;  ///< What the program says when its browser ends,
    static inline QStringList s_ofHeld;  ///< and about m_held, whose check goes on during others.
    static inline QtMessageHandler s_handler = nullptr;

    const QString m_a = u"selftest-a"_s;
    const QString m_b = u"selftest-b"_s;
    const QString m_c = u"selftest-c"_s;
    const QString m_secure = u"selftest-https"_s;
    const QString m_held = u"selftest-held"_s;
    const QString m_mail = u"gmail"_s;             ///< These two come with the program and share one profile.
    const QString m_calendar = u"calendar"_s;
    QElapsedTimer m_clock;
    qint64 m_longestTurn = 0;            ///< Of the event loop, TurnMs of which are on purpose.
    QFile m_log;
    int m_failures = 0;
    std::unique_ptr<QTemporaryDir> m_folder;
    PageServer m_server;                 ///< Outlives the app: its pages talk to it until they are gone.
    UntrustedServer m_untrusted;
    QList<QUrl> m_launched;              ///< Links the app handed to "the system".
    QHash<qint64, quint64> m_pageProcesses; ///< Every process that ever served a page, and when it began.
    QHash<QString, QString> m_once;      ///< What each app has stored by storesOnce().
    QHash<QString, QString> m_signedIn;  ///< What each app had after it signed in last: cookies|localStorage.
    QHash<QString, QStringList> m_values; ///< Of each app: what it has stored at each of its sign-ins, in this order.
    QStringList m_lost;                  ///< The apps that have missed something in this check.
    const QString m_storage = qEnvironmentVariable(StorageVariable);
    const bool m_isMended = m_storage != "unmended"_L1; ///< See EngineOptions::beginsNewLogs.
    bool m_isToldOfTheFile = false;
    const bool m_isToEncrypt;
    const int m_storedWakings = std::max(1, qEnvironmentVariableIntValue("COMMSHUB_SELF_TEST_WAKINGS")); ///< See keepsWhatIsStored().
#ifdef Q_OS_LINUX
    VaultMount m_mount;
#endif
    std::unique_ptr<ProfileVault> m_vault;
    bool m_wasOpen = false;
    bool m_isHasty = false;              ///< Windows: encrypts at once. From the next start of the program on.
    std::unique_ptr<HubApp> m_hub;
    Engine* m_engine = nullptr;          ///< The app's own.
};

void SelfTest::print(const QString& line)
{
    const QByteArray text = line.toUtf8() + '\n';
    std::fwrite(text.constData(), 1, static_cast<size_t>(text.size()), stdout);
    std::fflush(stdout);
    m_log.write(text);
    m_log.flush();
}

bool SelfTest::waitFor(const std::function<bool()>& done, int timeoutMs, int turnMs)
{
    const qint64 end = std::min<qint64>(m_clock.elapsed() + timeoutMs, RunMs);
    while (!done())
    {
        const qint64 left = end - m_clock.elapsed();
        if (left <= 0) { return false; }
        // Never nested: this is the program's outermost loop, so deferred deletions run as they do in the app.
        QEventLoop loop;
        QTimer::singleShot(static_cast<int>(std::min<qint64>(left, turnMs)), &loop, &QEventLoop::quit);
        const qint64 before = m_clock.elapsed();
        loop.exec();
        m_longestTurn = std::max(m_longestTurn, m_clock.elapsed() - before);
    }
    return true;
}

std::optional<QString> SelfTest::hear(const QString& app, const QString& key, int timeoutMs)
{
    std::optional<QString> value;
    waitFor([&]() { value = m_server.take(app, key); return value.has_value(); }, timeoutMs);
    return value;
}

std::optional<QString> SelfTest::ask(const QString& app, const QByteArray& command, const QString& key, int timeoutMs)
{
    m_server.take(app, key);
    m_server.tell(app, command);
    return hear(app, key, timeoutMs);
}

/** For a page that owes an answer: what can be told about it from outside, or nobody learns more from the log than that it was silent. */
QString SelfTest::silenceOf(const QString& app)
{
    const QString heard = m_server.lastOf(app);             // First, for the question to the page takes a while.
    const ServiceState state = m_hub->services().state(app);
    const bool isHeard = question(app, false).answered;
    const QList<qint64> processes = processesOf(app, AnswerMs);
    return u"no answer (%1; %2 of its processes run; asked by the engine, its scripts %3; status %4%5)"_s
        .arg(heard, QString::number(std::ranges::count_if(processes, &isRunning)), isHeard ? u"answer"_s : u"are silent too"_s,
             QString::number(static_cast<int>(state.status)), state.error.isEmpty() ? QString() : u": "_s + state.error);
}

/** Says what went wrong. */
QString SelfTest::signIn(const QString& app)
{
    const QString found = ask(app, "signIn", u"signedIn"_s).value_or(QString());
    const QString cookies = found.section(u'|', 0, 0);
    const QString value = found.section(u'|', 1);
    if (value.isEmpty() || !cookies.contains(u"hub="_s + value) || !cookies.contains(u"visit="_s + value))
    {
        const ServiceState state = m_hub->services().state(app);
        return u"%1 could not store its session: \"%2\" (status %3) %4"_s.arg(app, found).arg(static_cast<int>(state.status)).arg(state.error);
    }
    m_signedIn.insert(app, found);
    m_values[app].append(value);
    return {};
}

QStringList SelfTest::missing(const QString& app, const QString& found, bool isNewSession) const
{
    const QString before = m_signedIn.value(app);
    const QStringList cookies = found.section(u'|', 0, 0).split(u"; "_s);
    QStringList words;
    for (const QString& cookie : before.section(u'|', 0, 0).split(u"; "_s))
    {
        const bool isLasting = cookie.startsWith("hub="_L1);
        if (cookies.contains(cookie) || (isNewSession && !isLasting)) { continue; }
        words.append(isLasting ? u"the lasting cookie"_s : u"the session cookie "_s + cookie.section(u'=', 0, 0));
    }
    if (found.section(u'|', 1) != before.section(u'|', 1)) { words.append(u"localStorage"_s); }
    return words;
}

/** The names of the cookies and nothing else, for the log. */
QString SelfTest::namesIn(const QString& found)
{
    QStringList names;
    for (const QString& cookie : found.section(u'|', 0, 0).split(u"; "_s, Qt::SkipEmptyParts)) { names.append(cookie.section(u'=', 0, 0)); }
    return u"%1 cookies (%2)"_s.arg(names.size()).arg(names.join(u' '));
}

/** Which of its sign-ins a value is from, in words. The value itself says nothing to anybody. */
QString SelfTest::signInOf(const QString& app, const QString& value) const
{
    const QStringList all = m_values.value(app);
    const qsizetype index = value.isEmpty() ? -1 : all.lastIndexOf(value);
    return value.isEmpty() ? u"nothing"_s : index < 0 ? u"something else"_s : u"that of sign-in %1 of %2"_s.arg(index + 1).arg(all.size());
}

/** The folder in which the engine keeps it. It may not be there. */
QString SelfTest::profileOf(const QString& app) const
{
    const QString folder = ProfileVault::folderOf(app);
#ifdef Q_OS_WIN
    const QDir all(m_vault->rootOf(folder) + u"/EBWebView"_s);
    return all.filePath(all.entryList({ u'*' + folder }, QDir::Dirs | QDir::NoDotAndDotDot).value(0, folder));
#else
    return m_vault->rootOf(folder) + u'/' + folder + u"/data"_s;
#endif
}

/** Lost once and never kept again are two faults, and what lies on the disk tells still more of them apart. Nobody can ask that later. */
void SelfTest::describeLoss(const QString& app, const QString& found)
{
    if (!m_lost.contains(app)) { m_lost.append(app); }
    QString lasting;
    QString session;
    for (const QString& cookie : found.section(u'|', 0, 0).split(u"; "_s))
    {
        if (cookie.startsWith("hub="_L1)) { lasting = cookie.section(u'=', 1); }
        if (cookie.startsWith("visit="_L1)) { session = cookie.section(u'=', 1); }
    }
    print(u"      %1 has as the lasting cookie %2, as the session cookie %3, in localStorage %4"_s
              .arg(app, signInOf(app, lasting), signInOf(app, session), signInOf(app, found.section(u'|', 1))));
    describeStorageOf(app);
}

void SelfTest::describeStorageOf(const QString& app)
{
    if (!m_vault) { return; }
    for (const QString& line : describeStorage(profileOf(app), m_values.value(app))) { print(u"        "_s + line); }
}

/** After a check in which apps have missed something. It has failed, whatever comes out here. */
void SelfTest::triesOnceMore()
{
    const QStringList apps = std::exchange(m_lost, {});
    const auto tell = [&](const QString& what) { print(u"      %1, signed in once more, ended and started: %2"_s.arg(apps.join(u" and "_s), what)); };
    if (!m_hub) { tell(u"not tried, for the program does not run"_s); return; }
    if (m_clock.elapsed() >= OnceMoreMs) { tell(u"not tried, for there is no time left"_s); return; }
    s_notes.clear();
    for (const QString& app : apps) { if (const QString problem = signIn(app); !problem.isEmpty()) { tell(problem); return; } }
    if (const QString problem = endHub(); !problem.isEmpty()) { tell(problem); return; }
#ifdef Q_OS_WIN
    if (isEncrypting()) { m_vault->end(EncryptAll); }
#endif
    expect(apps);
    if (const QString problem = openHub(); !problem.isEmpty()) { tell(problem); return; }
    QStringList problems;
    for (const QString& app : apps)
    {
        m_hub->selectService(app);
        if (const QString problem = comesBack(app, true); !problem.isEmpty()) { problems.append(app + u": "_s + problem); }
    }
    notePages();
    m_lost.clear();
    tell(problems.isEmpty() ? u"everything is there, so it was lost once"_s : problems.join(u"; "_s) + u". So it is not kept any more"_s);
    for (const QString& note : std::as_const(s_notes)) { print(u"      "_s + note); }
}

/** An app whose page is still the same has its sign-in, or gets it back at once. */
QString SelfTest::keepsSession(const QString& app)
{
    QString found;
    int asked = 0;
    const bool hasAll = waitFor([&]()
    {
        ++asked;
        found = ask(app, "session", u"session"_s, StillMs).value_or(QString());
        return missing(app, found).isEmpty();
    }, BackMs);
    if (hasAll && asked > 1) { print(u"      %1 had lost part of its sign-in, and got it back"_s.arg(app)); }
    if (!hasAll) { describeLoss(app, found); }
    return hasAll ? QString() : missing(app, found).join(u" and "_s) + u" missing"_s;
}

/** New pages of these are on their way. What the old ones said or were to do counts no more. */
void SelfTest::expect(const QStringList& apps)
{
    for (const QString& app : apps)
    {
        m_server.forget(app);
        m_server.take(app, u"loaded"_s);
    }
}

/** Another app must be selected. */
QString SelfTest::fallAsleep(const QString& app, int turnMs)
{
    m_hub->sleepService(app);
    const auto isAsleep = [&]() { return m_hub->services().state(app).status == ServiceStatus::Sleeping && !m_hub->services().view(app); };
    if (waitFor(isAsleep, StepMs, turnMs)) { return {}; }
    const ServiceState state = m_hub->services().state(app);
    return u"the app did not fall asleep (status %1, kept awake by %2, popups %3)"_s.arg(static_cast<int>(state.status))
        .arg(static_cast<int>(state.protection)).arg(m_hub->popupCount(app));
}

/** Waits for a page that is on its way, and says what is wrong with it. */
QString SelfTest::comesBack(const QString& app, bool isNewSession)
{
    const std::optional<QString> found = hear(app, u"loaded"_s);
    if (!found)
    {
        if (m_hub->services().view(app)) { return u"the page was opened and gives "_s + silenceOf(app); }
        const ServiceState state = m_hub->services().state(app);
        return u"no page was opened (status %1) %2"_s.arg(static_cast<int>(state.status)).arg(state.error);
    }
    const QStringList words = missing(app, *found, isNewSession);
    if (!words.isEmpty()) { describeLoss(app, *found); }
    return words.isEmpty() ? QString() : words.join(u" and "_s) + u" missing"_s;
}

/**
 * Clicks into the page on screen, until the page counts it. Only a page that somebody has clicked may object to being left.
 * With Windows there is no way to click into a window that is not on the screen. There, a check that needs a click shows no
 * more than that the page goes on, or that something of ours counts as a click.
 */
bool SelfTest::click([[maybe_unused]] const QString& app)
{
    if constexpr (OnWindows) { return true; }
    else
    {
        return waitFor([&]()
        {
            WebView* const view = m_hub->services().view(app);
            QWidget* target = view ? view->widget() : nullptr;
            // The engine draws in a child, and takes another one now and then.
            while (target && target->focusProxy()) { target = target->focusProxy(); }
            if (!target) { return false; }
            const QPointF place(target->rect().center());
            for (const auto& [type, held] : { std::pair(QEvent::MouseButtonPress, Qt::LeftButton), std::pair(QEvent::MouseButtonRelease, Qt::NoButton) })
            {
                QMouseEvent event(type, place, target->mapToGlobal(place), Qt::LeftButton, held, {});
                QCoreApplication::sendEvent(target, &event);
            }
            return ask(app, "touched", u"touched"_s, StillMs) == "true true"_L1;
        }, StillMs);
    }
}

bool SelfTest::isAlerting(const QString& app) const
{
    const HubSnapshot shot = m_hub->snapshot();
    const ServiceRow* const row = shot.find(app);
    return row && row->badge == 1 && row->badgeIsAlerts;
}

/** For a page that stands still, or every check after this one would fail with it. */
void SelfTest::replacePage(const QString& app)
{
    // Not by a reload: a page that objects to that would raise a box of its own.
    m_hub->setServiceEnabled(app, false);
    waitFor([&]() { return !m_hub->services().view(app); });
    m_server.forget(app);
    m_server.take(app, u"loaded"_s);
    m_hub->setServiceEnabled(app, true);
    m_hub->selectService(app);
    hear(app, u"loaded"_s);
}

GuestState SelfTest::question(const QString& app, bool askUnload)
{
    const auto answer = std::make_shared<std::optional<GuestState>>();
    if (WebView* view = m_hub->services().view(app))
    {
        view->queryGuestState(askUnload, 3000, [answer](const GuestState& state) { *answer = state; });
        waitFor([&]() { return answer->has_value(); }, 5000);
    }
    return answer->value_or(GuestState {});
}

QList<qint64> SelfTest::processesOf(const QString& id, int timeoutMs)
{
    // WebView2 answers a moment after the question, and what it said last can be about the page before this one.
    QList<qint64> processes;
    waitFor([&]()
    {
        const WebView* view = m_hub->services().view(id);
        processes = view ? view->processIds() : QList<qint64>();
        return !processes.isEmpty() && std::all_of(processes.cbegin(), processes.cend(), [](qint64 pid) { return isRunning(pid); });
    }, timeoutMs);
    return processes;
}

void SelfTest::notePages()
{
    for (const QString& id : m_hub->services().loadedIds())
    {
        // Not for long: a page that was refused may have no process. That one is not even there yet.
        if (id == m_held) { continue; }
        for (const qint64 pid : processesOf(id, AnswerMs)) { m_pageProcesses.insert(pid, startOf(pid)); }
    }
}

bool SelfTest::processesGone(const QSet<qint64>& processes)
{
    return waitFor([&]()
    {
        return std::none_of(processes.cbegin(), processes.cend(), [](qint64 pid) { return isRunning(pid); });
    });
}

/** What the program notes about sign-ins, kept in case the check fails. Everything else goes where it always goes. */
void SelfTest::keepNote(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    if (message.startsWith(QLatin1StringView(BrowserBroke))) { s_breaks.append(message); }
    if (message.contains("selftest-held"_L1)) { s_ofHeld.append(message); }
    if (qstrcmp(context.category, "hub.signins") == 0) { s_notes.append(message); }
    else { s_handler(type, context, message); }
}

/** The program opens its pages anew when its browser breaks, and every check goes on as if nothing had been. */
QString SelfTest::brokenBrowsers()
{
    QStringList broken = std::exchange(s_breaks, {});
    for (const qint64 browser : std::as_const(endedBrowsers)) { broken.removeIf([words = u"(process %1)"_s.arg(browser)](const QString& one) { return one.contains(words); }); }
    return broken.join(u"; "_s);
}

void SelfTest::check(const QString& name, Check step)
{
    s_notes.clear();
    m_lost.clear();
    const qint64 start = m_clock.elapsed();
    QString problem;
    if (m_wasOpen && !m_hub)                                // The check before this one has failed in the middle.
    {
        expect({ m_a });
        problem = openHub();
        if (problem.isEmpty())
        {
            m_hub->selectService(m_a);
            if (!hear(m_a, u"loaded"_s)) { problem = u"the first app did not load"_s; }
        }
        if (!problem.isEmpty()) { problem.prepend(u"opened once more: "_s); }
    }
    if (problem.isEmpty()) { problem = (this->*step)(); }
    if (const QString broken = brokenBrowsers(); !broken.isEmpty()) { problem = problem.isEmpty() ? broken : broken + u"; "_s + problem; }
    if (!problem.isEmpty()) { ++m_failures; }
    if (!problem.isEmpty() && step == &SelfTest::keepsWhatIsStored && m_lost.isEmpty()) { describeStorageOf(m_b); }
    const QString seconds = QString::number(static_cast<double>(m_clock.elapsed() - start) / 1000.0, 'f', 1);
    print(problem.isEmpty() ? u"PASS  %1 (%2 s)"_s.arg(name, seconds) : u"FAIL  %1 (%2 s): %3"_s.arg(name, seconds, problem));
    if (!problem.isEmpty() && m_clock.elapsed() >= RunMs) { print(u"      the time of the whole test was up, so nothing was waited for any more"_s); }
    // These always: they are seldom, and nobody else would ever hear that the program had to help.
    const auto hasHelped = [](const QString& note) { return note.contains("Edge has dropped"_L1) || note.contains(EndedWhileWriting); };
    for (const QString& note : std::as_const(s_notes)) { if (!problem.isEmpty() || hasHelped(note)) { print(u"      "_s + note); } }
    if (!problem.isEmpty() && !m_lost.isEmpty()) { triesOnceMore(); }
}

// ------------------------------------------------------------------------------------------------------------ checks

QString SelfTest::readsPictures()
{
    // What the "Choose an icon" box offers. Each comes from a plug-in that a package can forget.
    const QList<QByteArray> known = QImageReader::supportedImageFormats();
    QStringList missing;
    for (const char* format : { "png", "jpeg", "gif", "webp", "ico", "svg" })
    {
        if (!known.contains(format)) { missing.append(QLatin1StringView(format)); }
    }
    return missing.isEmpty() ? QString() : u"Qt's plug-ins for these are missing: "_s + missing.join(u", "_s);
}

QString SelfTest::startApp()
{
    if (!m_server.listen()) { return u"no free port on 127.0.0.1"_s; }
    if (!m_untrusted.listen()) { return u"no https server on 127.0.0.1: the TLS library of this installation does not load"_s; }
    const QString data = m_folder->filePath(u"data"_s);
    if (!QDir().mkpath(data) || !QDir().mkpath(m_folder->filePath(u"downloads"_s))) { return u"the temporary folder cannot be written"_s; }
    {
        // Only the test apps may load: the built-in ones would go to the internet.
        ConfigStore store(data, {});
        store.load();
        store.update([&](HubConfig& config)
        {
            for (Service& service : config.services)
            {
                service.enabled = false;
                service.keepAlive = false;
                if (service.id == m_mail || service.id == m_calendar) { service.url = m_server.address(service.id); }
            }
            for (const QString& id : { m_a, m_b, m_c, m_secure, m_held })
            {
                Service service;
                service.id = id;
                service.name = id;
                service.url = id == m_secure ? m_untrusted.address() : m_server.address(id);
                service.icon = u"builtin:globe"_s;
                service.enabled = true;
                config.services.append(service);
            }
            config.settings.activeServiceId = m_a;
            config.settings.askWhereToSave = false;
            config.settings.memorySaver = false; // Nothing falls asleep on its own while the test looks.
        });
        store.flush();
    }
    if (const QString problem = openHub(); !problem.isEmpty()) { return problem; }
    if (!hear(m_a, u"loaded"_s, 2 * StepMs)) { return u"the page never reported. "_s + m_hub->services().state(m_a).error; }
    print(u"      engine: "_s + m_engine->description());
    if (const QString drawing = m_engine->property("drawing").toString(); !drawing.isEmpty()) { print(u"      drawing: "_s + drawing); }
    notePages();
    return m_pageProcesses.isEmpty() ? u"the engine does not say which process serves the page"_s : QString();
}

bool SelfTest::isEncrypting() const
{
    using InClear = VaultState::InClear;
    return m_vault && (m_vault->state().inClear == InClear::No || m_vault->state().inClear == InClear::WhileAwake);
}

/** As the program does it at its start. Says what went wrong. */
QString SelfTest::openVault()
{
    const QString data = m_folder->filePath(u"data"_s);
    VaultPlaces places = VaultPlaces::standard(data);
    places.hasKeyring = false;
    places.keyFile = m_folder->filePath(u"keys/"_s);
    places.trialKeyFile = places.keyFile;
    m_vault.reset();
#ifdef Q_OS_LINUX
    m_vault = std::make_unique<ProfileVault>(data + u"/profiles"_s, places, &m_mount);
#else
    m_vault = std::make_unique<ProfileVault>(data + u"/profiles"_s, places, nullptr);
#endif
    if (m_isHasty) { m_vault->tryWith({ .putAwayAfterMs = PutAwayMs, .settleAfterMs = 2 * PutAwayMs }); }
    if (!m_vault->isThere()) { return {}; }
    bool isOpen = false;
    QObject::connect(m_vault.get(), &ProfileVault::opened, m_vault.get(), [&isOpen] { isOpen = true; });
    m_vault->open();
    if (!waitFor([&] { return isOpen; })) { return u"the encrypted profiles were not opened in time"_s; }
    const VaultState& state = m_vault->state();
    if (state.stage != VaultState::Stage::Ready) { return u"the encrypted profiles could not be opened. "_s + m_vault->problem(); }
    if (state.mountProblem != VaultMount::Problem::None) { return u"nothing can be encrypted here: "_s + ProfileVault::reason(state.mountProblem, state.mountDetail); }
    return {};
}

/** Before the app has ever run. On Linux its next start begins with it. */
QString SelfTest::turnOn()
{
    if (const VaultMount::Result obstacle = m_vault->obstacle(); obstacle.problem != VaultMount::Problem::None)
    {
        return u"nothing can be encrypted here: "_s + ProfileVault::reason(obstacle.problem, obstacle.detail);
    }
    std::optional<bool> isDone;
    QObject::connect(m_vault.get(), &ProfileVault::turnedOn, m_vault.get(), [&isDone](bool done) { isDone = done; });
    m_vault->turnOn();
    if (!waitFor([&] { return isDone.has_value(); }) || !*isDone) { return u"the encryption could not be turned on"_s; }
    return OnWindows ? QString() : openVault();
}

/** As the program does it at its start. */
QString SelfTest::openHub()
{
    const QString data = m_folder->filePath(u"data"_s);
    const bool isFirst = !m_vault;
    if (const QString problem = openVault(); !problem.isEmpty()) { return problem; }
    if (isFirst && m_isToEncrypt && !m_vault->isThere()) { if (const QString problem = turnOn(); !problem.isEmpty()) { return problem; } }
    if (isFirst) { print(!isEncrypting() ? u"      profiles: not encrypted"_s : OnWindows ? u"      profiles: encrypted while their apps sleep"_s : u"      profiles: encrypted"_s); }
    QString error;
    EngineOptions wishes { m_vault->root() };
    wishes.rootOf = [this](const QString& folder) { return m_vault->rootOf(folder); };
    wishes.store = m_vault->store();
    wishes.isMounted = m_vault->isMounted();
    wishes.beginsNewLogs = m_isMended;
    std::unique_ptr<Engine> engine = Engine::create(wishes, &error);
    if (!engine) { return error; }

    HubOptions options;
    options.vault = m_vault.get();
    options.dataFolder = data;
    options.downloadFolder = m_folder->filePath(u"downloads"_s);
    options.desktopIntegration = false;
    options.launch = [this](const QUrl& url) { m_launched.append(url); return true; };
    options.findProgram = [](const programs::Program&) { return std::optional<FoundProgram>(); };
    options.startProgram = [](const FoundProgram&, const QString&) { return false; };
    m_engine = engine.get();
    m_hub = std::make_unique<HubApp>(std::move(options), std::move(engine));
    m_wasOpen = true;
    m_hub->start();
    return {};
}

QString SelfTest::isolatesSessions()
{
    if (const QString problem = signIn(m_a); !problem.isEmpty()) { return problem; }
    m_hub->selectService(m_b);
    const std::optional<QString> first = hear(m_b, u"loaded"_s);
    if (!first) { return u"the second app did not load"_s; }
    notePages();
    if (*first != "|"_L1) { return u"the second app sees a session of the first: \"%1\""_s.arg(*first); }
    if (const QString problem = signIn(m_b); !problem.isEmpty()) { return problem; }
    const QString after = ask(m_a, "session", u"session"_s).value_or(QString());
    return missing(m_a, after).isEmpty() ? QString() : u"the first app's session changed to \"%1\""_s.arg(after);
}

QString SelfTest::asksThePage()
{
    // The second app is selected, so the first is in the background, as it is when the memory saver asks.
    if (!m_hub->services().view(m_a)) { return u"the app is not loaded"_s; }
    const GuestState clean = question(m_a);
    if (!clean.answered) { return u"no answer from the page"_s; }
    if (clean.draft || clean.vetoesUnload || clean.captures != 0) { return u"an untouched page claims unsaved work"_s; }

    if (ask(m_a, "draft", u"draft"_s) != "true"_L1) { return u"the page could not type into its editor"_s; }
    const GuestState typed = question(m_a);
    if (!typed.draft || typed.vetoesUnload) { return u"an unsent message was not noticed"_s; }

    if (!ask(m_a, "veto", u"veto"_s)) { return u"the page stopped answering"_s; }
    const GuestState vetoed = question(m_a);
    if (vetoed.draft) { return u"an emptied editor still counts as an unsent message"_s; }
    if (!vetoed.vetoesUnload) { return u"the page's \"unsaved changes\" veto was not noticed"_s; }
    // The rest of the app has to respect that as well.
    m_hub->sleepService(m_a);
    const bool refused = waitFor([&]() { return m_hub->services().state(m_a).protection == Protection::UnloadVeto; }, 5000);
    if (!refused || !m_hub->services().view(m_a)) { return u"\"Sleep now\" ignored the page's veto"_s; }
    // Nobody has clicked in there and nobody sees it, so its veto may not hold it when the app sends it away.
    m_server.take(m_a, u"loaded"_s);
    m_hub->services().view(m_a)->reload(false);
    return hear(m_a, u"loaded"_s) ? QString() : u"the page stood still after its veto"_s;
}

QString SelfTest::opensPopup()
{
    m_hub->selectService(m_a); // Without a click a window opens only from the app on screen.
    m_server.take(m_a, u"message"_s);
    m_server.take(m_a, u"location"_s);
    const std::optional<QString> opened = ask(m_a, "popup", u"popup"_s);
    if (opened != "opened"_L1) { return u"window.open() returned no window"_s; }
    const std::optional<QString> message = hear(m_a, u"message"_s);
    if (!message) { return u"the pop-out could not reach the page that opened it"_s; }
    // The other cookie is none of a page's business.
    if (*message != "pop-out hub=%1"_L1.arg(m_signedIn.value(m_a).section(u'|', 1))) { return u"the pop-out has another session: \"%1\""_s.arg(*message); }
    if (m_hub->popupCount(m_a) != 1) { return u"%1 pop-outs are open instead of 1"_s.arg(m_hub->popupCount(m_a)); }
    // Nothing in the app names this permission, so it has to be refused without a question.
    const QString location = hear(m_a, u"location"_s).value_or(u"no answer"_s);
    if (location != "error 1"_L1) { return u"asking for the location gave \"%1\" instead of a denial"_s.arg(location); }
    m_server.releasePopup(m_a);
    if (!waitFor([&]() { return m_hub->popupCount(m_a) == 0; })) { return u"window.close() did not close the pop-out"_s; }
    const QString problem = keepsSession(m_a);
    return problem.isEmpty() ? QString() : u"after the pop-out had closed: "_s + problem;
}

QString SelfTest::countsNotification()
{
    m_hub->selectService(m_a);
    const QString answer = ask(m_a, "permit", u"permission"_s).value_or(u"no answer"_s);
    if (answer != "granted"_L1) { return u"the app's own site was told \"%1\""_s.arg(answer); }
    // In the background its rail badge has to show the alert.
    m_hub->selectService(m_b);
    m_server.tell(m_a, "notify");
    if (!waitFor([&]() { return isAlerting(m_a); })) { return u"the notification never reached the app"_s; }
    if (ask(m_a, "unnotify", u"unnotify"_s) != "closed"_L1 || ask(m_a, "ping", u"ping"_s) != "pong"_L1)
    {
        return u"the page stopped answering after it had closed its notification"_s;
    }
    return {};
}

QString SelfTest::survivesFrames()
{
    // An app that is reloaded or left ends every frame in it, and Edge tells of each.
    for (int round = 1; round <= 3; ++round)
    {
        const QString frames = ask(m_a, "frames", u"frames"_s).value_or(u"no answer"_s);
        if (frames != "2"_L1) { return u"round %1: the page should have two frames left and says \"%2\""_s.arg(round).arg(frames); }
        if (!question(m_a).answered) { return u"round %1: no answer from the page with its frames"_s.arg(round); }
        m_server.take(m_a, u"loaded"_s);
        if (WebView* const view = m_hub->services().view(m_a)) { view->reload(false); }
        if (!hear(m_a, u"loaded"_s)) { return u"round %1: the page did not reload"_s.arg(round); }
    }
    return {};
}

QString SelfTest::erase(const QString& app)
{
    const auto outcome = std::make_shared<std::optional<bool>>();
    m_engine->deleteProfileData(app, [outcome](bool ok) { *outcome = ok; });
    if (!waitFor([&]() { return outcome->has_value(); }, 2 * StepMs)) { return u"nobody said that it was done"_s; }
    return **outcome ? QString() : u"it did not work"_s;
}

QString SelfTest::erasesData()
{
    // An app that comes with the program stays, and its profile is emptied. Any other one is deleted, which Edge tells of
    // with an event of the profile itself. The third app is hidden by now, so none of its pages is open.
    if (const QString problem = erase(m_mail); !problem.isEmpty()) { return u"signing out: "_s + problem; }
    expect({ m_mail });
    m_hub->setServiceEnabled(m_mail, true);
    m_hub->selectService(m_mail);
    const QString left = hear(m_mail, u"loaded"_s).value_or(u"no page"_s);
    m_hub->selectService(m_a);
    m_hub->setServiceEnabled(m_mail, false);
    if (left != "|"_L1) { return u"after signing out there is still \"%1\""_s.arg(left); }
    m_hub->removeService(m_c, false);
    if (!waitFor([&]() { return !m_hub->snapshot().find(m_c); })) { return u"the app was not removed"_s; }
    if (const QString problem = erase(m_c); !problem.isEmpty()) { return u"removing: "_s + problem; }
    return ask(m_a, "ping", u"ping"_s) == "pong"_L1 ? QString() : u"the other app stopped answering"_s;
}

/**
 * When something is wrong with the start of the engine, for example because this program has closed its memory too early, pages
 * work as always and only a part of their sandbox is missing. Nobody would ever notice.
 */
QString SelfTest::keepsProcessesApart()
{
    const QList<qint64> pages = processesOf(m_a);
    if (pages.isEmpty()) { return u"the page has no process"_s; }
    for (const qint64 page : pages)
    {
        QFile status(u"/proc/%1/status"_s.arg(page));
        if (!status.open(QIODevice::ReadOnly)) { return u"nothing is known of the page's process"_s; }
        QHash<QByteArray, QList<QByteArray>> lines;
        for (const QByteArray& line : status.readAll().split('\n'))
        {
            const qsizetype colon = line.indexOf(':');
            lines.insert(line.left(colon), line.mid(colon + 1).simplified().split(' '));
        }
        QStringList lacks;
        if (lines.value("NSpid").size() < 2) { lacks.append(u"does not have a list of processes of its own"_s); } // Then it has a second number.
        if (lines.value("Seccomp").value(0) != "2") { lacks.append(u"may call the whole system"_s); }
        if (lines.value("NoNewPrivs").value(0) != "1") { lacks.append(u"may gain rights"_s); }
        if (lines.value("CapEff").value(0).toULongLong(nullptr, 16) != 0) { lacks.append(u"has special rights"_s); }
        QFile limits(u"/proc/%1/limits"_s.arg(page));       // They come from this program: main() sets them before all else.
        const bool isLimited = limits.open(QIODevice::ReadOnly) && limits.readAll().simplified().contains("Max core file size 0 ");
        if (!isLimited) { lacks.append(u"leaves a file with its memory when it crashes"_s); }
        if (!lacks.isEmpty()) { return u"something went wrong at the start: a page "_s + lacks.join(u" and "_s); }
    }
    if (isOpenToOthers(QCoreApplication::applicationPid())) { return u"other programs can read the memory of this one"_s; }

    const bool areOpen = std::ranges::any_of(pages, isOpenToOthers);
#ifdef COMMSHUB_HELPER
    // In a package, where root owns this file and the user can't read it, the pages have to be closed.
    const QFileInfo helper(QCoreApplication::applicationDirPath() + u"/" COMMSHUB_HELPER ""_s);
    if (areOpen && helper.isExecutable() && !helper.isReadable())
    {
        return u"other programs can read the memory of the pages, in spite of "_s + helper.filePath();
    }
#endif
    print(areOpen ? u"      other programs of this user can read the memory of the pages, but not that of Comms Hub"_s
                  : u"      other programs can read neither the memory of the pages nor that of Comms Hub"_s);
    return {};
}

/** Another program of this user, as far as Windows can tell. See SelfTestGuest.h. */
std::unique_ptr<QProcess> SelfTest::startGuest(const QStringList& words)
{
    auto guest = std::make_unique<QProcess>();
    guest->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QStringList options { u"--self-test-guest"_s };
    // Edge would refuse a guest that wants something else of it, and not because the folder is ours.
    if (const QString noGpu = u"--no-gpu"_s; QCoreApplication::arguments().contains(noGpu)) { options.append(noGpu); }
    guest->start(QCoreApplication::applicationFilePath(), options + words, QIODevice::ReadOnly);
    return guest;
}

bool SelfTest::hasEnded(const QProcess& guest)
{
    return waitFor([&]() { return guest.state() == QProcess::NotRunning; });
}

QString SelfTest::keepsOthersOut()
{
    const QList<qint64> pages = processesOf(m_a);
    const MainWindow* const window = m_hub->mainWindow();
    if (pages.isEmpty() || !window) { return u"there is no page or no window"_s; }
    const QString own = QString::number(QCoreApplication::applicationPid());
    QStringList words { u"look"_s, QString::number(window->winId()), own };
    for (const qint64 process : pages + m_engine->sharedProcessIds()) { words.append(QString::number(process)); }
    const std::unique_ptr<QProcess> guest = startGuest(words);
    if (!hasEnded(*guest)) { return u"the other program did not come to an end"_s; }
    const QStringList said = QString::fromUtf8(guest->readAllStandardOutput()).simplified().split(u' ');
    const auto answerOn = [&said](const QString& what, int which = 1) { return said.value(said.indexOf(what) + which); };
    if (!said.contains(own)) { return u"the other program could not be asked: "_s + guest->errorString(); }
    if (answerOn(own) != "closed"_L1) { return u"other programs can open the memory of this one"_s; }
    if (answerOn(own, 2) != "ends"_L1) { return u"a second start could not end this program, should it hang"_s; }

    const auto others = words.sliced(3);
    const auto open = std::ranges::count_if(others, [&](const QString& process) { return answerOn(process) == "open"_L1; });
    print(u"      other programs of this user can open the memory of %1 of %2 processes of Edge, but not that of Comms Hub"_s.arg(open).arg(others.size()));
    print(u"      by one of its windows, as screen readers may, that of Comms Hub is %1"_s.arg(answerOn(u"window"_s)));
    print(u"      a screen reader finds %1 names in its window"_s.arg(answerOn(u"names"_s)));
    if (answerOn(u"names"_s).toInt() == 0) { return u"a screen reader finds nothing in the window"_s; }
    return {};
}

/** Whoever opens the folder of the profiles with an Edge of his own would be given the cookies. */
QString SelfTest::keepsTheFolder()
{
    const QString visitor = u"guest"_s;
    const QString address = m_server.address(visitor).toString();
    const auto open = [&](const QString& way, const QString& folder, const QString& app) -> std::pair<std::optional<QString>, QString>
    {
        m_server.take(visitor, u"loaded"_s);
        const std::unique_ptr<QProcess> guest = startGuest({ way, folder, app, address });
        std::optional<QString> page;
        waitFor([&]() { page = m_server.take(visitor, u"loaded"_s); return page || guest->state() == QProcess::NotRunning; });
        guest->kill(); // As a crash would end it, and its Edge hears nothing of that.
        hasEnded(*guest);
        m_server.forget(visitor);
        return { page, QString::fromUtf8(guest->readAllStandardOutput()).simplified() };
    };
    for (const bool isAgain : { false, true })
    {
        const qint64 start = m_clock.elapsed();
        const auto [page, words] = open(u"open"_s, m_folder->filePath(u"guest"_s), visitor);
        if (!page) { return (isAgain ? u"a program that was ended by force can't open its folder again: "_s : u"another program can't open a folder of its own: "_s) + words; }
        if (isAgain) { print(u"      ended by force and started again, a program has its first page after %1 ms"_s.arg(m_clock.elapsed() - start)); }
    }
    // It sleeps, so that Edge is all that stands between its sign-in and the other program.
    m_hub->selectService(m_a);
    if (const QString problem = fallAsleep(m_b); !problem.isEmpty()) { return problem; }
    const auto [page, words] = open(u"share"_s, m_folder->filePath(u"data/profiles"_s), m_b);
    if (page) { return u"another program can open the folder too, and gets %1"_s.arg(namesIn(*page)); }
    if (!words.startsWith("refused"_L1)) { return u"the other program was not refused, it said \"%1\""_s.arg(words); }
    print(u"      the other program was "_s + words);
    expect({ m_b });
    m_hub->selectService(m_b);
    const QString problem = comesBack(m_b);
    notePages();
    return problem.isEmpty() ? QString() : u"the app itself after that: "_s + problem;
}

QString SelfTest::measuresMemory()
{
    // Measured only while the panel shows the figures, and a small screen makes a window that starts without it.
    for (QWidget* widget : QApplication::topLevelWidgets())
    {
        MainWindow* window = qobject_cast<MainWindow*>(widget);
        if (window && !window->isSidebarOpen()) { window->toggleSidebar(); }
    }
    const auto known = [&]()
    {
        const HubSnapshot shot = m_hub->snapshot();
        const auto hasFigure = [&](const QString& id) { const ServiceRow* row = shot.find(id); return row && row->memoryBytes > 0; };
        return hasFigure(m_a) && hasFigure(m_b) && shot.totalMemoryBytes > shot.shellMemoryBytes && shot.shellMemoryBytes > 0;
    };
    if (!waitFor(known)) { return u"no figures for the two apps"_s; }
    const HubSnapshot shot = m_hub->snapshot();
    print(u"      now: %1 MB, of which %2 MB outside the two pages"_s.arg(shot.totalMemoryBytes / 1000000).arg(shot.shellMemoryBytes / 1000000));
    return {};
}

QString SelfTest::interceptsLinks()
{
    m_hub->selectService(m_a);
    const auto refused = [&](int count) { return waitFor([&]() { return m_hub->refusedCount(m_a) == count; }); };
    // Nobody clicks here, so nothing may open by itself.
    m_server.tell(m_a, "mail");
    if (!refused(1)) { return u"a mailto: link that nobody clicked was not refused (refused: %1, opened: %2)"_s.arg(m_hub->refusedCount(m_a)).arg(m_launched.size()); }
    m_server.tell(m_a, "elsewhere");
    if (!refused(2)) { return u"a window for another site that nobody clicked for was not refused"_s; }
    if (m_hub->popupCount(m_a) != 0) { return u"a link to another site opened a window of the app"_s; }
    if (!m_launched.isEmpty()) { return u"%1 links were opened without a click"_s.arg(m_launched.size()); }
    // The message about the first offers to open it.
    if (!pressInMessage(u"Open"_s)) { return u"no message offers to open the refused link"_s; }
    if (m_launched != QList<QUrl> { QUrl(u"mailto:self-test@example.invalid"_s) }) { return u"the refused link did not reach the system"_s; }
    return ask(m_a, "ping", u"ping"_s) ? QString() : u"the page is gone after following a link"_s;
}

bool SelfTest::pressInMessage(const QString& label)
{
    const auto buttons = m_hub->mainWindow()->findChildren<QPushButton*>();
    const auto wanted = std::ranges::find_if(buttons, [&](const QPushButton* button) { return button->isVisible() && button->text() == label; });
    if (wanted == buttons.end()) { return false; }
    (*wanted)->click();
    return true;
}

QStringList SelfTest::savedFiles() const
{
    // The server proposes "../../self-test.txt". Chromium makes "self-test.txt" of it on Linux and "_.._self-test.txt" on Windows.
    return QDir(m_folder->filePath(u"downloads"_s)).entryList({ u"*self-test*.txt"_s }, QDir::Files | QDir::Hidden, QDir::Name);
}

bool SelfTest::hasSaved(qsizetype count)
{
    const QStringList names = savedFiles();
    return names.size() == count && std::ranges::all_of(names, [&](const QString& name)
    {
        QFile file(m_folder->filePath(u"downloads/"_s + name));
        return file.open(QIODevice::ReadOnly) && file.readAll() == DownloadBytes;
    });
}

QString SelfTest::savesDownload()
{
    m_server.tell(m_a, "download");
    if (!waitFor([&]() { return hasSaved(1); })) { return u"the file did not arrive. Found: "_s + savedFiles().join(u", "_s); }
    const QString first = savedFiles().constFirst();
    // The second one must not replace the first. Nobody has clicked for it, so on Linux it needs a yes. Edge knows that it is the app's own.
    m_server.tell(m_a, "download");
    if constexpr (!OnWindows)
    {
        if (!waitFor([&]() { return pressInMessage(u"Save"_s); })) { return u"no message offers to save the second file"_s; }
    }
    if (!waitFor([&]() { return hasSaved(2); })) { return u"a second download did not get a name of its own. Found: "_s + savedFiles().join(u", "_s); }
    if (!savedFiles().contains(QString(first).replace(u".txt"_s, u" (1).txt"_s))) { return u"the second download has an odd name: "_s + savedFiles().join(u", "_s); }
    return QFile::exists(m_folder->filePath(u"self-test.txt"_s)) ? u"the file name escaped from the folder"_s : QString();
}

QString SelfTest::holdsStrangersFiles()
{
    // A fresh page: a yes from before was for the last one.
    m_hub->selectService(m_a);
    m_server.take(m_a, u"loaded"_s);
    m_hub->reload(true);
    if (!hear(m_a, u"loaded"_s)) { return u"the page did not reload"_s; }
    const qsizetype before = savedFiles().size();
    m_server.tell(m_a, "drop");
    if (!waitFor([&]() { return hasSaved(before + 1); })) { return u"the first file did not arrive. Found: "_s + savedFiles().join(u", "_s); }
    waitFor([]() { return false; }, 1500);                  // For the other two.
    if (savedFiles().size() != before + 1) { return u"a frame of another site saved %1 files without a click"_s.arg(savedFiles().size() - before); }
    if (!waitFor([&]() { return pressInMessage(u"Save"_s); })) { return u"no message offers to save the others"_s; }
    return waitFor([&]() { return hasSaved(before + 3); }) ? QString() : u"the others did not arrive after a yes. Found: "_s + savedFiles().join(u", "_s);
}

QString SelfTest::sleepsAndWakes()
{
    // A fresh page, signed in from the start.
    m_hub->selectService(m_a);
    m_server.take(m_a, u"loaded"_s);
    m_hub->reload(true);
    if (!hear(m_a, u"loaded"_s)) { return u"the page did not reload"_s; }
    notePages();
    m_hub->selectService(m_b);
    // Right after a reload Edge may still name the process of the page before, which is about to end. So two answers have to agree.
    QList<qint64> before;
    const bool isSeen = waitFor([&]()
    {
        const QList<qint64> last = std::exchange(before, processesOf(m_a, AnswerMs));
        return !before.isEmpty() && before == last && isRunning(before.first());
    }, StepMs, OnWindows ? StaleMs : TurnMs);
    if (!isSeen) { return u"the page's process cannot be seen"_s; }
    const QString besides = ask(m_a, "signInBeside", u"beside"_s).value_or(QString());

    // An app with a download stays awake, and Windows looks at a new file before it lets the download end.
    if (const qint64 since = m_clock.elapsed(); !waitFor([&]() { return !m_hub->isDownloading(m_a); })) { return u"a download that is complete still counts as running"_s; }
    else if (const qint64 took = m_clock.elapsed() - since; took > 500) { print(u"      the download from before ended %1 s after its file was complete"_s.arg(took / 1000.0, 0, 'f', 1)); }

    if (const QString problem = fallAsleep(m_a); !problem.isEmpty()) { return problem; }
    if (!processesGone(QSet<qint64>(before.cbegin(), before.cend()))) { return u"its process is still running"_s; }

    m_server.forget(m_a);
    m_hub->selectService(m_a);
    const QString problem = comesBack(m_a);
    notePages();
    if (!problem.isEmpty()) { return u"it woke up with "_s + problem; }
    if (const QString now = ask(m_a, "seeBeside", u"beside"_s).value_or(u"no answer"_s); now != besides)
    {
        return u"its sign-in at another site was \"%1\" and is \"%2\" now"_s.arg(besides, now);
    }
    if (!besides.contains(u'=')) { print(u"      the engine keeps nothing for a site inside another one, so a sign-in there was not tried"_s); }
    const QString allowed = ask(m_a, "allowed", u"allowed"_s).value_or(u"no answer"_s);
    return allowed == "granted"_L1 ? QString() : u"its permission to notify was lost: \"%1\""_s.arg(allowed);
}

QString SelfTest::wakesAtOnce()
{
    // The old page's profile is still closing its files when the new page wants them.
    QStringList problems;
    QMap<QString, int> lost;
    for (int round = 1; round <= Wakings; ++round)
    {
        // Anew each time, so that a round tells of itself and not of the one before.
        if (const QString problem = signIn(m_a); !problem.isEmpty()) { return u"round %1: %2"_s.arg(round).arg(problem); }
        m_hub->selectService(m_b);
        if (const QString problem = fallAsleep(m_a); !problem.isEmpty()) { return u"round %1: %2"_s.arg(round).arg(problem); }
        expect({ m_a });
        m_hub->selectService(m_a);
        const QString problem = comesBack(m_a);
        if (!problem.isEmpty()) { ++lost[problem]; }
        if (!m_hub->services().view(m_a)) { return u"round %1: the app did not wake up"_s.arg(round); }
    }
    notePages();
    int failed = 0;
    for (auto one = lost.cbegin(); one != lost.cend(); ++one)
    {
        failed += one.value();
        problems.append(u"%1 times %2"_s.arg(one.value()).arg(one.key()));
    }
    if (failed > 0) { return u"%1 of %2 times it was not signed in: "_s.arg(failed).arg(Wakings) + problems.join(u"; "_s); }
    return judgeNotes();
}

/** The app may be signed in by luck. Whether the program waits for the old page's cookie file, only its notes tell. */
QString SelfTest::judgeNotes()
{
    static const QRegularExpression look(u"cookie file (\\w+) after (\\d+) ms, try (\\d+)"_s);
    int openings = 0;
    int again = 0;
    int longest = 0;
    for (const QString& note : std::as_const(s_notes))
    {
        const QRegularExpressionMatch found = look.match(note);
        if (!found.hasMatch() || note.contains(m_held)) { continue; }
        const bool isNew = note.contains(m_c); // The third app has never been open before.
        if (found.captured(1) == "missing"_L1 && !isNew) { return u"the program does not find the app's cookie file"_s; }
        ++(found.captured(3) == "1"_L1 ? openings : again);
        longest = std::max(longest, found.captured(2).toInt());
    }
    if (openings > 0) { print(u"      opened %1 times, after %2 ms at most for the cookie file, and %3 times once more"_s.arg(openings).arg(longest).arg(again)); }
    return {};
}

QString SelfTest::wakesTwo()
{
    m_hub->selectService(m_c);
    if (!hear(m_c, u"loaded"_s)) { return u"the third app did not load"_s; }
    QStringList problems;
    for (int round = 1; round <= DoubleWakings; ++round)
    {
        for (const QString& app : { m_a, m_b })
        {
            if (const QString problem = signIn(app); !problem.isEmpty()) { return u"round %1: %2"_s.arg(round).arg(problem); }
        }
        m_hub->selectService(m_c);
        for (const QString& app : { m_a, m_b }) { m_hub->sleepService(app); }
        for (const QString& app : { m_a, m_b })
        {
            if (const QString problem = fallAsleep(app); !problem.isEmpty()) { return u"round %1: %2"_s.arg(round).arg(problem); }
        }
        expect({ m_a, m_b });
        m_hub->selectService(m_b);
        m_hub->selectService(m_a);
        for (const QString& app : { m_a, m_b })
        {
            if (const QString problem = comesBack(app); !problem.isEmpty()) { problems.append(u"round %1, %2: %3"_s.arg(round).arg(app, problem)); }
        }
    }
    notePages();
    m_hub->setServiceEnabled(m_c, false);
    return problems.isEmpty() ? judgeNotes() : problems.join(u"; "_s);
}

QString SelfTest::sharesOneSignIn()
{
    for (const QString& app : { m_mail, m_calendar })
    {
        m_hub->setServiceEnabled(app, true);
        m_hub->selectService(app);
        if (!hear(app, u"loaded"_s)) { return app + u" did not load"_s; }
    }
    s_notes.clear();                                        // This profile was new.
    QStringList problems;
    for (int round = 1; round <= SharedWakings; ++round)
    {
        if (const QString problem = signIn(m_mail); !problem.isEmpty()) { return u"round %1: %2"_s.arg(round).arg(problem); }
        m_signedIn.insert(m_calendar, m_signedIn.value(m_mail));
        // One sleeps while the other one is awake, and then both.
        for (const QStringList& sleepers : { QStringList { m_calendar }, QStringList { m_mail }, QStringList { m_mail, m_calendar } })
        {
            m_hub->selectService(m_b);
            for (const QString& app : sleepers)
            {
                if (const QString problem = fallAsleep(app); !problem.isEmpty()) { return u"round %1, %2: %3"_s.arg(round).arg(app, problem); }
            }
            expect(sleepers);
            for (const QString& app : sleepers) { m_hub->selectService(app); }
            for (const QString& app : sleepers)
            {
                if (const QString problem = comesBack(app); !problem.isEmpty()) { problems.append(u"round %1, %2 after %3: %4"_s.arg(round).arg(app, sleepers.join(u" and "_s), problem)); }
            }
        }
    }
    notePages();
    for (const QString& app : { m_mail, m_calendar }) { m_hub->setServiceEnabled(app, false); }
    return problems.isEmpty() ? judgeNotes() : problems.join(u"; "_s);
}

/** As a backup does it, just when the app wakes up. It takes a while until the program gives up, and other checks run meanwhile. */
QString SelfTest::takesTheFile()
{
#ifdef Q_OS_WIN
    m_hub->selectService(m_held);
    if (!hear(m_held, u"loaded"_s)) { return u"the app did not load"_s; }
    if (const QString problem = signIn(m_held); !problem.isEmpty()) { return problem; }
    m_hub->selectService(m_a);
    if (const QString problem = fallAsleep(m_held); !problem.isEmpty()) { return problem; }
    const QDir profiles(m_folder->filePath(u"data/profiles/EBWebView"_s));
    const QStringList folders = profiles.entryList({ u'*' + m_held }, QDir::Dirs);
    if (folders.size() != 1) { return u"%1 folders have the name of its profile"_s.arg(folders.size()); }
    const QString path = QDir::toNativeSeparators(profiles.filePath(folders.constFirst() + u"/Network/Cookies"_s));
    HANDLE file = INVALID_HANDLE_VALUE;
    const auto take = [&]()
    {
        file = CreateFileW(reinterpret_cast<const wchar_t*>(path.utf16()), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        return file != INVALID_HANDLE_VALUE;
    };
    if (!waitFor(take)) { return u"the file of its cookies was not to be had"_s; }
    // Given back as soon as somebody is told, and so before the next try.
    ServiceManager& services = m_hub->services();
    QObject::connect(&services, &ServiceManager::stateChanged, &services, [this, file](const QString& id)
    {
        if (id != m_held || m_isToldOfTheFile || m_hub->services().state(id).reason != LoadFailure::InUse) { return; }
        m_isToldOfTheFile = true;
        CloseHandle(file);
    });
    expect({ m_held });
    m_hub->selectService(m_held);
    m_hub->selectService(m_a);
#endif
    return {};
}

QString SelfTest::saysWhoHasTheFile()
{
    if (!waitFor([&]() { return m_isToldOfTheFile; }))
    {
        for (const QString& note : std::as_const(s_ofHeld)) { print(u"      "_s + note); }
        return m_server.take(m_held, u"loaded"_s) ? u"the app was opened without its sign-in"_s : u"nobody was told"_s;
    }
    const QString problem = comesBack(m_held);
    m_hub->setServiceEnabled(m_held, false);
    return problem.isEmpty() ? QString() : u"after the file was free again: "_s + problem;
}

QString SelfTest::rebuildsPage()
{
    // A page that hangs gets no further by loading again, so "Reload" closes it and opens another in the same breath.
    m_hub->selectService(m_a);
    for (int round = 0; round <= Rebuildings; ++round)
    {
        const bool hasPopup = round > 0;
        if (const QString problem = signIn(m_a); !problem.isEmpty()) { return problem; }
        m_server.take(m_a, u"popupHad"_s);
        if (hasPopup && ask(m_a, "popup", u"popup"_s) != "opened"_L1) { return u"the pop-out did not open"_s; }
        const QPointer<WebView> old = m_hub->services().view(m_a);
        if (!ask(m_a, "hang", u"hang"_s)) { return u"the page stopped answering"_s; }
        expect({ m_a });
        m_hub->reload(false);
        const QString problem = comesBack(m_a);
        notePages();
        if (!problem.isEmpty())
        {
            const std::optional<QString> popup = m_server.take(m_a, u"popupHad"_s);
            const QString later = keepsSession(m_a);
            print(u"      the old page had %1, its pop-out %2. The new page has them %3."_s
                      .arg(namesIn(m_signedIn.value(m_a)), popup ? namesIn(*popup) : hasPopup ? u"did not load"_s : u"was not open"_s,
                           later.isEmpty() ? u"by now"_s : u"not even after %1 s: "_s.arg(BackMs / 1000) + later));
            return problem + (hasPopup ? u", in round %1 with a pop-out"_s.arg(round) : QString());
        }
        if (old) { return u"the page that hangs is still there"_s; }
        if (m_hub->popupCount(m_a) != 0) { return u"the pop-out of the page that hangs is still there"_s; }
    }
    return {};
}

/** As after an update of Edge: every page goes, and the next ones come in another browser process. */
QString SelfTest::changesTheEngine()
{
    m_server.take(m_b, u"loaded"_s);
    m_hub->setServiceEnabled(m_b, true);
    m_hub->selectService(m_b);
    if (!hear(m_b, u"loaded"_s)) { return u"the second app did not load"_s; }
    for (const QString& app : { m_a, m_b })
    {
        if (const QString problem = signIn(app); !problem.isEmpty()) { return problem; }
    }
    expect({ m_a, m_b });
    if (!m_hub->services().reopenPages([this]() { m_engine->restart(); })) { return u"the pages did not want to close"_s; }
    QStringList problems;
    for (const QString& app : { m_a, m_b })
    {
        if (const QString problem = comesBack(app); !problem.isEmpty()) { problems.append(app + u": "_s + problem); }
    }
    notePages();
    return problems.isEmpty() ? judgeNotes() : problems.join(u"; "_s);
}

/** As "Quit" does it. */
QString SelfTest::endHub()
{
    bool ends = false;
    QObject::connect(m_hub.get(), &HubApp::quitRequested, m_hub.get(), [&ends]() { ends = true; });
    m_hub->quit();
    if (!waitFor([&]() { return ends; })) { return u"the program did not end"_s; }
    m_hub.reset();
    return {};
}

QString SelfTest::startsAgain()
{
    for (int round = 1; round <= Restarts; ++round)
    {
        for (const QString& app : { m_a, m_b })
        {
            if (const QString problem = signIn(app); !problem.isEmpty()) { return u"round %1: %2"_s.arg(round).arg(problem); }
        }
        if (const QString problem = endHub(); !problem.isEmpty()) { return u"round %1: %2"_s.arg(round).arg(problem); }
#ifdef Q_OS_WIN
        // Once without it, as when somebody is in a hurry.
        if (round > 1 && isEncrypting())
        {
            QElapsedTimer taken;
            taken.start();
            m_vault->end(EncryptAll);
            if (!isEncrypted(m_a) || !isEncrypted(m_b)) { return u"round %1: the program has ended, and the apps are not encrypted"_s.arg(round); }
            print(u"      all apps were encrypted %1 ms after the end"_s.arg(taken.elapsed()));
        }
        m_isHasty = round == Restarts;                      // For the checks that follow.
#endif
        expect({ m_a, m_b });
        if (const QString problem = openHub(); !problem.isEmpty()) { return u"round %1: %2"_s.arg(round).arg(problem); }
        QStringList problems;
        for (const QString& app : { m_b, m_a })
        {
            m_hub->selectService(app);
            // What was only for this session of the browser is meant to be gone.
            if (const QString problem = comesBack(app, true); !problem.isEmpty()) { problems.append(app + u": "_s + problem); }
        }
        notePages();
        if (!problems.isEmpty()) { return u"round %1: %2"_s.arg(round).arg(problems.join(u"; "_s)); }
    }
    m_hub->selectService(m_a);
    m_hub->setServiceEnabled(m_b, false);                   // It asks the page first.
    if (!waitFor([&]() { return !m_hub->services().view(m_b); })) { return u"the page of the second app did not close"_s; }
    return judgeNotes();
}

QString SelfTest::asksBeforeAForm()
{
    m_hub->selectService(m_a);
    const int before = m_server.orders();
    if (!ask(m_a, "order", u"loaded"_s) || m_server.orders() != before + 1) { return u"the form did not get through"_s; }
    const auto question = []() -> Box*
    {
        for (QWidget* const window : QApplication::topLevelWidgets())
        {
            if (auto* const box = qobject_cast<Box*>(window); box && box->isVisible()) { return box; }
        }
        return nullptr;
    };
    for (const bool agrees : { false, true })
    {
        m_hub->reload(false);
        waitFor([&]() { return question() || m_server.orders() > before + 1; });
        if (m_server.orders() > before + 1) { return u"the form was sent again without a question"_s; }
        Box* const box = question();
        if (!box) { return u"the page was not reloaded, and nobody was asked"_s; }
        (agrees ? box->buttons().constLast() : box->buttons().constFirst())->click();
        if (!agrees && !ask(m_a, "ping", u"ping"_s)) { return u"the page stands still after a no"_s; }
        if (agrees && !hear(m_a, u"loaded"_s)) { return u"the page did not reload after a yes"_s; }
        if (const int sent = m_server.orders() - before - 1; sent != int(agrees)) { return u"after a %1 the form was sent %2 times more"_s.arg(agrees ? u"yes"_s : u"no"_s).arg(sent); }
    }
    // An app that wakes up has no yes either. The checks that follow reload this page, so they need it without the form.
    m_hub->selectService(m_b);
    if (const QString problem = fallAsleep(m_a); !problem.isEmpty()) { return problem; }
    expect({ m_a });
    m_hub->selectService(m_a);
    if (!hear(m_a, u"loaded"_s)) { return u"the app did not wake up"_s; }
    return m_server.orders() == before + 2 ? QString() : u"the form was sent again when the app woke up"_s;
}

QString SelfTest::survivesCycles()
{
    QSet<qint64> closed;
    for (int cycle = 1; cycle <= Cycles; ++cycle)
    {
        m_server.take(m_b, u"loaded"_s);
        m_hub->setServiceEnabled(m_b, false);
        if (!waitFor([&]() { return !m_hub->services().view(m_b); })) { return u"cycle %1: the page did not close"_s.arg(cycle); }
        m_server.forget(m_b);
        m_hub->setServiceEnabled(m_b, true);
        m_hub->selectService(m_b);
        if (!hear(m_b, u"loaded"_s)) { return u"cycle %1: the page did not load"_s.arg(cycle); }
        for (const qint64 pid : processesOf(m_b)) { closed.insert(pid); }
        notePages();
        m_hub->selectService(m_a);
    }
    m_hub->setServiceEnabled(m_b, false);
    if (closed.isEmpty()) { return u"the pages had no processes"_s; }
    return processesGone(closed) ? QString() : u"page processes are still running after their pages were closed"_s;
}

QString SelfTest::survivesCrash()
{
    // The pages go in the middle of what they have open: frames, a notification and a question.
    m_server.take(m_b, u"loaded"_s);
    m_hub->setServiceEnabled(m_b, true);
    m_hub->selectService(m_b);
    if (!hear(m_b, u"loaded"_s)) { return u"the second app did not load"_s; }
    // As before standby, which a computer with an empty battery does not wake up from.
    for (const QString& app : { m_a, m_b })
    {
        if (const QString problem = signIn(app); !problem.isEmpty()) { return problem; }
    }
    m_hub->saveNow();
    waitFor([]() { return false; }, CopyMs);
    m_server.tell(m_a, "notify");
    if (!waitFor([&]() { return isAlerting(m_a); })) { return u"the notification never reached the app"_s; }
    QSet<qint64> pages;
    for (const QString& app : { m_a, m_b })
    {
        for (const qint64 pid : processesOf(app)) { pages.insert(pid); }
        if (WebView* const view = m_hub->services().view(app)) { view->queryGuestState(true, AnswerMs, [](const GuestState&) {}); }
    }
    if (pages.isEmpty()) { return u"the pages had no processes"_s; }
    // The app on screen is back with a new page a moment later, which must neither hide the end of the old one nor go unheard.
    const QPointer<WebView> behind = m_hub->services().view(m_a);
    const QPointer<WebView> shown = m_hub->services().view(m_b);
    expect({ m_a, m_b });
    for (const qint64 pid : std::as_const(pages)) { endBrowserOf(pid); }
    if (!processesGone(pages)) { return u"the pages could not be ended"_s; }
    if (!waitFor([&]() { return !behind && !shown; })) { return u"the program did not notice"_s; }

    // The one on screen comes back by itself, the other one when somebody wants it.
    QStringList problems;
    for (const QString& app : { m_b, m_a })
    {
        m_hub->selectService(app);
        if (app == m_a && !m_hub->services().view(app)) { m_hub->reload(false); }
        const std::optional<QString> found = hear(app, u"loaded"_s);
        if (!found || ask(app, "ping", u"ping"_s) != "pong"_L1)
        {
            return u"the app %1 did not come back: "_s.arg(app == m_b ? u"on screen"_s : u"in the background"_s) + m_hub->services().state(app).error;
        }
        QStringList words = missing(app, *found);
        // Nobody can have Edge write that. It does so by itself, within a minute or when the page closes. But the one before came from the disk.
        const QStringList values = m_values.value(app);
        if (OnWindows && found->section(u'|', 1) == values.value(values.size() - 2) && words.removeAll(u"localStorage"_s) > 0)
        {
            print(u"      %1 has lost its latest localStorage, and has the one before it"_s.arg(app));
        }
        if (!words.isEmpty()) { describeLoss(app, *found); problems.append(u"%1 has lost %2"_s.arg(app, words.join(u" and "_s))); }
    }
    notePages();
    if (problems.isEmpty()) { m_hub->setServiceEnabled(m_b, false); } // Else both are to sign in once more.
    return problems.join(u"; "_s);
}

/** Whatever the check before has left of it. */
QString SelfTest::showSecond()
{
    m_hub->selectService(m_a);
    m_hub->setServiceEnabled(m_b, false);                   // It asks the page first.
    const auto isGone = [&]() { return m_hub->services().state(m_b).status == ServiceStatus::Disabled && !m_hub->services().view(m_b); };
    if (!waitFor(isGone)) { return u"the page of the second app did not close"_s; }
    expect({ m_b });
    m_hub->setServiceEnabled(m_b, true);
    m_hub->selectService(m_b);
    return hear(m_b, u"loaded"_s) ? QString() : u"the second app did not load"_s;
}

/** In both apps, and nobody touches it again. Many a sign-in is like that. */
QString SelfTest::storesOnce()
{
    for (const QString& app : { m_a, m_b })
    {
        m_once.insert(app, ask(app, "storeOnce", u"once"_s).value_or(QString()));
        if (!m_once.value(app).startsWith(app + u'.')) { return u"%1 could not store something once"_s.arg(app); }
    }
    return {};
}

/** LevelDB may have the newest values in its log and still have lost this, see engine/common/StorageLogs.h. Says what went wrong. */
QString SelfTest::stillHas(const QString& app)
{
    const QString found = ask(app, "once", u"once"_s).value_or(u"no answer"_s);
    if (found == m_once.value(app)) { return {}; }
    if (!m_lost.contains(app)) { m_lost.append(app); }
    describeStorageOf(app);
    return u"what it stored only once is missing in localStorage (%1)"_s.arg(found);
}

/** The program ends as usual, with both apps signed in anew, and starts again. `between`: says what went wrong. */
QString SelfTest::endsAndStarts(const std::function<QString()>& between)
{
    for (const QString& app : { m_a, m_b }) { if (const QString problem = signIn(app); !problem.isEmpty()) { return problem; } }
    if (const QString problem = endHub(); !problem.isEmpty()) { return problem; }
    if (const QString problem = between(); !problem.isEmpty()) { return problem; }
    expect({ m_a, m_b });
    if (const QString problem = openHub(); !problem.isEmpty()) { return problem; }
    QStringList problems;
    for (const QString& app : { m_b, m_a })
    {
        m_hub->selectService(app);
        const QString missed = comesBack(app, true);
        if (const QString problem = missed.isEmpty() ? stillHas(app) : missed; !problem.isEmpty()) { problems.append(app + u": "_s + problem); }
    }
    notePages();
    return problems.join(u"; "_s);
}

/**
 * A browser that is ended by force is seldom just between two calls: see engine/common/StorageLogs.h. So here half a record is put behind what
 * the second app has stored, and one into the list of files of the first. The start after that has everything in any case, and it is the next one
 * that tells: without the remedy the second app would miss its newest value then, and the first app what it stored only once.
 */
QString SelfTest::survivesHalfARecord()
{
    if (const QString problem = showSecond(); !problem.isEmpty()) { return problem; }
    if (const QString problem = storesOnce(); !problem.isEmpty()) { return problem; }
    const QString first = endsAndStarts([&]()
    {
        for (const QString& app : { m_a, m_b })
        {
            const bool isCut = waitFor([&]() { return cutStorageShort(profileOf(app), app == m_a ? Cut::List : Cut::Log); });
            if (!isCut) { return u"half a record could not be put behind what %1 has stored"_s.arg(app); }
        }
        return QString();
    });
    if (!first.isEmpty()) { return u"the first start: "_s + first; }
    const auto noticed = std::ranges::count_if(std::as_const(s_notes), [](const QString& note) { return note.contains(HalfIsOff); });
    if (m_isMended && noticed < 2) { return u"the program has noticed it with %1 of 2 apps"_s.arg(noticed); }
    if (const QString second = endsAndStarts([]() { return QString(); }); !second.isEmpty()) { return u"the second start: "_s + second; }
    // Without the remedy both should have lost something. Should Edge know better than LevelDB, its files say how.
    if (!m_isMended) { for (const QString& app : { m_a, m_b }) { describeStorageOf(app); } }
    m_hub->setServiceEnabled(m_b, false);
    return {};
}

/** One browser ended by force together with the program, and a start; then a normal end, and another start. */
QString SelfTest::endsByForce(Losses& seen)
{
    for (const QString& app : { m_a, m_b }) { if (const QString problem = signIn(app); !problem.isEmpty()) { return problem; } }
    m_hub->saveNow();
    // Edge writes what pages store after five seconds, or in its last moment.
    const int pause = seen.ends % 4 == 3 ? QRandomGenerator::global()->bounded(4500, 5500) : QRandomGenerator::global()->bounded(CopyMs, CopyMs + 200);
    waitFor([]() { return false; }, pause);
    QSet<qint64> pages;
    for (const QString& app : { m_a, m_b }) { for (const qint64 pid : processesOf(app)) { pages.insert(pid); } }
    if (pages.isEmpty()) { return u"the pages had no processes"_s; }
    for (const qint64 pid : std::as_const(pages)) { endBrowserOf(pid); }
    m_hub.reset();                                          // At once, or it would open the page on screen anew.
    ++seen.ends;
    if (!processesGone(pages)) { return u"the pages could not be ended"_s; }
    for (const QString& app : { m_a, m_b })
    {
        const QString database = storageOf(profileOf(app)).constFirst();
        if (!waitFor([&]() { return !isDatabaseOpen(database); })) { return u"somebody still has open what %1 has stored"_s.arg(app); }
        const auto count = [&](const QString& what, const LogEnd& end, int& broken)
        {
            if (end.brokenAt < 0) { return; }
            ++broken;
            print(u"      end %1, after %2 ms: %3's %4 is broken at %5 of %6 bytes"_s.arg(QString::number(seen.ends), QString::number(pause), app, what,
                                                                                         QString::number(end.brokenAt), QString::number(end.bytes)));
        };
        count(u"log"_s, endOfLog(database), seen.logs);
        count(u"list of files"_s, endOfList(database), seen.lists);
    }

    expect({ m_a, m_b });
    if (const QString problem = openHub(); !problem.isEmpty()) { return problem; }
    QStringList problems;
    for (const QString& app : { m_b, m_a })
    {
        m_hub->selectService(app);
        const std::optional<QString> found = hear(app, u"loaded"_s);
        if (!found) { return app + u" did not come back: "_s + m_hub->services().state(app).error; }
        const QString value = found->section(u'|', 1);
        const QStringList& values = m_values[app];
        if (value == values.constLast()) { ++seen.newest; }
        else if (value != values.value(values.size() - 2))  // The page had got it from the disk, so that much has to be there.
        {
            describeLoss(app, *found);
            problems.append(u"%1 has in localStorage %2"_s.arg(app, signInOf(app, value)));
            continue;
        }
        if (const QString problem = stillHas(app); !problem.isEmpty()) { problems.append(app + u": "_s + problem); }
    }
    notePages();
    if (!problems.isEmpty()) { return u"after an end by force, "_s + problems.join(u"; "_s); }
    const QString problem = endsAndStarts([&]()
    {
#ifdef Q_OS_WIN
        if (isEncrypting()) { m_vault->end(EncryptAll); }
#endif
        return QString();
    });
    return problem.isEmpty() ? QString() : u"after an end by force, a start and a normal end, "_s + problem;
}

/**
 * For the lab, as often as there is time for, until the first loss. What a page has stored in the last seconds before the end by force may be
 * lost, once. "unmended" is what Edge makes of it alone, and "mended" is with beginNewLogs().
 */
QString SelfTest::losesNothing()
{
    if (const QString problem = showSecond(); !problem.isEmpty()) { return problem; }
    if (const QString problem = storesOnce(); !problem.isEmpty()) { return problem; }
    // So that what an app had before an end by force has always come from the disk.
    if (const QString problem = endsAndStarts([]() { return QString(); }); !problem.isEmpty()) { return u"before any end by force, "_s + problem; }
    Losses seen;
    QString problem;
    while (problem.isEmpty() && m_clock.elapsed() < LastLossMs)
    {
        s_notes.removeIf([](const QString& note) { return !note.contains(EndedWhileWriting); }); // Those of one round are enough.
        problem = endsByForce(seen);
    }
    print(u"      %1, %2: a browser with two apps was ended by force %3 times. %4 logs and %5 lists of files were broken then, "
          "and %6 times an app had its newest value"_s
              .arg(m_isMended ? u"mended"_s : u"unmended"_s, isEncrypting() ? u"encrypted"_s : u"not encrypted"_s, QString::number(seen.ends),
                   QString::number(seen.logs), QString::number(seen.lists), QString::number(seen.newest)));
    return problem;
}

QString SelfTest::refusesCertificate()
{
    // NSS loads its parts when the first certificate arrives, and Chromium ends the whole program when one is missing.
    print(u"      next: an https page. If the test ends here, a part of the NSS library is missing."_s);
    m_hub->selectService(m_secure);
    const auto refused = [&]()
    {
        const ServiceState state = m_hub->services().state(m_secure);
        return !state.error.isEmpty() && !state.offline;
    };
    waitFor([&]() { return m_untrusted.trusted() || refused(); });
    if (m_untrusted.trusted()) { return u"a certificate that nobody vouches for was accepted"_s; }
    if (!m_untrusted.visited() || !refused()) { return u"the page was neither opened nor refused. "_s + m_hub->services().state(m_secure).error; }
    notePages();
    m_hub->selectService(m_a);
    m_hub->setServiceEnabled(m_secure, false);
    return {};
}

QString SelfTest::countsNoClick()
{
    // A page that counts as clicked may open windows, write to the clipboard and hold back whoever wants to leave it.
    m_hub->selectService(m_b);
    m_server.take(m_a, u"loaded"_s);
    m_hub->reloadService(m_a);
    if (!hear(m_a, u"loaded"_s)) { return u"the page did not reload"_s; }
    const QString before = ask(m_a, "touched", u"touched"_s).value_or(u"no answer"_s);
    if (before != "false false"_L1) { return u"the page and its frame count as clicked before anybody asked them anything: "_s + before; }
    for (const bool askUnload : { true, false, true })
    {
        if (!question(m_a, askUnload).answered) { return u"no answer from the page"_s; }
    }
    const QString asked = ask(m_a, "touched", u"touched"_s).value_or(u"no answer"_s);
    if (asked != "false false"_L1) { return u"being asked for drafts counted as a click in the page or its frame: "_s + asked; }
    // On screen the program asks for more, such as what the page has drawn.
    m_hub->selectService(m_a);
    waitFor([]() { return false; }, 500);
    const QString shown = ask(m_a, "touched", u"touched"_s).value_or(u"no answer"_s);
    return shown == "false false"_L1 ? QString() : u"being shown counted as a click in the page or its frame: "_s + shown;
}

QString SelfTest::asksOnScreen()
{
    struct Seen
    {
        QString text;
        bool canType = false;
    };
    QList<Seen> boxes;
    // By a timer: with Qt WebEngine an open box has an event loop of its own, and nothing below goes on before it is answered.
    QTimer person;
    QObject::connect(&person, &QTimer::timeout, &person, [&boxes]()
    {
        for (QWidget* const window : QApplication::topLevelWidgets())
        {
            Box* const box = qobject_cast<Box*>(window);
            if (!box || !box->isVisible()) { continue; }
            QLineEdit* const field = box->findChild<QLineEdit*>();
            boxes.append({ box->text(), field != nullptr });
            if (field) { field->setText(u"typed"_s); }
            box->buttons().constLast()->click();
            return;
        }
    });
    person.start(50);
    m_hub->selectService(m_a);

    // The app itself may ask for something to be typed, and gets it.
    m_server.take(m_a, u"answer"_s);
    const std::optional<QString> own = ask(m_a, "prompt", u"answer"_s, StillMs);
    if (!own) { replacePage(m_a); }
    if (boxes.size() != 1 || !boxes.constFirst().canType) { return u"prompt() brought up no box to type in, and got \"%1\""_s.arg(own.value_or(u"no answer"_s)); }
    if (own != "typed"_L1) { return u"what was typed into the box reached the page as \"%1\""_s.arg(own.value_or(u"no answer"_s)); }

    // A frame of another site may not: its question would look like the app's.
    boxes.clear();
    m_server.take(m_a, u"stranger"_s);
    const std::optional<QString> foreign = ask(m_a, "stranger", u"stranger"_s);
    if (!foreign)
    {
        replacePage(m_a);
        return u"nothing came of the prompt() of another site's frame"_s;
    }
    if (boxes.isEmpty()) { print(u"      the engine itself refuses the boxes of another site's frame"_s); }
    for (const Seen& box : std::as_const(boxes))
    {
        if (box.canType) { return u"a frame of another site can ask for something to be typed: "_s + box.text; }
        if (!box.text.contains("localhost"_L1)) { return u"the box does not name the site of the frame that asks: "_s + box.text; }
    }
    return foreign == "null"_L1 ? QString() : u"the frame of another site got \"%1\""_s.arg(*foreign);
}

/** Somebody says no, sees what the server has for such people, reloads, and then knows the password. */
QString SelfTest::asksForAPassword()
{
    QStringList boxes;
    QStringList behind;                                     // What the program said of the page meanwhile.
    QPointer<Box> shown;
    int came = 0;                                           // One that goes by itself is no answer, and the next one is one too many.
    QElapsedTimer since;
    QTimer person;
    QObject::connect(&person, &QTimer::timeout, &person, [&]()
    {
        for (QWidget* const window : QApplication::topLevelWidgets())
        {
            Box* const box = qobject_cast<Box*>(window);
            if (!box || !box->isVisible()) { continue; }
            if (box != shown) { shown = box; ++came; since.start(); }
            if (since.elapsed() < ThinkMs) { return; }
            boxes.append(box->text());
            behind.append(m_hub->services().state(m_a).error);
            for (QLineEdit* const field : box->findChildren<QLineEdit*>())
            {
                field->setText(field->echoMode() == QLineEdit::Password ? u"secret"_s : u"ann"_s);
            }
            (boxes.size() == 1 ? box->buttons().constFirst() : box->buttons().constLast())->click();
            return;
        }
    });
    person.start(50);
    m_hub->selectService(m_a);
    m_server.take(m_a, u"loaded"_s);                        // Not expect(): this page is there, and waits for what it is to do.
    const auto failed = [&](const QString& what)
    {
        const QString problem = u"%1, after these questions: \"%2\" (%3)"_s.arg(what, boxes.join(u", "_s), m_hub->services().state(m_a).error);
        // Home first. A new page would open where this one is, and be asked again.
        m_server.take(m_a, u"loaded"_s);
        m_hub->goHome();
        if (!hear(m_a, u"loaded"_s, StillMs)) { replacePage(m_a); }
        return problem;
    };
    if (ask(m_a, "private", u"private"_s) != "out"_L1) { return failed(u"what the server shows after a no did not come"_s); }
    const auto isShown = [&]()
    {
        const ServiceState state = m_hub->services().state(m_a);
        return state.error.isEmpty() && !state.blank && state.status == ServiceStatus::Active;
    };
    if (!waitFor(isShown, StillMs)) { return failed(u"what the server shows after a no is not on the screen"_s); }
    m_hub->reload(false);
    if (hear(m_a, u"private"_s) != "in"_L1 || !hear(m_a, u"loaded"_s)) { return failed(u"the page was not let in"_s); }
    const QString asked = boxes.join(u", "_s);
    if (came != 2) { return u"%1 questions instead of two: %2"_s.arg(came).arg(asked); }
    for (const QString& text : std::as_const(boxes))
    {
        if (!text.contains(m_server.address(m_a).authority())) { return u"the box does not say who asks: "_s + text; }
    }
    behind.removeAll(QString());
    return behind.isEmpty() ? QString() : u"while a question was open, the page was said to have failed: "_s + behind.join(u", "_s);
}

QString SelfTest::asksForThisComputer()
{
    QStringList boxes;
    QTimer person;
    QObject::connect(&person, &QTimer::timeout, &person, [&boxes]()
    {
        for (QWidget* const window : QApplication::topLevelWidgets())
        {
            Box* const box = qobject_cast<Box*>(window);
            if (!box || !box->isVisible()) { continue; }
            boxes.append(box->text());
            box->buttons().constLast()->click();
            return;
        }
    });
    person.start(50);
    m_hub->selectService(m_a);
    m_server.take(m_a, u"message"_s);
    const std::optional<QString> result = ask(m_a, "nearby", u"message"_s);
    if (!result) { return u"nobody knows what came of it"_s; }
    if (result == "reached"_L1)
    {
        // An older engine has no such check.
        if (boxes.isEmpty()) { print(u"      this engine lets every page reach servers on this PC"_s); }
        return {};
    }
    if (!boxes.isEmpty()) { return u"refused after a yes to: "_s + boxes.join(u", "_s); }
    return OnWindows ? u"refused without a question"_s : QString();
}

QString SelfTest::neverWaitsForBoxes()
{
    m_hub->selectService(m_b);
    struct Box
    {
        const char* command;
        QLatin1StringView answer;
    };
    // The answers of a box that somebody closes without a word.
    for (const Box& box : { Box { "alert", "nothing"_L1 }, Box { "confirm", "false"_L1 }, Box { "prompt", "null"_L1 } })
    {
        const std::optional<QString> answer = ask(m_a, box.command, u"answer"_s, StillMs);
        if (!answer)
        {
            replacePage(m_a);
            return u"the page stands still after %1()"_s.arg(QLatin1StringView(box.command));
        }
        if (*answer != box.answer) { return u"%1() was answered with \"%2\""_s.arg(QLatin1StringView(box.command), *answer); }
    }
    return {};
}

QString SelfTest::leavesUnseen()
{
    const auto objects = [&]() -> QString
    {
        m_hub->selectService(m_a);
        if (!click(m_a)) { return u"the click did not reach the page"_s; }
        if (!ask(m_a, "veto", u"veto"_s)) { return u"the page stopped answering"_s; }
        m_hub->selectService(m_b);
        // Silence is not a no. The program asks again after it as well.
        GuestState state;
        waitFor([&]() { state = question(m_a); return state.answered || state.vetoesUnload; });
        if (state.vetoesUnload) { return {}; }
        return state.answered ? u"the page does not object to being left"_s : u"the page does not say whether it objects to being left"_s;
    };
    // The page itself, not the app: before that, the program may ask the user, and nobody is here to answer.
    if (const QString problem = objects(); !problem.isEmpty()) { return problem; }
    m_server.take(m_a, u"loaded"_s);
    if (WebView* const view = m_hub->services().view(m_a)) { view->reload(false); }
    if (!hear(m_a, u"loaded"_s, StillMs))
    {
        const QString silence = silenceOf(m_a);
        replacePage(m_a);
        return u"the page stands still when it is reloaded, it gives "_s + silence;
    }

    // By itself it may go or stay, but it has to go on. Until the next page has come the old one is still there, on a busy PC for seconds, and
    // answers like one that stays. So the word of the page counts only where the server was not asked for another, and nothing follows on it.
    constexpr int GoesMs = 1500;
    if (const QString problem = objects(); !problem.isEmpty()) { return problem; }
    m_server.take(m_a, u"loaded"_s);
    const int visits = m_server.visits(m_a);
    m_server.tell(m_a, "leave");
    const bool goes = waitFor([&]() { return m_server.visits(m_a) != visits; }, GoesMs);
    const bool goesOn = goes ? hear(m_a, u"loaded"_s).has_value() : ask(m_a, "ping", u"ping"_s, StillMs) || hear(m_a, u"loaded"_s, 0);
    if (!goesOn)
    {
        const QString silence = silenceOf(m_a);
        replacePage(m_a);
        return (goes ? u"the page has left, and the next one gives "_s : u"the page stands still when it wants to leave, it gives "_s) + silence;
    }
    if constexpr (OnWindows) { print(u"      nobody clicked, so Edge never asked \"Leave this page?\"; only the desktop test tries that"_s); }
    if (goes) { return {}; }

    // It stays, or has not got as far as asking the server. Asleep it does neither, and the checks after this one have a page that is there to stay.
    ask(m_a, "agree", u"agree"_s, StillMs);
    if (const QString problem = fallAsleep(m_a); !problem.isEmpty()) { return problem; }
    expect({ m_a });
    m_hub->selectService(m_a);
    return hear(m_a, u"loaded"_s) ? QString() : u"the app did not wake up"_s;
}

/** On Linux the profile always is, if any is, and it is the folder with the encrypted files that is searched. */
bool SelfTest::isEncrypted([[maybe_unused]] const QString& app) const
{
#ifdef Q_OS_WIN
    const QString profile = ProfileVault::folderOf(app);
    const bool isThere = !QDir(m_folder->filePath(u"data/profiles/EBWebView"_s)).entryList({ u'*' + profile }, QDir::Dirs).isEmpty();
    return !isThere && QFile::exists(m_folder->filePath(u"data/vault/%1.sealed"_s.arg(profile)));
#else
    return isEncrypting();
#endif
}

QStringList SelfTest::filesWith(const QString& folder, const QString& word)
{
    const QByteArray narrow = word.toLatin1();
    const QByteArray wide(reinterpret_cast<const char*>(word.utf16()), word.size() * 2);
    QStringList found;
    for (QDirIterator files(folder, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories); files.hasNext();)
    {
        const QString path = files.next();
        const QByteArray bytes = peek(path);
        if (bytes.contains(narrow) || bytes.contains(wide)) { found.append(QDir(folder).relativeFilePath(path)); }
    }
    return found;
}

/** Whatever a page can store. Asleep, nothing of it can be found on the disk, and awake the page has all of it again. */
QString SelfTest::keepsWhatIsStored()
{
    if (const QString problem = showSecond(); !problem.isEmpty()) { return problem; }
    if (const QString problem = signIn(m_b); !problem.isEmpty()) { return problem; }
    const QString word = m_signedIn.value(m_b).section(u'|', 1);
    const QString all = u"%1|%1|worker"_s.arg(word);
    const std::optional<QString> stored = ask(m_b, "store", u"kept"_s);
    const QString had = stored ? *stored : silenceOf(m_b);
    if (had != all) { return u"the page could not store everything: \"%1\""_s.arg(had); }

    // First where it has to be found, or the search would prove nothing.
    const QString data = m_folder->filePath(u"data"_s);
    const QString open = m_vault->rootOf(ProfileVault::folderOf(m_b));
    QStringList found;
    for (int n = 0; n < 20 && found.isEmpty(); ++n)
    {
        waitFor([]() { return false; }, StillMs / 20);      // The browser writes some of it seconds later.
        found = filesWith(open, word);
    }
    if (found.isEmpty()) { return u"what the page has stored is not found while it is open"_s; }
    const qsizetype before = found.size();
    m_hub->selectService(m_a);
    m_longestTurn = 0;
    if (const QString problem = fallAsleep(m_b); !problem.isEmpty()) { return problem; }
    QElapsedTimer taken;
    taken.start();
    if (isEncrypting())
    {
        if (!waitFor([&]() { return isEncrypted(m_b); })) { return u"the app sleeps and is not encrypted"_s; }
        if constexpr (OnWindows) { print(u"      encrypted %1 ms after its page had gone, %2 of them on purpose"_s.arg(taken.elapsed()).arg(PutAwayMs)); }
        found = filesWith(data, word);
        found.removeIf([](const QString& name) { return name.startsWith("vault/open/"_L1); }); // Where the profiles are shown, to this program alone.
        if (!found.isEmpty()) { return u"what the page has stored can be read in "_s + found.join(u" and "_s); }
        print(u"      while the app was open, %1 files had what it stores, and then none"_s.arg(before));
    }

    const qsizetype noted = s_notes.size();
    expect({ m_b });
    taken.start();
    m_hub->selectService(m_b);
    if (const QString problem = comesBack(m_b); !problem.isEmpty()) { return problem; }
    const qint64 took = taken.elapsed();
    QString way;
    if constexpr (OnWindows) { way = wasBeside(m_b, noted) ? u", with its old page still there"_s : u", with its old page gone"_s; }
    print(u"      awake after %1 ms%2. Meanwhile and before, the windows stood still for %3 ms at most"_s
              .arg(QString::number(took), way, QString::number(m_longestTurn)));
    if (const QString problem = findsAll(m_b, all); !problem.isEmpty()) { return problem; }

    int rounds = 1;
    int beside = 0;
    for (; rounds < m_storedWakings && m_clock.elapsed() < LastRoundMs; ++rounds)
    {
        s_notes.removeIf([](const QString& note) { return !note.contains("Edge has dropped"_L1); }); // Those of one waking are enough.
        const QString problem = storesAndWakes(all, rounds % 2 == 0);
        if (!problem.isEmpty()) { return u"waking %1: %2"_s.arg(QString::number(rounds + 1), problem); }
        if (wasBeside(m_b, 0)) { ++beside; }
    }
    if (rounds > 1)
    {
        print(u"      it woke %1 times more, %2 of them with its old page still there, and had everything each time"_s.arg(rounds - 1).arg(beside));
    }
    return {};
}

/** Whether an app has got its new page while the old one was still there. Else that had gone, and the browser has opened the profile anew. */
bool SelfTest::wasBeside(const QString& app, qsizetype since) const
{
    return std::none_of(s_notes.cbegin() + since, s_notes.cend(),
                        [&](const QString& note) { return note.contains(app) && note.contains("cookie file"_L1); });
}

/**
 * For the lab. A page was silent here once, and it had come while the old one was still there. In two of three quick wakings that has gone by the
 * time that waitFor() looks, so here it looks more often. And everything is stored as if for the first time, as it was then: half a second before.
 */
QString SelfTest::storesAndWakes(const QString& all, bool isToPause)
{
    if (ask(m_b, "empty", u"empty"_s) != "done"_L1) { return u"asked to empty its storage, the page gives "_s + silenceOf(m_b); }
    m_server.take(m_b, u"loaded"_s);
    m_server.tell(m_b, "leave");                            // The service worker has the old page until that goes.
    if (!hear(m_b, u"loaded"_s)) { return u"the page did not reload, it gives "_s + silenceOf(m_b); }
    const std::optional<QString> stored = ask(m_b, "store", u"kept"_s);
    if (stored != all) { return u"the page could not store everything: \"%1\""_s.arg(stored ? *stored : silenceOf(m_b)); }
    if (isToPause) { waitFor([]() { return false; }, StillMs / 20); }
    m_hub->selectService(m_a);
    if (const QString problem = fallAsleep(m_b, 1); !problem.isEmpty()) { return problem; }
    expect({ m_b });
    m_hub->selectService(m_b);
    if (const QString problem = comesBack(m_b); !problem.isEmpty()) { return problem; }
    return findsAll(m_b, all);
}

/** Says what a page that has just woken does not find. The check has failed then, and the lines before that say what would have helped a user. */
QString SelfTest::findsAll(const QString& app, const QString& all)
{
    const auto look = [&]
    {
        const std::optional<QString> found = ask(app, "kept", u"kept"_s);
        return found ? *found : silenceOf(app);
    };
    const QString first = look();
    if (first == all) { return {}; }
    const QString problem = u"awake again, the page has \"%1\" instead of \"%2\""_s.arg(first, all);
    print(u"      "_s + problem);                           // Already now: should the test be stopped in what follows, this is what counts.
    // Each says why there is no page to ask, if there is none.
    const auto tell = [&](const QString& when, const std::function<QString()>& prepare)
    {
        if (m_clock.elapsed() >= LastTryMs) { print(u"      %1: not tried, there is no time left"_s.arg(when)); return; }
        const QString obstacle = prepare();
        const QString found = obstacle.isEmpty() ? look() : obstacle;
        print(u"      %1: %2"_s.arg(when, found == all ? u"everything is there"_s : found));
    };
    tell(u"asked once more"_s, [] { return QString(); });
    tell(u"after a reload"_s, [&]
    {
        expect({ app });
        m_hub->reload(false);
        return comesBack(app);
    });
    tell(u"after it slept for a while"_s, [&]
    {
        m_hub->selectService(m_a);
        if (const QString awake = fallAsleep(app); !awake.isEmpty()) { return awake; }
        waitFor([]() { return false; }, BackMs);            // So that the browser gives the profile up, with all that was open in it.
        expect({ app });
        m_hub->selectService(app);
        return comesBack(app);
    });
    return problem;
}

/** Signed out while it was encrypted: that must not bring the old sign-in back. */
QString SelfTest::forgetsWhatIsEncrypted()
{
    const auto shows = [&]() -> std::optional<QString>
    {
        expect({ m_mail });
        m_hub->setServiceEnabled(m_mail, true);
        m_hub->selectService(m_mail);
        return hear(m_mail, u"loaded"_s);
    };
    const auto hide = [&]()
    {
        m_hub->selectService(m_a);
        m_hub->setServiceEnabled(m_mail, false);
        return waitFor([&]() { return !m_hub->services().view(m_mail); });
    };
    if (!shows()) { return u"the app did not load"_s; }
    if (const QString problem = signIn(m_mail); !problem.isEmpty()) { return problem; }
    if (!hide() || !waitFor([&]() { return isEncrypted(m_mail); })) { return u"the app was not encrypted"_s; }
    if (const QString problem = erase(m_mail); !problem.isEmpty()) { return problem; }
    const QStringList left = QDir(m_folder->filePath(u"data/vault"_s)).entryList({ ProfileVault::folderOf(m_mail) + u".*"_s });
    if (!left.isEmpty()) { return u"there is still "_s + left.join(u" and "_s); }
    const QString found = shows().value_or(u"no page"_s);
    if (!hide()) { return u"the page did not close"_s; }
    return found == "|"_L1 ? QString() : u"after signing out there is still \"%1\""_s.arg(found);
}

/** The program is ended by force, once at each of these moments, and its next start has to find everything. */
QString SelfTest::endsInTheMiddle()
{
    using Step = SealedProfile::Step;
    struct End
    {
        bool isAway;                                        ///< While it encrypts. Else while it gets an app back.
        Step step;
        int count;
        const char* words;
    };
    constexpr std::array Ends { End { true, Step::FileRead, 20, "while it encrypts" },
                                End { true, Step::Sealed, 1, "as soon as an app was encrypted" },
                                End { false, Step::FileWritten, 20, "while it gets an app back" },
                                End { false, Step::Renamed, 1, "as soon as an app was back" } };
    const QString data = m_folder->filePath(u"data"_s);
    for (const End& end : Ends)
    {
        const QString when = u"ended "_s + QLatin1StringView(end.words) + u": "_s;
        for (const QString& app : { m_a, m_b }) { if (const QString problem = signIn(app); !problem.isEmpty()) { return when + problem; } }
        if (const QString problem = endHub(); !problem.isEmpty()) { return when + problem; }
        if (!end.isAway) { m_vault->end(EncryptAll); }
        m_vault.reset();
        QProcess other;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        const QString woken = end.isAway ? QString() : ProfileVault::folderOf(m_b);
        environment.insert(QLatin1StringView(WorkVariable), u"%1|%2|%3|%4"_s.arg(static_cast<int>(end.step)).arg(end.count).arg(woken, data));
        other.setProcessEnvironment(environment);
        other.start(QCoreApplication::applicationFilePath(), { u"--self-test"_s });
        if (!waitFor([&]() { return other.state() == QProcess::NotRunning; })) { return when + u"the other copy of the program did not end"_s; }
        if (other.exitCode() != EndedInTheMiddle) { return when + u"it was over before, with the code %1"_s.arg(other.exitCode()); }
        const QStringList left = QDir(data + u"/vault"_s).entryList({ u"app-*"_s }, QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name);
        print(u"      %1%2"_s.arg(when, left.join(u' ')));
        expect({ m_a, m_b });
        if (const QString problem = openHub(); !problem.isEmpty()) { return when + problem; }
        QStringList problems;
        for (const QString& app : { m_b, m_a })
        {
            m_hub->selectService(app);
            if (const QString problem = comesBack(app, true); !problem.isEmpty()) { problems.append(app + u": "_s + problem); }
        }
        notePages();
        if (!problems.isEmpty()) { return when + problems.join(u"; "_s); }
    }
    return judgeNotes();
}

/**
 * In its last moments a browser takes no page any more, but the file that says that it is there is still its own. The next one starts all the same,
 * waits for that file, and opens by itself the app that was used last. Here that one is encrypted. And here this test has the file, so that the last
 * browser is there for certain, and goes only when a page has waited for it. Without the encryption nobody waits before asking. Edge then says that
 * it is busy, and has to be asked again.
 */
QString SelfTest::waitsForTheLastBrowser()
{
#ifdef Q_OS_WIN
    for (const QString& app : { m_a, m_b }) { if (const QString problem = signIn(app); !problem.isEmpty()) { return problem; } }
    const QString browser = m_folder->filePath(u"data/profiles/EBWebView/"_s);
    const QString name = QDir(browser).entryList({ u'*' + ProfileVault::folderOf(m_a) }, QDir::Dirs).value(0);
    m_hub->selectService(m_b);
    m_hub->setServiceEnabled(m_a, false);
    if (!waitFor([&]() { return !m_hub->services().view(m_a); })) { return u"the page of the first app did not close"_s; }
    if (const QString problem = endHub(); !problem.isEmpty()) { return problem; }
    m_vault->end(EncryptAll);
    if (name.isEmpty() || (m_isToEncrypt && !isEncrypted(m_a))) { return u"the app is not encrypted"_s; }

    // As Chromium opens it.
    HANDLE lock = INVALID_HANDLE_VALUE;
    const std::wstring file = QDir::toNativeSeparators(browser + u"lockfile"_s).toStdWString();
    const auto isOurs = [&]()
    {
        lock = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        return lock != INVALID_HANDLE_VALUE;
    };
    if (!waitFor(isOurs)) { return u"the last browser did not end"_s; }
    const auto release = qScopeGuard([&lock]() { if (lock != INVALID_HANDLE_VALUE) { CloseHandle(lock); } });
    if (!callLastUsed(browser + u"Local State"_s, name)) { return u"it could not be written down which app was used last"_s; }

    expect({ m_b });
    const qsizetype noted = s_notes.size();
    if (const QString problem = openHub(); !problem.isEmpty()) { return problem; }
    const auto count = [noted](QLatin1StringView words)
    {
        return std::count_if(s_notes.cbegin() + noted, s_notes.cend(), [words](const QString& note) { return note.contains(words); });
    };
    const bool isWaitedFor = !m_isToEncrypt || waitFor([&count]() { return count("waits for the last browser to end"_L1) > 0; });
    waitFor([]() { return false; }, LastMomentsMs);
    CloseHandle(std::exchange(lock, INVALID_HANDLE_VALUE));
    QElapsedTimer taken;
    taken.start();
    QStringList problems;
    if (!isWaitedFor) { problems.append(u"no page waited for the last browser"_s); }
    if (const QString problem = comesBack(m_b, true); !problem.isEmpty()) { problems.append(m_b + u": "_s + problem); }
    print(u"      the first page had loaded %1 ms after the last browser was gone, and Edge had refused %2"_s.arg(taken.elapsed()).arg(count("made no page"_L1)));
    expect({ m_a });
    m_hub->setServiceEnabled(m_a, true);
    m_hub->selectService(m_a);
    if (const QString problem = comesBack(m_a, true); !problem.isEmpty()) { problems.append(m_a + u": "_s + problem); }
    notePages();
    return problems.join(u"; "_s);
#else
    return {};
#endif
}

/** With all that the apps have: off as the program does it, with a new start, and on again from the settings. */
QString SelfTest::turnsItOffAndOn()
{
    const QString data = m_folder->filePath(u"data"_s);
    if (!m_hub->services().view(m_b))
    {
        m_hub->setServiceEnabled(m_b, true);
        m_hub->selectService(m_b);
        m_server.take(m_b, u"loaded"_s);
        if (!hear(m_b, u"loaded"_s)) { return u"the second app did not load"_s; }
    }
    for (const QString& app : { m_a, m_b }) { if (const QString problem = signIn(app); !problem.isEmpty()) { return problem; } }
    const auto areBack = [&](const QString& when)
    {
        QStringList problems;
        for (const QString& app : { m_b, m_a })
        {
            m_hub->selectService(app);
            if (const QString problem = comesBack(app, true); !problem.isEmpty()) { problems.append(when + app + u": "_s + problem); }
        }
        notePages();
        return problems.join(u"; "_s);
    };

    if (const QString problem = endHub(); !problem.isEmpty()) { return problem; }
    std::optional<bool> isNoted;
    QObject::connect(m_vault.get(), &ProfileVault::turnedOff, m_vault.get(), [&isNoted](bool needsStart) { isNoted = needsStart; });
    m_vault->turnOff();
    if (!waitFor([&]() { return isNoted.has_value(); }) || !*isNoted) { return u"it could not be written down that the encryption is to stop"_s; }
    expect({ m_a, m_b });
    QElapsedTimer taken;
    taken.start();
    if (const QString problem = openHub(); !problem.isEmpty()) { return u"in the clear: "_s + problem; }
    if (isEncrypting() || !m_vault->state().hasLeft) { return u"the profiles are still encrypted"_s; }
    print(u"      decrypted, and started again, in %1 ms"_s.arg(taken.elapsed()));
    if (const QString problem = areBack(u"in the clear, "_s); !problem.isEmpty()) { return problem; }
    if (!waitFor([&]() { return !QFile::exists(data + u"/vault"_s); })) { return u"there is still "_s + QDir(data + u"/vault"_s).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).join(u" and "_s); }

    bool ends = false;
    QObject::connect(m_hub.get(), &HubApp::restartRequested, m_hub.get(), [&ends]() { ends = true; });
    m_hub->encryptSignIns(true);
    if (!waitFor([&]() { return pressInMessage(u"Encrypt"_s); })) { return u"nobody asks before it is turned on again"_s; }
    if constexpr (OnWindows)                                // The engine goes on, and has it done from now on.
    {
        if (!waitFor([&]() { return isEncrypting(); })) { return u"the encryption could not be turned on again"_s; }
        if (const QString problem = endHub(); !problem.isEmpty()) { return problem; }
        m_vault->end(EncryptAll);
        if (!isEncrypted(m_a) || !isEncrypted(m_b)) { return u"turned on again, the apps are not encrypted at the end of the program"_s; }
    }
    else
    {
        if (!waitFor([&]() { return ends; })) { return u"the program did not start again to encrypt"_s; }
        m_hub.reset();
    }
    expect({ m_a, m_b });
    if (const QString problem = openHub(); !problem.isEmpty()) { return u"encrypted again: "_s + problem; }
    if (!isEncrypting()) { return u"the profiles are not encrypted again"_s; }
    if (const QString problem = areBack(u"encrypted again, "_s); !problem.isEmpty()) { return problem; }
    return QDir(data + u"/profiles"_s).isEmpty() || OnWindows ? judgeNotes() : u"some profiles still lie in the clear"_s;
}

QString SelfTest::closesCleanly()
{
    // With a pop-out open, which is how people quit. Without a click a window opens only from the app on screen.
    m_hub->selectService(m_a);
    if (ask(m_a, "popup", u"popup"_s) != "opened"_L1 || !waitFor([&]() { return m_hub->popupCount(m_a) == 1; })) { return u"the pop-out did not open"_s; }
    notePages();
    m_hub.reset();
    QStringList left;
    const auto areGone = [&]()
    {
        left.clear();
        for (const auto [pid, start] : m_pageProcesses.asKeyValueRange())
        {
            if (isRunning(pid) && (start == 0 || startOf(pid) == start)) { left.append(u"%1 %2"_s.arg(pid).arg(programOf(pid))); }
        }
        return left.isEmpty();
    };
    if (!waitFor(areGone)) { return u"page processes are still running after the app closed: "_s + left.join(u", "_s); }
    m_vault.reset();
#ifdef Q_OS_LINUX
    m_mount.end();
    if (!waitFor([&]() { return m_mount.waitForEnd(0); })) { return u"the helper that shows the encrypted folder is still running"_s; }
    VaultMount::removePlaces(m_folder->filePath(u"data/vault"_s));
#endif
    // The browser process lets go of its files a moment after the last page.
    return waitFor([&]() { return QDir(m_folder->path()).removeRecursively(); }) ? QString() : u"the temporary profile is still in use: "_s + m_folder->path();
}

int SelfTest::run()
{
    m_clock.start();
    m_folder = std::make_unique<QTemporaryDir>(QDir::tempPath() + u"/comms-hub-self-test-XXXXXX"_s);
    if (!m_folder->isValid())
    {
        print(u"FAIL  no temporary folder: "_s + m_folder->errorString());
        return 1;
    }
    m_log.setFileName(m_folder->path() + u".log"_s);
    if (!m_log.open(QIODevice::WriteOnly | QIODevice::Truncate)) { print(u"      the log file could not be created"_s); }
    print(u"Comms Hub "_s + QString::fromLatin1(version()) + u" self-test, log: "_s + QDir::toNativeSeparators(m_log.fileName()));

    QLoggingCategory::setFilterRules(u"hub.signins.debug=true"_s);
    s_handler = qInstallMessageHandler(&SelfTest::keepNote);
    WindowHider hider;
    qApp->installEventFilter(&hider);
    check(u"pictures of every offered kind can be read"_s, &SelfTest::readsPictures);
    const int failuresBefore = m_failures;
    check(u"a page loads"_s, &SelfTest::startApp);
    if (m_failures == failuresBefore && !m_storage.isEmpty())
    {
        check(u"what two apps have stored is there after every end of their browser but its last seconds"_s, &SelfTest::losesNothing);
        check(u"what two apps store is kept, though a browser was ended while it wrote"_s, &SelfTest::survivesHalfARecord);
        check(u"the app closes cleanly with a pop-out open"_s, &SelfTest::closesCleanly);
    }
    else if (m_failures == failuresBefore)
    {
        if constexpr (!OnWindows) { check(u"pages are in their whole sandbox, and other programs are kept out"_s, &SelfTest::keepsProcessesApart); }
        check(u"two apps at one address have separate sessions"_s, &SelfTest::isolatesSessions);
        if constexpr (OnWindows)
        {
            check(u"other programs are kept out of the memory"_s, &SelfTest::keepsOthersOut);
            check(u"other programs are kept out of the folder with the sign-ins"_s, &SelfTest::keepsTheFolder);
        }
        check(u"drafts and unsaved changes are noticed"_s, &SelfTest::asksThePage);
        check(u"frames come and go with their pages"_s, &SelfTest::survivesFrames);
        check(u"a pop-out opens, is refused a permission by default, and closes"_s, &SelfTest::opensPopup);
        check(u"notifications of the app's own site arrive"_s, &SelfTest::countsNotification);
        check(u"the memory of each app is measured"_s, &SelfTest::measuresMemory);
        check(u"links leave the app, and only when somebody wants them to"_s, &SelfTest::interceptsLinks);
        check(u"downloads are saved under safe, unused names"_s, &SelfTest::savesDownload);
        check(u"a frame of another site saves one file, and the others wait for a yes"_s, &SelfTest::holdsStrangersFiles);
        check(u"an app sleeps, frees its process and wakes signed in"_s, &SelfTest::sleepsAndWakes);
        if constexpr (OnWindows) { check(u"another program takes the file of an app's sign-in"_s, &SelfTest::takesTheFile); }
        check(u"an app that wakes at once is signed in, ten times over"_s, &SelfTest::wakesAtOnce);
        check(u"two apps that wake together are signed in, five times over"_s, &SelfTest::wakesTwo);
        check(u"two apps with one sign-in sleep and wake at different moments"_s, &SelfTest::sharesOneSignIn);
        check(u"a reload that gives the app a new page keeps its sign-in"_s, &SelfTest::rebuildsPage);
        check(u"no form is sent again without a yes"_s, &SelfTest::asksBeforeAForm);
        check(u"what the program asks a page never counts as a click"_s, &SelfTest::countsNoClick);
        check(u"a page on screen can ask, and another site's frame in it cannot ask for a password"_s, &SelfTest::asksOnScreen);
        check(u"a server gets a name and a password that are typed, and the box says who asks"_s, &SelfTest::asksForAPassword);
        check(u"a page from the internet needs a yes to reach this PC, if the engine has that check"_s, &SelfTest::asksForThisComputer);
        check(u"a page that nobody sees never waits for a box"_s, &SelfTest::neverWaitsForBoxes);
        check(u"a page that nobody sees goes on, though it objects to being left"_s, &SelfTest::leavesUnseen);
        check(u"what an app has stored is deleted, for one that stays and for one that goes"_s, &SelfTest::erasesData);
        check(u"ten pages come and go without leaving a process"_s, &SelfTest::survivesCycles);
        if constexpr (OnWindows) { check(u"the app says so, and is signed in once the file is free"_s, &SelfTest::saysWhoHasTheFile); }
        check(u"apps stay signed in when the engine is exchanged"_s, &SelfTest::changesTheEngine);
        check(u"ended and started again at once, the apps are signed in, three times over"_s, &SelfTest::startsAgain);
        check(u"apps come back signed in after their processes were ended by force"_s, &SelfTest::survivesCrash);
        check(u"what two apps store is kept, though a browser was ended while it wrote"_s, &SelfTest::survivesHalfARecord);
        check((m_isToEncrypt ? u"an app that sleeps is encrypted, and wakes"_s : u"an app that sleeps wakes"_s) + u" with everything that it has stored"_s, &SelfTest::keepsWhatIsStored);
        if (OnWindows && m_isToEncrypt)
        {
            check(u"an app that is signed out while it is encrypted stays signed out"_s, &SelfTest::forgetsWhatIsEncrypted);
            check(u"the program is ended by force while it encrypts and decrypts, and every app is signed in"_s, &SelfTest::endsInTheMiddle);
        }
        if constexpr (OnWindows) { check(u"started again while the last browser still ends, every app is signed in"_s, &SelfTest::waitsForTheLastBrowser); }
        if (m_isToEncrypt) { check(u"the encryption is turned off and on again, and every app is signed in"_s, &SelfTest::turnsItOffAndOn); }
        // Windows itself checks certificates there, so no package can lack a part of that.
        if constexpr (!OnWindows) { check(u"a page with an untrusted certificate is refused"_s, &SelfTest::refusesCertificate); }
        check(u"the app closes cleanly with a pop-out open"_s, &SelfTest::closesCleanly);
    }
    m_hub.reset();
    print(m_failures == 0 ? u"Every check passed in %1 s."_s.arg(m_clock.elapsed() / 1000)
                          : u"%1 checks failed. The rest passed, or was not run after a failed start."_s.arg(m_failures));
    return m_failures == 0 ? 0 : 1;
}

#ifdef Q_OS_WIN
/**
 * Another copy of the program, for endsInTheMiddle(): encrypts every profile as at "Quit", or gets one back as for an app that wakes, and ends
 * itself on the way with all of its threads, as the Task Manager would.
 */
int workAndEnd(const QStringList& words)
{
    const auto last = static_cast<SealedProfile::Step>(words.value(0).toInt());
    const int count = words.value(1).toInt();
    const QString profile = words.value(2);
    const QString data = words.value(3);
    if (count < 1 || !QDir(data + u"/vault"_s).exists()) { return 1; }
    std::atomic<int> seen = 0;
    ProfileVault vault(data + u"/profiles"_s, VaultPlaces::standard(data), nullptr);
    vault.tryWith({}, [&](SealedProfile::Step step)
    {
        if (step == last && ++seen == count) { TerminateProcess(GetCurrentProcess(), EndedInTheMiddle); }
    });
    QEventLoop loop;
    QObject::connect(&vault, &ProfileVault::opened, &loop, &QEventLoop::quit);
    vault.open();
    loop.exec();
    if (!vault.store()) { return 2; }
    if (profile.isEmpty()) { vault.end(EncryptAll); }
    else
    {
        vault.store()->run(ProfileStore::Task::GetBack, profile, [&](const StoreResult&) { loop.quit(); });
        loop.exec();
    }
    return 3;
}
#endif

} // namespace

int runSelfTest(bool isToEncrypt)
{
#ifdef Q_OS_WIN
    if (const QString work = qEnvironmentVariable(WorkVariable); !work.isEmpty()) { return workAndEnd(work.split(u'|')); }
#endif
    const Watchdog watchdog;
    return SelfTest(isToEncrypt).run();
}

} // namespace hub
