/**
 * @file tst_engine_devtools.cpp
 * @brief DevToolsInquiry against a real Chromium: Qt WebEngine speaks the same protocol as Edge, here over a port on 127.0.0.1.
 *
 * A program of its own, because the port is open for all of it. The app itself never opens one. Needs the real engine with its
 * sandbox, so not root.
 */
#include <QTest>

#if __has_include(<QWebEngineView>)
#include "engine/common/DevToolsInquiry.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineView>

#include <memory>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;
using namespace hub;

namespace
{

constexpr int WaitMs = 20000;

quint16 freePort()
{
    QTcpServer server;
    return server.listen(QHostAddress::LocalHost) ? server.serverPort() : quint16(0);
}

/** Pages by their path. 127.0.0.1 and localhost are two sites. */
class Site final : public QTcpServer
{
public:
    Site()
    {
        connect(this, &QTcpServer::newConnection, this, [this]
        {
            while (QTcpSocket* socket = nextPendingConnection())
            {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket]
                {
                    if (!socket->peek(8192).contains("\r\n\r\n")) { return; }
                    const QByteArray path = socket->readAll().split(' ').value(1);
                    const QByteArray body = pages.value(path);
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
        listen(QHostAddress::LocalHost);
    }

    QByteArray own() const { return "http://127.0.0.1:" + QByteArray::number(serverPort()); }
    QByteArray foreign() const { return "http://localhost:" + QByteArray::number(serverPort()); }

    QMap<QByteArray, QByteArray> pages;
};

/** The few parts of a WebSocket that a client of DevTools needs. */
class Wire final : public QObject
{
public:
    bool open(quint16 port)
    {
        QTcpSocket ask;
        ask.connectToHost(QHostAddress::LocalHost, port);
        if (!QTest::qWaitFor([&] { return ask.state() == QAbstractSocket::ConnectedState; }, WaitMs)) { return false; }
        ask.write("GET /json/list HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        QByteArray list;
        if (!QTest::qWaitFor([&] { list += ask.readAll(); return list.contains("webSocketDebuggerUrl") && list.trimmed().endsWith(']'); }, WaitMs)) { return false; }
        const QUrl address(QJsonDocument::fromJson(list.mid(list.indexOf("\r\n\r\n") + 4))[0]["webSocketDebuggerUrl"_L1].toString());

        m_socket.connectToHost(QHostAddress::LocalHost, port);
        if (!QTest::qWaitFor([&] { return m_socket.state() == QAbstractSocket::ConnectedState; }, WaitMs)) { return false; }
        m_socket.write("GET " + address.path().toLatin1() + " HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                       "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: AAAAAAAAAAAAAAAAAAAAAA==\r\n\r\n");
        if (!QTest::qWaitFor([&] { m_bytes += m_socket.readAll(); return m_bytes.contains("\r\n\r\n"); }, WaitMs)) { return false; }
        m_bytes.remove(0, m_bytes.indexOf("\r\n\r\n") + 4);
        connect(&m_socket, &QTcpSocket::readyRead, this, [this] { m_bytes += m_socket.readAll(); read(); });
        return true;
    }

    bool send(const QString& session, const QString& method, const QJsonObject& parameters, DevToolsInquiry::Reply reply)
    {
        ++commands;
        m_replies.insert(++m_last, std::move(reply));
        QJsonObject message { { u"id"_s, m_last }, { u"method"_s, method }, { u"params"_s, parameters } };
        if (!session.isEmpty()) { message.insert(u"sessionId"_s, session); }
        const QByteArray text = QJsonDocument(message).toJson(QJsonDocument::Compact);
        QByteArray head("\x81", 1);
        if (text.size() < 126) { head += char(0x80 | text.size()); }
        else { head += char(0xFE); head += char(text.size() >> 8); head += char(text.size() & 0xFF); }
        m_socket.write(head + QByteArray(4, '\0') + text);  // A mask of zeros leaves the text as it is.
        return text.size() < 65536;
    }

    std::unique_ptr<DevToolsInquiry> inquiry;
    int known = 0;
    int commands = 0;
    int refused = 0;

private:
    void read()
    {
        while (m_bytes.size() >= 2)
        {
            const auto at = [this](qsizetype index) { return quint64(quint8(m_bytes.at(index))); };
            qsizetype head = 2;
            quint64 length = at(1) & 0x7F;
            const int more = length == 126 ? 2 : length == 127 ? 8 : 0;
            if (m_bytes.size() < head + more) { return; }
            if (more > 0) { length = 0; for (int i = 0; i < more; ++i) { length = length << 8 | at(head++); } }
            if (quint64(m_bytes.size() - head) < length) { return; }
            const bool whole = (at(0) & 0x80) != 0;
            m_text += m_bytes.mid(head, qsizetype(length));
            m_bytes.remove(0, head + qsizetype(length));
            if (whole) { hear(QJsonDocument::fromJson(std::exchange(m_text, {})).object()); }
        }
    }

    void hear(const QJsonObject& message)
    {
        const QString event = message["method"_L1].toString();
        const QJsonObject parameters = message["params"_L1].toObject();
        if (event == "Target.attachedToTarget"_L1) { inquiry->sessionOpened(parameters); }
        else if (event == "Target.detachedFromTarget"_L1) { inquiry->sessionClosed(parameters); }
        const auto reply = m_replies.take(message["id"_L1].toInt());
        if (message.contains("error"_L1)) { ++refused; }
        if (!reply) { return; }
        const QJsonObject result = message["result"_L1].toObject();
        reply(message.contains("error"_L1) ? nullptr : &result);
    }

    QTcpSocket m_socket;
    QByteArray m_bytes;
    QByteArray m_text;
    QMap<int, DevToolsInquiry::Reply> m_replies;
    int m_last = 0;
};

/** Stands in for guest.js, with the number of its frame, so that the sum tells which ones have answered. */
QByteArray says(int number, bool draft = false)
{
    return "<script>window.__commsHubState = () => JSON.stringify({ draft: " + QByteArray(draft ? "true" : "false") + ", captures: "
        + QByteArray::number(number) + ", veto: false })</script>";
}

} // namespace

class TestDevTools : public QObject
{
    Q_OBJECT

public:
    static quint16 port;

private:
    std::optional<GuestState> ask()
    {
        std::optional<GuestState> answer;
        m_wire->inquiry->query(true, WaitMs, [&](GuestState state) { answer = state; });
        const bool came = QTest::qWaitFor([&] { return answer.has_value(); }, WaitMs + 1000);
        if (!came) { m_wire->inquiry->clear(); }
        return answer;
    }

    QVariant script(const QString& text)
    {
        std::optional<QVariant> value;
        m_view->page()->runJavaScript(text, [&](const QVariant& result) { value = result; });
        return QTest::qWaitFor([&] { return value.has_value(); }, WaitMs) ? *value : QVariant();
    }

    bool load(const QByteArray& path, int frames)
    {
        m_view->load(QUrl(QString::fromLatin1(m_site->own() + path)));
        m_wire->known = frames;
        // The title says how many frames have loaded.
        return QTest::qWaitFor([&] { return m_view->title() == QString::number(frames); }, WaitMs);
    }

    std::unique_ptr<Site> m_site;
    std::unique_ptr<QWebEngineView> m_view;
    std::unique_ptr<Wire> m_wire;

private slots:
    void initTestCase()
    {
        m_site = std::make_unique<Site>();
        m_view = std::make_unique<QWebEngineView>();
        m_view->resize(640, 480);
        m_view->show();
        m_view->load(QUrl(u"about:blank"_s));
        m_wire = std::make_unique<Wire>();
        m_wire->inquiry = std::make_unique<DevToolsInquiry>(
            [this](const QString& session, const QString& method, const QJsonObject& parameters, DevToolsInquiry::Reply reply)
            { return m_wire->send(session, method, parameters, std::move(reply)); }, [this] { return m_wire->known; });
        QVERIFY(m_wire->open(port));
    }

    void cleanupTestCase()
    {
        m_wire.reset();
        m_view.reset();
        m_site.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // Qt Quick, which draws the page, ends some of its own later.
    }

    /** One of every kind, each with a power of two. Clicks and drafts are looked for in all of them. */
    void everyFrameAnswersAndNoneHasBeenClicked()
    {
        const QByteArray counts = "<script>top.postMessage('here', '*'); onmessage = ({ data }) => {"
                                  " if (data === 'clicked?') { top.postMessage({ clicked: navigator.userActivation.hasBeenActive }, '*');"
                                  " for (let i = 0; i < frames.length; ++i) { frames[i].postMessage('clicked?', '*'); } } }</script>";
        m_site->pages = {
            { "/all", "<title>0</title><script>let n = 0, clicked = 0, heard = 0; onmessage = ({ data }) => {"
                      " if (data === 'here') { document.title = ++n; } else { ++heard; clicked += data.clicked; } };</script>" + says(1) +
                      "<iframe src='/same'></iframe><iframe src='" + m_site->foreign() + "/other'></iframe>"
                      "<iframe sandbox='allow-scripts' src='/boxed'></iframe><div id=d></div><script>const f = document.createElement('iframe');"
                      "f.src = '/shadow'; d.attachShadow({ mode: 'closed' }).append(f);</script>" },
            { "/same", counts + says(2) + "<iframe src='/inner'></iframe>" },
            { "/inner", counts + says(4) },
            { "/other", counts + says(8) + "<iframe src='/inside'></iframe><iframe src='" + m_site->own() + "/back'></iframe>" },
            { "/inside", counts + says(16) },
            { "/back", counts + says(32) },
            { "/boxed", counts + says(64) },
            { "/shadow", counts + says(128, true) },
        };
        QVERIFY(load("/all", 7));
        for (int turn = 0; turn < 3; ++turn)
        {
            const auto state = ask();
            QVERIFY(state && state->answered);              // The sessions of the last turn have ended, and come again.
            QCOMPARE(state->captures, 255);
            QVERIFY(state->draft);
        }
        // What the program does in the main frame.
        std::optional<QJsonValue> value;
        m_wire->inquiry->evaluate(u"6 * 7"_s, [&](const QJsonValue& result) { value = result; });
        QTRY_VERIFY_WITH_TIMEOUT(value.has_value(), WaitMs);
        QCOMPARE(value->toInt(), 42);
        value.reset();
        m_wire->inquiry->evaluate(u"new Promise(done => { setTimeout(() => { done(43); }, 50); })"_s, [&](const QJsonValue& result) { value = result; });
        QTRY_VERIFY_WITH_TIMEOUT(value.has_value(), WaitMs);
        QCOMPARE(value->toInt(), 43);                       // Not the promise, but what it ends with.

        QCOMPARE(script(u"navigator.userActivation.hasBeenActive"_s), QVariant(false));
        script(u"for (let i = 0; i < frames.length; ++i) { frames[i].postMessage('clicked?', '*'); } f.contentWindow.postMessage('clicked?', '*');"_s);
        QTRY_COMPARE_WITH_TIMEOUT(script(u"heard"_s).toInt(), 7, WaitMs);
        QTest::qWait(300);
        QCOMPARE(script(u"clicked"_s).toInt(), 0);
        QCOMPARE(script(u"navigator.webdriver"_s), QVariant(false));
        QCOMPARE(m_wire->refused, 0);                       // Among them the one that ends the sessions, whose answer nobody waits for.
        // The same look at a page that has been clicked.
        QVERIFY(QTest::qWaitFor([&]
        {
            QTest::mouseClick(m_view->focusProxy(), Qt::LeftButton, {}, QPoint(5, 5));
            return script(u"navigator.userActivation.hasBeenActive"_s).toBool();
        }, WaitMs));

        // One that is not to be found.
        m_wire->known = 8;
        QVERIFY(!ask()->answered);
    }

    void aFrameWithoutScriptsHasNothingToLose()
    {
        m_site->pages = { { "/still", "<title>1</title>" + says(1) + "<iframe sandbox src='/x'></iframe>" }, { "/x", says(2) } };
        QVERIFY(load("/still", 1));
        const auto state = ask();
        QVERIFY(state && state->answered);
        QCOMPARE(state->captures, 1);
    }

    void aPageWithoutGuestJsDoesNotCountAsAnswered()
    {
        m_site->pages = { { "/none", "<title>0</title>" } };
        QVERIFY(load("/none", 0));
        QVERIFY(!ask()->answered);
        m_site->pages = { { "/odd", "<title>0</title><script>window.__commsHubState = () => 'x'.repeat(1e6)</script>" } };
        QVERIFY(load("/odd", 0));
        QVERIFY(!ask()->answered);
    }

    void aPageThatHangsHoldsNobody()
    {
        m_site->pages = { { "/hangs", "<title>0</title>" + says(1) + "<script>setTimeout(() => { const end = Date.now() + 2500; while (Date.now() < end) {} }, 300)</script>" } };
        QVERIFY(load("/hangs", 0));
        QTest::qWait(600);
        QElapsedTimer clock;
        clock.start();
        std::optional<GuestState> answer;
        m_wire->inquiry->query(true, 300, [&](GuestState state) { answer = state; });
        QTRY_VERIFY(answer.has_value());
        QVERIFY(!answer->answered);
        QVERIFY(clock.elapsed() < 1500);
        QTRY_VERIFY_WITH_TIMEOUT(ask()->answered, WaitMs);
    }

    void manyFramesAnswerInOneGo()
    {
        QByteArray body = "<title>0</title><script>let n = 0; onmessage = () => { document.title = ++n; }</script>" + says(1);
        for (int i = 0; i < 100; ++i) { body += "<iframe src='" + (i % 2 ? m_site->own() : m_site->foreign()) + "/one'></iframe>"; }
        m_site->pages = { { "/many", body }, { "/one", says(1) + "<script>top.postMessage('here', '*')</script>" } };
        QVERIFY(load("/many", 100));
        const int before = m_wire->commands;
        QElapsedTimer clock;
        clock.start();
        const auto state = ask();
        QVERIFY(state && state->answered);
        QCOMPARE(state->captures, 101);
        qInfo("100 frames: %d commands, %lld ms", m_wire->commands - before, static_cast<long long>(clock.elapsed()));
    }
};

quint16 TestDevTools::port = 0;

int main(int argc, char** argv)
{
    TestDevTools::port = freePort();
    qputenv("QTWEBENGINE_REMOTE_DEBUGGING", "127.0.0.1:" + QByteArray::number(TestDevTools::port));
    // Without it Chromium decides by the memory of the machine whether a site gets a process of its own.
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", qgetenv("QTWEBENGINE_CHROMIUM_FLAGS") + " --site-per-process");
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    TestDevTools tests;
    return QTest::qExec(&tests, argc, argv);
}
#else
class TestDevTools : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { QSKIP("Edge opens no port here; the self-test asks its frames."); }
    void nothing() {}
};
QTEST_APPLESS_MAIN(TestDevTools)
#endif
#include "tst_engine_devtools.moc"
