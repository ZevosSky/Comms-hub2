/**
 * @file WebPages.cpp
 * @brief Real pages in the engine of this build. A small server on 127.0.0.1 hands them out and passes on what they should do.
 */
#include "pages/Pages.h"

#include "engine/WebView.h"

#include <QHostAddress>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <csignal>
#endif

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

constexpr int MaxSockets = 64;
constexpr int MaxRequestBytes = 32 * 1024;

/** Each page asks the server for its next command, again and again, and does it at once or with the next click. */
constexpr char PageHtml[] = R"html(<!doctype html>
<meta charset="utf-8"><meta name="color-scheme" content="light dark"><title>Page</title>
<style>body{font:16px sans-serif;margin:0;padding:24px;height:2600px}button{margin:4px;padding:6px 12px}</style>
<h1 id="name"></h1><p id="line">A text to find something in.</p>
<input id="field" aria-label="Field" placeholder="type here"><p id="buttons"></p>
<script>
"use strict";
const app = new URLSearchParams(location.search).get("app") ?? "?";
document.getElementById("name").textContent = app;
document.title = app;
const quiet = (promise) => { promise?.catch?.(() => {}); };
const waiting = [];
const commands = {
    title: (n) => { document.title = n > 0 ? "(" + n + ") " + app : app + " <b>&amp;" + "x".repeat(-n); },
    alert: (n) => { if (Notification.permission === "granted") { new Notification(app + " <b>says</b>", { body: "Message " + n }); } },
    camera: (n) => quiet(navigator.mediaDevices?.getUserMedia({ audio: n % 2 === 0, video: true })),
    screen: () => quiet(navigator.mediaDevices?.getDisplayMedia()),
    notify: () => quiet(Notification.requestPermission()),
    "pop-out": (n) => { window.open(location.href, "", "width=420,height=320,left=" + 40 * (n % 20)); },
    "full screen": () => quiet(document.documentElement.requestFullscreen()),
    download: (n) => { const link = document.createElement("a"); link.href = "/file?n=" + n; link.download = "file " + n + ".txt"; link.click(); },
    mail: () => { location.href = "mailto:somebody@example.com"; },
    elsewhere: () => { location.href = "http://localhost:" + location.port + "/page?app=" + app; },
    "sign in": () => { location.href = "/secret?app=" + app; },
    hang: (ms) => { const end = Date.now() + ms; while (Date.now() < end) {} },
    close: () => window.close(),
    veto: () => { addEventListener("beforeunload", (event) => event.preventDefault()); },
    draft: (n) => { const field = document.getElementById("field"); field.focus(); if (n > 0) { document.execCommand("insertText", false, "An unsent message"); } else { field.value = ""; } }
};
const needsClick = new Set(["pop-out", "full screen", "screen"]);
for (const name of Object.keys(commands)) {
    const button = document.createElement("button");
    button.textContent = name;
    button.onclick = () => commands[name](1500);
    document.getElementById("buttons").append(button);
}
addEventListener("click", () => { const next = waiting.shift(); if (next) { commands[next[0]](next[1]); } }, true);
(async () => {
    for (;;) {
        try {
            const [name, value] = await (await fetch("/next?app=" + app, { cache: "no-store" })).json();
            if (needsClick.has(name)) { waiting.push([name, value]); } else if (Object.hasOwn(commands, name)) { commands[name](value); }
        } catch { await new Promise((again) => setTimeout(again, 500)); }
    }
})();
</script>
)html";

class PageServer : public QObject
{
public:
    PageServer()
    {
        m_server.setMaxPendingConnections(MaxSockets);
        connect(&m_server, &QTcpServer::newConnection, this, [this]
        {
            while (QTcpSocket* socket = m_server.nextPendingConnection()) { serve(socket); }
        });
    }

    ~PageServer() override
    {
        for (QTcpSocket* socket : m_server.findChildren<QTcpSocket*>()) { socket->disconnect(this); }
    }

    bool listen() { return m_server.listen(QHostAddress::LocalHost); }
    int port() const { return m_server.serverPort(); }
    void setUp(bool up)
    {
        m_up = up;
        if (up) { return; }
        for (QTcpSocket* socket : m_server.findChildren<QTcpSocket*>()) { socket->abort(); }
    }

    void tell(const QString& app, const QByteArray& command)
    {
        // One that is never fetched must not make the list endless.
        if (QList<QByteArray>& waiting = m_commands[app]; waiting.size() < 20) { waiting.append(command); }
        deliver(app);
    }

private:
    void serve(QTcpSocket* socket)
    {
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        if (!m_up) { socket->abort(); return; }
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]
        {
            if (socket->bytesAvailable() > MaxRequestBytes) { socket->abort(); return; }
            if (!socket->peek(MaxRequestBytes).contains("\r\n\r\n")) { return; }
            const QList<QByteArray> line = socket->readLine().split(' ');
            socket->readAll();
            if (line.size() == 3) { answer(*socket, QUrl::fromEncoded(line.at(1))); }
            else { socket->abort(); }
        });
    }

    void answer(QTcpSocket& socket, const QUrl& target)
    {
        const QString path = target.path();
        const QString app = QUrlQuery(target).queryItemValue(u"app"_s);
        if (path == "/page"_L1) { reply(socket, "text/html", PageHtml); }
        else if (path == "/next"_L1)
        {
            m_waiting.insert(app, &socket);
            deliver(app);
        }
        else if (path == "/file"_L1) { reply(socket, "application/octet-stream", "a file of the stress test\n", "Content-Disposition: attachment\r\n"); }
        else if (path == "/secret"_L1) { reply(socket, "text/html", PageHtml, "WWW-Authenticate: Basic realm=\"stress\"\r\n", "401 Unauthorized"); }
        else { reply(socket, "text/plain", {}, {}, "404 Not Found"); }
    }

    void deliver(const QString& app)
    {
        const QPointer<QTcpSocket> socket = m_waiting.value(app);
        QList<QByteArray>& commands = m_commands[app];
        if (!socket || socket->state() != QAbstractSocket::ConnectedState || commands.isEmpty()) { return; }
        m_waiting.remove(app);
        reply(*socket, "application/json", commands.takeFirst());
    }

    static void reply(QTcpSocket& socket, const QByteArray& type, const QByteArray& body, const QByteArray& headers = {}, const QByteArray& status = "200 OK")
    {
        socket.write("HTTP/1.1 " + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size())
                     + "\r\nCache-Control: no-store\r\nConnection: close\r\n" + headers + "\r\n" + body);
        socket.disconnectFromHost();
    }

    QTcpServer m_server;
    bool m_up = true;
    QHash<QString, QList<QByteArray>> m_commands;
    QHash<QString, QPointer<QTcpSocket>> m_waiting;
};

/** The engine of this build, which also tells which pages there are. */
class WatchedEngine : public Engine
{
public:
    WatchedEngine(std::unique_ptr<Engine> engine, QList<QPointer<WebView>>& views) : m_engine(std::move(engine)), m_views(views)
    {
        connect(m_engine.get(), &Engine::outdated, this, &Engine::outdated);
    }
    QString description() const override { return m_engine->description(); }
    bool lacksFixes() const override { return m_engine->lacksFixes(); }
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate& delegate) override
    {
        std::unique_ptr<WebView> view = m_engine->createView(service, delegate);
        m_views.removeIf([](const QPointer<WebView>& one) { return one.isNull(); });
        if (view) { m_views.append(view.get()); }
        return view;
    }
    void releaseProfile(const QString& id) override { m_engine->releaseProfile(id); }
    void deleteProfileData(const QString& id, std::function<void(bool)> done) override { m_engine->deleteProfileData(id, std::move(done)); }
    bool canSlowPages() const override { return m_engine->canSlowPages(); }
    void forgetSession(const QString& id) override { m_engine->forgetSession(id); }
    void writeSignIns(std::function<void()> done) override { m_engine->writeSignIns(std::move(done)); }
    bool reportsOrphanedDownloads() const override { return m_engine->reportsOrphanedDownloads(); }
    QList<qint64> sharedProcessIds() const override { return m_engine->sharedProcessIds(); }
    bool isOutdated() const override { return m_engine->isOutdated(); }
    void restart() override { m_engine->restart(); }

private:
    std::unique_ptr<Engine> m_engine;
    QList<QPointer<WebView>>& m_views;
};

/** Ends the process of a page from outside, as a crash or the system would. Only ever one that the engine named as a page's. */
void endProcess(qint64 id)
{
    if (id <= 1) { return; }                                // Unknown. To the system, 0 and -1 would mean many programs.
#ifdef Q_OS_WIN
    if (const HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, DWORD(id)))
    {
        TerminateProcess(process, 1);
        CloseHandle(process);
    }
#else
    ::kill(pid_t(id), SIGKILL);
#endif
}

class WebPages final : public Pages
{
public:
    bool listen() { return m_server.listen(); }

    std::unique_ptr<Engine> makeEngine(const QString& profiles, QString* problem) override
    {
        std::unique_ptr<Engine> engine = Engine::create({ profiles }, problem);
        return engine ? std::make_unique<WatchedEngine>(std::move(engine), m_views) : nullptr;
    }
    QUrl address(const QString& app) const override { return QUrl(u"http://127.0.0.1:%1/page?app=%2"_s.arg(QString::number(m_server.port()), app)); }

    void tell(const QString& app, const QString& command, int value) override
    {
        if (command == "crash"_L1)
        {
            for (const QPointer<WebView>& view : std::as_const(m_views))
            {
                if (!view || appOf(*view) != app) { continue; }
                for (const qint64 process : view->processIds()) { endProcess(process); }
                return;
            }
            return;
        }
        m_server.tell(app, "[\"" + command.toUtf8() + "\"," + QByteArray::number(value) + "]");
    }

    void setNetwork(bool up) override { m_server.setUp(up); }
    QString appOf(WebView& view) const override { return QUrlQuery(view.url()).queryItemValue(u"app"_s); }
    int alive() const override { return int(std::ranges::count_if(m_views, [](const QPointer<WebView>& one) { return !one.isNull(); })); }

private:
    PageServer m_server;
    QList<QPointer<WebView>> m_views;
};

} // namespace

std::unique_ptr<Pages> makeWebPages(QString* problem)
{
    auto pages = std::make_unique<WebPages>();
    if (pages->listen()) { return pages; }
    *problem = u"No port is free for the test pages."_s;
    return nullptr;
}

} // namespace stress
