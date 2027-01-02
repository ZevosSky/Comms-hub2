/**
 * @file tst_engine_views.cpp
 * @brief Drives real pages through the Engine interface: isolation, page requests, drafts, crashes and teardown.
 *
 * Needs the real engine with its sandbox, so not root. Pages come from a server on 127.0.0.1; nothing leaves the machine.
 * Pages report through their title, because by design the app cannot run scripts in them.
 */
#include "Helper.h"
#include "ProfileFolder.h"
#include "Screens.h"
#include "boxes/Box.h"
#include "core/Languages.h"
#include "core/ServiceManager.h"
#include "engine/Engine.h"
#include "engine/WebView.h"
#include "engine/common/RefusalWatch.h"
#include "engine/common/SignInDialog.h"

#include <QAbstractItemModel>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QSet>
#include <QSignalSpy>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QStringListModel>
#include <QStyleHints>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QVersionNumber>
#if __has_include(<QWebEngineView>)
#include "engine/qtwebengine/FullScreenWindow.h"
#include "engine/qtwebengine/Processes.h"
#include "engine/qtwebengine/ProfileHost.h"
#include "platform/OwnMemory.h"

#include <QQuickWidget>
#include <QQuickWindow>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>
#include <QWebEngineWebAuthUxRequest>
#include <QtWebEngineCore/qtwebenginecoreglobal.h>
#endif

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>

#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif
#ifdef Q_OS_LINUX
#include <sys/syscall.h>

#include <atomic>
#endif

using namespace Qt::StringLiterals;
using namespace hub;

#ifdef Q_OS_LINUX
/** What the disk needs to write something out for good. An old one takes long under load. */
static std::atomic<int> flushMs { 0 };
// The engine finds these two before those of the C library.
extern "C" Q_DECL_EXPORT int fsync(int file)
{
    QThread::msleep(static_cast<unsigned long>(flushMs));
    return static_cast<int>(syscall(SYS_fsync, file));
}
extern "C" Q_DECL_EXPORT int fdatasync(int file)
{
    QThread::msleep(static_cast<unsigned long>(flushMs));
    return static_cast<int>(syscall(SYS_fdatasync, file));
}
#endif

namespace
{

constexpr int LoadMs = 15000;
/** Makes this program end the engine in the middle of downloads, instead of running the tests. */
const QString EndSwitch = u"--end-during-downloads"_s;
const QString EndPrintingSwitch = u"--end-while-printing"_s;
/** With a folder and an address: signs in there and is killed. */
const QString KilledSwitch = u"--signed-in-and-killed"_s;
const QString StaySwitch = u"--stay-with-a-page"_s;
/** With a folder, and "loads", "another" or "goes": says by its exit code whether freed memory is overwritten soon after that. */
const QString FreedSwitch = u"--what-is-freed-after"_s;

/** A camera and a microphone that Chromium plays itself: the tests ask for them, and most machines have neither. */
constexpr char FakeDevices[] = " --use-fake-device-for-media-stream";

/** Made for this test only: a certificate for 127.0.0.1 that nobody vouches for. */
constexpr char TestKey[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgf45wCM9npzoZWZgu\n"
    "0dPQivlrxMB3PYDG1OxbCAN5M4GhRANCAARovyt9xfY2rvOgeO/hNpp1lo1nNPRG\n"
    "gM6zaugkDzAIR1rnfBVlTgdEuuU1A5o7nSY/OkRx2kbYpK997Dg3AJai\n"
    "-----END PRIVATE KEY-----\n";
constexpr char TestCertificate[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIBkDCCATagAwIBAgIUUmgnhLfCMnrxRTi5CAyriGMf1i4wCgYIKoZIzj0EAwIw\n"
    "FDESMBAGA1UEAwwJMTI3LjAuMC4xMCAXDTI2MTIyNzA2MjQ0OVoYDzIxMjYxMjAz\n"
    "MDYyNDQ5WjAUMRIwEAYDVQQDDAkxMjcuMC4wLjEwWTATBgcqhkjOPQIBBggqhkjO\n"
    "PQMBBwNCAARovyt9xfY2rvOgeO/hNpp1lo1nNPRGgM6zaugkDzAIR1rnfBVlTgdE\n"
    "uuU1A5o7nSY/OkRx2kbYpK997Dg3AJaio2QwYjAdBgNVHQ4EFgQU22qQ5mz9NSdK\n"
    "+bYPJnLS8aL7U3QwHwYDVR0jBBgwFoAU22qQ5mz9NSdK+bYPJnLS8aL7U3QwDwYD\n"
    "VR0TAQH/BAUwAwEB/zAPBgNVHREECDAGhwR/AAABMAoGCCqGSM49BAMCA0gAMEUC\n"
    "IF3IDYVfLeu4S301WF7TZy5g/v3F55ksXsSKhu8yiQDQAiEAptF9ndnFJcl+gD2c\n"
    "EtXBP+v4jf3j0KwQlHUsOQOYgFE=\n"
    "-----END CERTIFICATE-----\n";

/** Serves fixed pages by path and remembers the last request for each. */
class Site
{
public:
    explicit Site(std::unique_ptr<QTcpServer> server = std::make_unique<QTcpServer>()) : m_server(std::move(server))
    {
        m_server->listen(QHostAddress::LocalHost);
        QObject::connect(m_server.get(), &QTcpServer::pendingConnectionAvailable, m_server.get(), [this] { accept(); });
    }

    void page(const QString& path, const QByteArray& html, const QByteArray& headers = {})
    {
        answer(path, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n" + headers, html);
    }
    void answer(const QString& path, const QByteArray& head, const QByteArray& body) { m_answers.insert(path, { head, body }); }
    /** Requests to `path` without this Authorization header get a 401. */
    void protect(const QString& path, const QByteArray& credentials) { m_secrets.insert(path, "Basic " + credentials.toBase64()); }

    /** The same for a proxy, which says 407. */
    void guard(const QString& path, const QByteArray& credentials) { protect(path, credentials); m_isProxy = true; }

    QUrl url(const QString& path, const QString& host = u"127.0.0.1"_s) const
    {
        return QUrl(u"%1://%2:%3%4"_s.arg(m_scheme, host).arg(m_server->serverPort()).arg(path));
    }
    void useTls() { m_scheme = u"https"_s; }
    void delay(const QString& path, int ms) { m_delays.insert(path, ms); }
    /** Announces more than it sends, so that the line seems to be cut in the middle. */
    void cut(const QString& path) { m_cut.insert(path); }
    /** Hangs up without an answer when asked for `path`, and only then. */
    void drop(const QString& path) { m_dropped = path; }
    QByteArray request(const QString& path) const { return m_requests.value(path); }
    std::function<void(const QString& path)> onRequest;

private:
    struct Answer { QByteArray head; QByteArray body; };

    void accept()
    {
        while (QTcpSocket* socket = m_server->nextPendingConnection())
        {
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { reply(*socket); });
        }
    }

    void reply(QTcpSocket& socket)
    {
        const QByteArray request = socket.readAll();
        const QString path = QString::fromUtf8(request.split(' ').value(1));
        m_requests.insert(path, request);
        if (onRequest) { onRequest(path); }
        if (path == m_dropped) { socket.disconnectFromHost(); return; }
        Answer answer = m_answers.value(path, { "HTTP/1.1 404 Not Found\r\nContent-Type: text/html\r\n", "<title>missing</title>" });
        if (const QByteArray secret = m_secrets.value(path); !secret.isEmpty() && !request.contains(secret))
        {
            answer = { (m_isProxy ? "HTTP/1.1 407 Proxy Authentication Required\r\nProxy-Authenticate" : "HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate")
                       + QByteArray(": Basic realm=\"x\"\r\nContent-Type: text/html\r\n"), "<title>refused</title>" };
        }
        answer.body.replace("{port}", QByteArray::number(m_server->serverPort()));
        const qsizetype length = answer.body.size() + (m_cut.contains(path) ? 1000 : 0);
        const QByteArray reply = answer.head + "Connection: close\r\nContent-Length: " + QByteArray::number(length) + "\r\n\r\n" + answer.body;
        QTimer::singleShot(m_delays.value(path), &socket, [&socket, reply] { socket.write(reply); socket.disconnectFromHost(); });
    }

    std::unique_ptr<QTcpServer> m_server;
    QString m_scheme = u"http"_s;
    bool m_isProxy = false;
    QHash<QString, Answer> m_answers;
    QHash<QString, QByteArray> m_secrets;
    QHash<QString, QByteArray> m_requests;
    QHash<QString, int> m_delays;
    QSet<QString> m_cut;
    QString m_dropped;
};

/** Records what a page asked for. Answers nothing by itself, which must mean no. */
class Delegate : public WebViewDelegate
{
public:
    void newWindow(WebView& source, std::shared_ptr<NewWindowRequest> request) override
    {
        windows.append(request->url);
        if (onNewWindow) { onNewWindow(source, std::move(request)); }
    }
    void permission(WebView& source, const QUrl& origin, Permission permission, std::function<void(bool)> answer) override
    {
        if (permission == Permission::Notifications && !notificationsCount) { return; }
        asked.append(permission);
        origins.append(origin);
        if (onPermission) { onPermission(source, permission, std::move(answer)); }
    }
    QString screenAsker(WebView&, const QUrl& origin) override
    {
        screenOrigins.append(origin);
        return asker;
    }
    void screenChosen(WebView&) override { ++screensChosen; }
    void notification(WebView&, WebNotification notification) override { notifications.push_back(std::move(notification)); }
    void externalLink(WebView&, const QUrl& url, bool userInitiated) override
    {
        external.append(url);
        externalByUser.append(userInitiated);
    }
    bool allowNavigation(WebView& source, const QUrl& url, bool) override
    {
        navigations.append(url);
        return onNavigation ? onNavigation(source, url) : true;
    }
    QString downloadPath(WebView& source, const QString& suggestedName, const DownloadOrigin& from) override
    {
        downloads.append(suggestedName);
        downloadOrigins.append(from);
        return onDownload ? onDownload(source, suggestedName) : QString();
    }
    void moreDownloads(WebView&, const QUrl&, std::function<void(bool)> answer) override { answer(true); }
    void downloadFinished(WebView&, const QString& path, bool ok, DownloadProblem problem) override
    {
        finished.append({ path, ok });
        problems.append(problem);
    }
    void closeRequested(WebView& source) override { closing.append(&source); }
    bool keyPressed(WebView&, int key, Qt::KeyboardModifiers, bool) override
    {
        keys.append(key);
        return swallow == key;
    }

    std::function<void(WebView&, std::shared_ptr<NewWindowRequest>)> onNewWindow;
    std::function<void(WebView&, Permission, std::function<void(bool)>)> onPermission;
    std::function<bool(WebView&, const QUrl&)> onNavigation;
    std::function<QString(WebView&, const QString&)> onDownload;
    bool notificationsCount = false; ///< The engine also offers this one by itself before a page loads.
    int swallow = 0;
    QString asker; ///< What the picker is to say. Empty: no picker.

    QList<QUrl> screenOrigins;
    int screensChosen = 0;
    QList<QUrl> windows;
    QList<Permission> asked;
    QList<QUrl> origins;
    std::vector<WebNotification> notifications;
    QList<QUrl> external;
    QList<bool> externalByUser;
    QList<QUrl> navigations;
    QStringList downloads;
    QList<DownloadOrigin> downloadOrigins;
    QList<std::pair<QString, bool>> finished;
    QList<DownloadProblem> problems; ///< One for each of those.
    QList<WebView*> closing;
    QList<int> keys;
};

Service service(const QString& id)
{
    Service made;
    made.id = id;
    made.name = id;
    return made;
}

/** A window that hosts a view the way the app does: borrowed, taken out again before the view goes. */
struct Shown
{
    explicit Shown(std::unique_ptr<WebView> made) : view(std::move(made))
    {
        window.resize(640, 480);
        auto* layout = new QVBoxLayout(&window);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(view->widget());
        window.show();
        window.activateWindow();
        view->focusPage();
    }
    ~Shown() { if (view) { view->widget()->setParent(nullptr); } }

    WebView* operator->() const { return view.get(); }

    QWidget window;
    std::unique_ptr<WebView> view;
};

/** The way the app holds a page before its first document has come: in the window, at its size, hidden behind words. */
struct Waiting
{
    explicit Waiting(std::unique_ptr<WebView> made) : view(std::move(made))
    {
        window.resize(640, 480);
        window.show();
        view->widget()->setParent(&window);                 // Which hides it, or keeps it hidden, now that the window is there.
        view->widget()->setGeometry(window.rect());
    }
    ~Waiting() { view->widget()->setParent(nullptr); }

    WebView* operator->() const { return view.get(); }

    QWidget window;
    std::unique_ptr<WebView> view;
};

/** The widget that gets a page's input. */
QWidget* inputOf(WebView& view)
{
    QWidget* target = view.widget();
    while (target->focusProxy()) { target = target->focusProxy(); }
    return target;
}

/** Added to pages that are clicked or typed into: says so once input arrives. */
const QByteArray InputProbe = "<script>addEventListener('keyup', () => { document.title = 'ready'; }, { once: true })</script>";

/** The engine hands the page a window object even when there is no window, and then reports it as closed. */
const QByteArray TryWindow = "<title>0</title><script>const w = window.open('/second');"
                             "setTimeout(() => { document.title = !w || w.closed ? 'blocked' : 'opened'; }, 500)</script>";

/** The engine throws keys and clicks away until a page has first been drawn. Pages need InputProbe. */
bool acceptsInput(WebView& view)
{
    return QTest::qWaitFor([&]
    {
        QTest::keyClick(inputOf(view), Qt::Key_Shift);
        QTest::qWait(20);
        return view.title() == u"ready"_s;
    }, LoadMs);
}

GuestState guestState(WebView& view, bool askUnload = false, int timeoutMs = 5000)
{
    std::optional<GuestState> answer;
    view.queryGuestState(askUnload, timeoutMs, [&](GuestState state) { answer = state; });
    if (!QTest::qWaitFor([&] { return answer.has_value(); }, timeoutMs + 2000)) { qWarning("queryGuestState never called back"); }
    return answer.value_or(GuestState());
}

#if __has_include(<QWebEngineView>)
/** Told by name: the tests have no other use for Qt's printing. */
QList<QDialog*> printBoxes()
{
    QList<QDialog*> boxes;
    for (QWidget* window : QApplication::topLevelWidgets())
    {
        if (window->isVisible() && window->inherits("QPrintDialog")) { boxes.append(static_cast<QDialog*>(window)); }
    }
    return boxes;
}

/** This machine may have printers. The last entry is always "Print to File (PDF)". */
void printTo(const QString& path, const std::function<void()>& justBefore = {})
{
    QVERIFY(!printBoxes().isEmpty());
    QDialog* const box = printBoxes().first();
    auto* printers = box->findChild<QComboBox*>(u"printers"_s);
    QVERIFY(printers);
    printers->setCurrentIndex(printers->count() - 1);
    auto* name = box->findChild<QLineEdit*>(u"filename"_s);
    QVERIFY(name && name->isEnabled());
    name->setText(path);
    box->accept();
    if (justBefore) { justBefore(); }
}
#endif

#if __has_include(<QWebEngineView>)
template <typename State>
constexpr bool TellsOfWaiting = requires { State::Discovery; };
#endif

/** Waits in a loop like the app's own. */
void runLoop(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

/**
 * Shows a page that downloads files and ends it `ms` after a request, as when an app is switched off, or together with the
 * engine, as when Comms Hub ends. The engine starts a download in steps on several threads, and it crashes now and then
 * when the profile goes between two of them. So the profile has to stay longer than its page. Returns by how many
 * milliseconds it did, or -1 when one of them is still there.
 */
qint64 endDuringDownload(Site& site, std::unique_ptr<Engine>& engine, const QString& folder, int ms, bool withEngine)
{
    Delegate delegate;
    delegate.onDownload = [&](WebView&, const QString& name) { return folder + u'/' + name; };
    site.answer(u"/file"_s, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=a.bin\r\n", QByteArray(50000, 'x'));
    site.page(u"/files"_s, "<script>setInterval(() => { location.href = '/file'; }, 40)</script>");
    auto view = std::make_unique<Shown>(engine->createView(service(u"leaving"_s), delegate));

    const QObject context;
    QElapsedTimer pageGone;
    qint64 stayed = -1;
#if __has_include(<QWebEngineView>)
    const QWebEnginePage* page = view->window.findChild<QWebEngineView*>()->page();
    QObject::connect(page, &QObject::destroyed, &context, [&] { pageGone.start(); });
    QObject::connect(page->profile(), &QObject::destroyed, &context, [&] { stayed = pageGone.isValid() ? pageGone.elapsed() : -1; });
#endif

    QEventLoop loop;
    bool asked = false;
    site.onRequest = [&](const QString& path)
    {
        if (path != u"/file"_s || std::exchange(asked, true)) { return; }
        QTimer::singleShot(ms, Qt::PreciseTimer, &loop, [&]
        {
            if (withEngine) { loop.quit(); return; } // Which goes only when there is no event loop any more.
            view.reset();
            engine->releaseProfile(u"leaving"_s);
            // A busy machine needs longer than the 200 ms that are enough elsewhere.
            QTimer::singleShot(200, &loop, [&]
            {
                static_cast<void>(QTest::qWaitFor([&] { return stayed >= 0; }, 5000));
                loop.quit();
            });
        });
    };
    view->view->load(site.url(u"/files"_s));
    loop.exec();
    site.onRequest = nullptr;
    view.reset();
    if (withEngine) { engine.reset(); }
    return stayed;
}

QStringList processLines(qint64 pid, const QByteArray& key)
{
    QFile status(u"/proc/%1/status"_s.arg(pid));
    if (!status.open(QIODevice::ReadOnly)) { return {}; }
    for (const QByteArray& line : status.readAll().split('\n'))
    {
        if (line.startsWith(key)) { return QString::fromLatin1(line).simplified().split(u' '); }
    }
    return {};
}

bool isRunning(qint64 pid)
{
    const QStringList state = processLines(pid, "State:");
    return !state.isEmpty() && state.value(1) != u"Z"_s && state.value(1) != u"X"_s;
}

/** Files under `folder` this process still has open. */
int openFilesIn(const QString& folder)
{
    int open = 0;
    const QDir descriptors(u"/proc/self/fd"_s);
    for (const QString& name : descriptors.entryList(QDir::Files | QDir::System)) { open += QFile::symLinkTarget(descriptors.filePath(name)).startsWith(folder); }
    return open;
}

} // namespace

#define LOAD(view, address) \
    do \
    { \
        QSignalSpy loadStates((view).operator->(), &WebView::loadingChanged); \
        (view)->load(address); \
        QTRY_VERIFY_WITH_TIMEOUT(!loadStates.isEmpty() && !loadStates.constLast().constFirst().toBool(), LoadMs); \
    } while (false)
#define EXPECT_TITLE(view, text) QTRY_COMPARE_WITH_TIMEOUT((view)->title(), text, LoadMs)

class EngineViews : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<WebView> makeView(const Service& wanted, WebViewDelegate& delegate)
    {
        m_used.insert(wanted.id);
        return m_engine->createView(wanted, delegate);
    }
    std::unique_ptr<WebView> makeView(const Service& wanted) { return makeView(wanted, m_delegate); }
    std::unique_ptr<WebView> makeView(const QString& id = u"alpha"_s) { return makeView(service(id)); }
    int liveProfiles() const { return m_engine->property("liveProfiles").toInt(); }
    QString folderOf(const QString& id) const { return m_profiles->filePath(id); }
    bool startEngine(bool goesOn = false)
    {
        QString error;
        m_engine = Engine::create({ m_profiles->path(), goesOn }, &error);
        if (!m_engine) { qWarning("%s", qPrintable(error)); }
        return m_engine != nullptr;
    }

    std::unique_ptr<QTemporaryDir> m_folder;
    std::unique_ptr<ProfileFolder> m_profiles;
    std::unique_ptr<Site> m_site;
    std::unique_ptr<Engine> m_engine;
    Delegate m_delegate;
    QSet<QString> m_used; ///< Apps the current test opened.

private slots:
    void initTestCase()
    {
#ifdef Q_OS_UNIX
        if (geteuid() == 0) { QSKIP("The engine keeps its sandbox, so it does not run as root."); }
#endif
        if (!ProfileFolder::isPossible()) { QSKIP("This system has no fuse3."); }
        m_folder = std::make_unique<QTemporaryDir>();
        m_profiles = std::make_unique<ProfileFolder>(m_folder->path());
        QVERIFY(m_profiles->isValid());
        QVERIFY(startEngine());
        if (!m_engine->property("liveProfiles").isValid()) { QSKIP("Written for the Qt WebEngine engine."); }
    }

    void cleanupTestCase()
    {
        m_engine.reset();
        m_profiles.reset();
        if (m_folder) { QTRY_VERIFY(m_folder->remove()); } // The engine's threads may still be writing a last file.
    }

    void init()
    {
        m_delegate = Delegate();
        m_site = std::make_unique<Site>();
        m_site->page(u"/hello"_s, "<title>hello</title>hello");
        m_site->page(u"/second"_s, "<title>second</title>second");
    }

    /** After every test: no window left, and every profile goes once it is released. */
    void cleanup()
    {
        m_site->onRequest = nullptr; // It refers to what the test had on its stack, and a request can still be under way.
        for (const QString& id : std::exchange(m_used, {})) { m_engine->releaseProfile(id); }
        QTRY_COMPARE(liveProfiles(), 0);
        for (QWidget* window : QApplication::topLevelWidgets()) { QVERIFY2(!window->isVisible(), window->metaObject()->className()); }
    }

    // --- Start -------------------------------------------------------------------------------------------------------

    void startIgnoresSmuggledSwitches()
    {
        // The engine reads them with its first page, which comes after this test.
        const auto restore = qScopeGuard([before = qgetenv("QTWEBENGINE_CHROMIUM_FLAGS")] { qputenv("QTWEBENGINE_CHROMIUM_FLAGS", before); });
        qputenv("QTWEBENGINE_CHROMIUM_FLAGS", "--no-sandbox --remote-debugging-port=9222");
        qputenv("QTWEBENGINE_DISABLE_SANDBOX", "1");
        qputenv("QTWEBENGINE_REMOTE_DEBUGGING", "9222");
        qputenv("SSLKEYLOGFILE", "/tmp/keys");
        QByteArray words[] = { "hub", "--hidden", "--remote-debugging-port=9222", "--no-sandbox", "-platform", "offscreen",
                               "--disable-web-security", "--webEngineArgs", "--load-extension=/x", "after" };
        std::vector<char*> argv;
        for (QByteArray& word : words) { argv.push_back(word.data()); }
        argv.push_back(nullptr);
        int argc = static_cast<int>(std::size(words));

        Engine::prepareProcess(argc, argv.data());

        QStringList left;
        for (int i = 0; i < argc; ++i) { left.append(QString::fromLatin1(argv[static_cast<size_t>(i)])); }
        QCOMPARE(left, (QStringList { u"hub"_s, u"--hidden"_s, u"-platform"_s, u"offscreen"_s }));
        QVERIFY(!argv[static_cast<size_t>(argc)]);
        QVERIFY(!qEnvironmentVariableIsSet("QTWEBENGINE_DISABLE_SANDBOX"));
        QVERIFY(!qEnvironmentVariableIsSet("QTWEBENGINE_REMOTE_DEBUGGING"));
        QVERIFY(!qEnvironmentVariableIsSet("SSLKEYLOGFILE"));
        const QByteArray flags = qgetenv("QTWEBENGINE_CHROMIUM_FLAGS");
        QVERIFY(!flags.isEmpty()); // Empty would let the command line speak again.
        QVERIFY(!QByteArray(flags).replace("--no-unsandboxed-zygote", "").contains("sandbox")); // That one leaves fewer outside it.
        QVERIFY(!flags.contains("debugging"));
    }

#if __has_include(<QWebEngineView>) && defined(Q_OS_LINUX)
    /** The way of drawing is set before the first window, so this looks at what is set and puts it back. */
    void drawsWithoutTheGraphicsCardWhenTold()
    {
        const QByteArrayList names { "QT_QUICK_BACKEND", "QT_XCB_GL_INTEGRATION", "QTWEBENGINE_CHROMIUM_FLAGS" };
        const auto restore = qScopeGuard([names, backend = QQuickWindow::sceneGraphBackend(), before = QProcessEnvironment::systemEnvironment()]
        {
            QQuickWindow::setSceneGraphBackend(backend);
            for (const QByteArray& name : names)
            {
                const QString key = QString::fromLatin1(name);
                if (before.contains(key)) { qputenv(name.constData(), before.value(key).toLocal8Bit()); }
                else { qunsetenv(name.constData()); }
            }
        });
        const auto backendWith = [](QByteArrayList words)
        {
            qputenv("QT_QUICK_BACKEND", "rhi");             // Else a machine without a card draws that way anyhow.
            QQuickWindow::setSceneGraphBackend(QString());
            std::vector<char*> argv;
            for (QByteArray& word : words) { argv.push_back(word.data()); }
            argv.push_back(nullptr);
            int argc = static_cast<int>(words.size());
            Engine::prepareProcess(argc, argv.data());
            return qMakePair(QQuickWindow::sceneGraphBackend(), argc);
        };
        QCOMPARE(backendWith({ "hub", "--no-gpu" }), qMakePair(u"software"_s, 2));
        QCOMPARE(qgetenv("QT_XCB_GL_INTEGRATION"), "none");
        QVERIFY(backendWith({ "hub", "--hidden" }).first != u"software"_s);
    }

    void drawsWithoutOpenGlWhereThereIsNoGraphicsCard()
    {
        const QStringList variables { u"QT_QUICK_BACKEND"_s, u"QMLSCENE_DEVICE"_s, u"QSG_RHI_BACKEND"_s, u"QT_XCB_GL_INTEGRATION"_s };
        const auto restore = qScopeGuard([before = QProcessEnvironment::systemEnvironment(), variables]
        {
            for (const QString& name : variables)
            {
                if (before.contains(name)) { qputenv(name.toLatin1(), before.value(name).toLocal8Bit()); }
                else { qunsetenv(name.toLatin1()); }
            }
        });
        for (const QString& name : variables) { qunsetenv(name.toLatin1()); }

        const auto isDrawnBySoftware = [](const QString& device)
        {
            const QTemporaryDir devices;
            const QFileInfo file(devices.filePath(device));
            return QDir().mkpath(file.path()) && QFile(file.filePath()).open(QIODevice::WriteOnly) && usesSoftwareDrawing(devices.path());
        };
        QVERIFY(isDrawnBySoftware(u"null"_s));
        QVERIFY(isDrawnBySoftware(u"dri/card0"_s));         // A screen, but nothing that draws.
        for (const QString& device : { u"dri/renderD128"_s, u"nvidiactl"_s, u"dxg"_s, u"mali0"_s, u"kgsl-3d0"_s }) { QVERIFY2(!isDrawnBySoftware(device), qPrintable(device)); }
        for (const QString& name : variables)
        {
            qputenv(name.toLatin1(), "egl");                // The user's own choice.
            QVERIFY2(!isDrawnBySoftware(u"null"_s), qPrintable(name));
            qunsetenv(name.toLatin1());
        }
    }

    /** In whichever way this machine draws. */
    void pageIsDrawnAndItsStartLeavesNoTrace()
    {
        m_site->page(u"/red"_s, "<title>red</title><body style='background:#f00'>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/red"_s));
        QTRY_COMPARE(view->widget()->grab().toImage().pixelColor(200, 200), QColor(255, 0, 0));
        QProcess child;
        child.start(u"env"_s, QStringList());
        QVERIFY(child.waitForFinished());
        const QByteArray inherited = '\n' + child.readAllStandardOutput();
        QVERIFY(inherited.contains("\nPATH="));
        QVERIFY(!inherited.contains("\nQT_XCB_GL_INTEGRATION="));
        QVERIFY(!inherited.contains("\nMALLOC_ARENA_MAX="));
        QVERIFY(!inherited.contains("\nQTWEBENGINE_CHROMIUM_FLAGS="));
    }

    void noHelperWaitsOutsideTheSandbox()
    {
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/hello"_s));
        const auto commandLine = [](qint64 pid)
        {
            QFile file(u"/proc/%1/cmdline"_s.arg(pid));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        int waiting = 0;
        for (const qint64 pid : m_engine->sharedProcessIds())
        {
            const QByteArray line = commandLine(pid);
            QVERIFY2(!line.contains("--no-zygote-sandbox"), line);
            waiting += line.contains("--type=zygote");
        }
        QVERIFY(waiting > 0);                               // The one that pages come from is still there.
    }
#endif

    void profileFolderIsPrivate()
    {
        const Shown view(makeView());
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        QVERIFY(!(QFile::permissions(m_profiles->path()) & others));
        QVERIFY(!(QFile::permissions(folderOf(u"alpha"_s)) & others));
    }

    void serviceIdCannotEscapeTheFolder()
    {
        {
            const Shown view(makeView(u"../../escape"_s));
            LOAD(view, m_site->url(u"/hello"_s));
        }
        m_engine->releaseProfile(u"../../escape"_s);
        QVERIFY(!QFileInfo::exists(m_folder->filePath(u"escape"_s)));
        QVERIFY(!QFileInfo::exists(m_folder->filePath(u"../escape"_s)));
        QVERIFY(!QFileInfo::exists(m_profiles->filePath(u"escape"_s)) && !QFileInfo::exists(m_profiles->filePath(u"../escape"_s)));
    }

    // --- Loading -----------------------------------------------------------------------------------------------------

    void loadsAndReports()
    {
        const Shown view(makeView());
        QSignalSpy titles(view.view.get(), &WebView::titleChanged);
        QSignalSpy commits(view.view.get(), &WebView::navigationCommitted);
        QSignalSpy loading(view.view.get(), &WebView::loadingChanged);
        QSignalSpy history(view.view.get(), &WebView::historyChanged);
        LOAD(view, m_site->url(u"/hello"_s));
        EXPECT_TITLE(view, u"hello"_s);
        QCOMPARE(titles.constLast().constFirst().toString(), u"hello"_s);
        QCOMPARE(view->url(), m_site->url(u"/hello"_s));
        QCOMPARE(commits.size(), 1);
        QCOMPARE(commits.constFirst().constFirst().toUrl(), m_site->url(u"/hello"_s));
        QCOMPARE(loading.size(), 2);
        QVERIFY(!view->canGoBack());

        LOAD(view, m_site->url(u"/second"_s));
        QTRY_VERIFY(view->canGoBack());
        QVERIFY(!history.isEmpty());
        view->back();
        EXPECT_TITLE(view, u"hello"_s);
        QTRY_VERIFY(view->canGoForward());
        QTRY_COMPARE(commits.size(), 3);
        view->reload(true);
        QTRY_COMPARE_WITH_TIMEOUT(commits.size(), 4, LoadMs); // The address did not change, the document did.
    }

    void inPageNavigationIsNotANewDocument()
    {
        m_site->page(u"/app"_s, "<title>app</title><script>setTimeout(() => { history.pushState(1, '', '/room'); document.title = 'room'; }, 300)</script>");
        const Shown view(makeView());
        QSignalSpy commits(view.view.get(), &WebView::navigationCommitted);
        LOAD(view, m_site->url(u"/app"_s));
        EXPECT_TITLE(view, u"room"_s);
        QTRY_COMPARE(view->url(), m_site->url(u"/room"_s));
        QCOMPARE(commits.size(), 1);
    }

    void commitWaitsForTheServer()
    {
        m_site->page(u"/slow"_s, "<title>slow</title>");
        m_site->delay(u"/slow"_s, 600);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/hello"_s));
        QSignalSpy commits(view.view.get(), &WebView::navigationCommitted);
        view->load(m_site->url(u"/slow"_s));
        QTRY_VERIFY(!m_site->request(u"/slow"_s).isEmpty());
        QTest::qWait(300);
        QCOMPARE(commits.size(), 0); // The old document is still there, with whatever the user typed in it.
        QCOMPARE(view->title(), u"hello"_s);
        QTRY_COMPARE(commits.size(), 1);
        EXPECT_TITLE(view, u"slow"_s);
    }

    void pdfOpensInPlace()
    {
        m_site->answer(u"/a.pdf"_s, "HTTP/1.1 200 OK\r\nContent-Type: application/pdf\r\n",
            "%PDF-1.4\n1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj\n2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj\n"
            "3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 200 200]/Contents 4 0 R>>endobj\n"
            "4 0 obj<</Length 24>>stream\n1 0 0 rg 0 0 200 200 re f\nendstream endobj\ntrailer<</Root 1 0 R>>\n");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/a.pdf"_s));
        QCOMPARE(m_delegate.downloads.size(), 0);
        QCOMPARE(view->url(), m_site->url(u"/a.pdf"_s));
        // The document is one red square. The viewer around it is grey.
        const auto isRed = [&]
        {
            const QImage shown = view->widget()->grab().toImage();
            for (int x = 0; x < shown.width(); x += 10)
            {
                if (shown.pixelColor(x, shown.height() / 3) == QColor(255, 0, 0)) { return true; }
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(isRed(), LoadMs);
        QVERIFY(guestState(*view.view, true).answered); // Or a page that shows a PDF could never sleep.
    }

    void rendererIsSandboxedAndListed()
    {
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/hello"_s));
        QTRY_COMPARE(view->processIds().size(), 1);
        const qint64 pid = view->processIds().constFirst();
        QVERIFY(isRunning(pid));
        QCOMPARE(processLines(pid, "Seccomp:").value(1), u"2"_s);    // Filtered system calls.
        QCOMPARE(processLines(pid, "NoNewPrivs:").value(1), u"1"_s);
        QCOMPARE(processLines(pid, "CapEff:").value(1).toULongLong(nullptr, 16), 0ULL);
        // In a process namespace of its own it has a second number.
        QVERIFY(processLines(pid, "NSpid:").size() > 2);
        QVERIFY(!m_engine->sharedProcessIds().isEmpty());
        QVERIFY(!m_engine->sharedProcessIds().contains(pid));
        QVERIFY(!m_engine->sharedProcessIds().contains(QCoreApplication::applicationPid()));
    }

    /** The sandbox of a page that is made after that is whole, as the test before shows. */
    void nobodyLooksIntoThisProgram()
    {
#ifdef Q_OS_LINUX
        const auto isOpen = [] { return isOpenToOthers(QCoreApplication::applicationPid()); };
        const Shown view(makeView());
        QVERIFY(!isOpen());
        {
            const MemoryOpening one;
            { const MemoryOpening another; }
            QVERIFY(isOpen());
        }
        QVERIFY(!isOpen());
        LOAD(view, m_site->url(u"/hello"_s));
        QTRY_COMPARE(view->processIds().size(), 1);
        QVERIFY(processLines(view->processIds().constFirst(), "NSpid:").size() > 2);
#else
        QSKIP("Linux only.");
#endif
    }

    /** Nothing of ours: the engine marks its pages for that. This is here to notice if it ever stops. */
    void pagesGoFirstWhenMemoryRunsOut()
    {
        if (!QFile::exists(u"/proc/self/oom_score_adj"_s)) { QSKIP("Linux only."); }
        const auto score = [](qint64 pid)
        {
            QFile file(u"/proc/%1/oom_score_adj"_s.arg(pid));
            return file.open(QIODevice::ReadOnly) ? file.readAll().trimmed().toInt() : -1;
        };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/hello"_s));
        QTRY_COMPARE(view->processIds().size(), 1);
        const int own = score(QCoreApplication::applicationPid());
        if (own >= 300) { QSKIP("Whoever started this has marked it already."); }
        QTRY_VERIFY(score(view->processIds().constFirst()) > own);
    }

    /** Somebody has put a folder of his own where an app's sign-ins go. */
    void onlyOurOwnFoldersAreUsed()
    {
#if defined(Q_OS_UNIX) && __has_include(<QWebEngineView>)
        if (geteuid() == 0) { QSKIP("Everything belongs to this user."); }
        const QString profiles = m_folder->filePath(u"profiles"_s);
        if (ProfileFolder::isMounted())
        {
            QVERIFY(!QFile::link(u"/usr"_s, profiles + u"/swapped"_s));
            QSKIP("Nobody can put a link into the encrypted folder.");
        }
        QVERIFY(QFile::link(u"/usr"_s, profiles + u"/swapped"_s));
        QTest::ignoreMessage(QtWarningMsg, "Comms Hub does not use a folder for sign-in data that is not its own.");
        QVERIFY(!makeView(u"swapped"_s));
        // One's own may be on another disk.
        QVERIFY(QDir().mkpath(m_folder->filePath(u"elsewhere"_s)));
        QVERIFY(QFile::link(m_folder->filePath(u"elsewhere"_s), profiles + u"/moved"_s));
        const Shown view(makeView(u"moved"_s));
        LOAD(view, m_site->url(u"/hello"_s));
        QCOMPARE(view->url(), m_site->url(u"/hello"_s));
#else
        QSKIP("Linux only.");
#endif
    }

    void looksLikeAnOrdinaryBrowser()
    {
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/hello"_s));
        const QByteArray request = m_site->request(u"/hello"_s).toLower();
        QVERIFY(request.contains("user-agent: mozilla/5.0"));
        QVERIFY(request.contains("chrome/"));
        QVERIFY(request.contains("sec-ch-ua:"));
        QVERIFY(request.contains("accept-language: "));
        QVERIFY2(!request.contains("qtwebengine"), request);
    }

    void customUserAgentIsSent()
    {
        Service custom = service(u"custom-agent"_s);
        custom.userAgent = u"Mozilla/5.0 (X11; Linux x86_64; rv:140.0) Gecko/20100101 Firefox/140.0"_s;
        const Shown view(makeView(custom));
        LOAD(view, m_site->url(u"/hello"_s));
        QVERIFY(m_site->request(u"/hello"_s).contains("User-Agent: " + custom.userAgent.toLatin1() + "\r\n"));
    }

    /** See userAgentFor(). Every request of an app and every script in it has to name the same version, from the first one on. */
    void onlySlackIsToldTheVersionOfTheFixes()
    {
#if __has_include(<QWebEngineView>)
        const auto fetches = [](const QByteArray& path) { return "fetch('" + path + "', { headers: { 'Scripts-See': navigator.userAgent } })"; };
        m_site->page(u"/page"_s, "<title>page</title><script>" + fetches("/by-page") + "; open('/window'); navigator.serviceWorker.register('/worker')</script>");
        m_site->page(u"/window"_s, "<title>window</title><script>" + fetches("/by-window") + "; onclick = () => " + fetches("/by-window-later") + "</script>");
        m_site->answer(u"/worker"_s, "HTTP/1.1 200 OK\r\nContent-Type: text/javascript\r\n", "oninstall = (e) => e.waitUntil(" + fetches("/by-worker") + ")");
        // Another worker, for a profile that has the first one already.
        m_site->page(u"/moved"_s, "<title>moved</title><script>" + fetches("/by-moved") + "; navigator.serviceWorker.register('/worker-2')</script>");
        m_site->answer(u"/worker-2"_s, "HTTP/1.1 200 OK\r\nContent-Type: text/javascript\r\n", "oninstall = (e) => e.waitUntil(" + fetches("/by-worker-2") + ")");
        const QSet<QString> all { u"/page"_s, u"/by-page"_s, u"/window"_s, u"/by-window"_s, u"/worker"_s, u"/by-worker"_s };
        const QSet<QString> afterMove { u"/moved"_s, u"/by-moved"_s, u"/worker-2"_s, u"/by-worker-2"_s };

        QSet<QString> asked;
        QSet<QString> names;
        m_site->onRequest = [&](const QString& path)
        {
            asked.insert(path);
            for (const QString& line : QString::fromLatin1(m_site->request(path)).split(u"\r\n"_s))
            {
                const QString header = line.section(u": "_s, 0, 0).toLower();
                if (header == "user-agent"_L1 || header == "scripts-see"_L1) { names.insert(line.section(u": "_s, 1)); }
            }
        };
        // The pages come from here, whatever address the app has.
        const auto at = [](const QString& id, const QString& address)
        {
            Service app = service(id);
            app.url = QUrl(address);
            return app;
        };
        std::unique_ptr<Shown> popup;
        std::unique_ptr<Shown> shown;
        const auto opens = [&](const Service& app, const QString& path, const QSet<QString>& awaited)
        {
            asked.clear();
            names.clear();
            m_delegate.onNewWindow = [&, app](WebView&, const std::shared_ptr<NewWindowRequest>& request)
            {
                popup = std::make_unique<Shown>(makeView(app));
                request->accept(popup->view.get());
            };
            shown.reset();                                  // As the app does it: the old page goes, and the next one comes at once.
            shown = std::make_unique<Shown>(makeView(app));
            shown->view->load(m_site->url(path));
            return QTest::qWaitFor([&] { return asked.contains(awaited); }, LoadMs);
        };

        const Service example = at(u"beta"_s, u"https://example.com/"_s);
        QVERIFY(opens(example, u"/page"_s, all));
        QCOMPARE(names.size(), 1);
        const QString own = *names.cbegin();
        const auto named = [](int version) { return u" Chrome/%1."_s.arg(version); };
        const int engine = QVersionNumber::fromString(QLatin1StringView(qWebEngineChromiumVersion())).majorVersion();
        const int fixes = QVersionNumber::fromString(QLatin1StringView(qWebEngineChromiumSecurityPatchVersion())).majorVersion();
        QVERIFY2(own.contains(named(engine)), qPrintable(own));
        const QSet<QString> told { QString(own).replace(named(engine), named(std::max(engine, fixes))) };

        // The user gives the same app another address. Its profile lives on, and so does a window that it has opened.
        QVERIFY(opens(at(u"beta"_s, u"https://acme.slack.com/"_s), u"/moved"_s, afterMove));
        QCOMPARE(names, told);
        QCOMPARE(liveProfiles(), 1);
        asked.clear();
        names.clear();
        QTRY_VERIFY_WITH_TIMEOUT((QTest::mouseClick(inputOf(*popup->view), Qt::LeftButton), QTest::qWait(50), asked.contains(u"/by-window-later"_s)), LoadMs);
        QCOMPARE(names, told);
        QVERIFY(opens(example, u"/window"_s, { u"/window"_s, u"/by-window"_s }));
        QCOMPARE(names, QSet<QString> { own });
        const auto sleeps = [&](const QString& id)
        {
            popup.reset();
            shown.reset();
            m_engine->releaseProfile(id);
            return QTest::qWaitFor([&] { return liveProfiles() == 0; }, LoadMs);
        };
        QVERIFY(sleeps(u"beta"_s));                         // Or its workers ask for themselves now and then, among the others.

        for (const QString& id : { u"slack"_s, u"work"_s })
        {
            const Service slack = at(id, u"https://app.slack.com/client"_s);
            QVERIFY(opens(slack, u"/page"_s, all));
            QCOMPARE(names, told);
            QVERIFY(sleeps(id));                            // And the next page gets a new profile.
            QVERIFY(opens(slack, u"/window"_s, { u"/window"_s, u"/by-window"_s }));
            QCOMPARE(names, told);
            QVERIFY(sleeps(id));
        }
#else
        QSKIP("Edge names its own version to every app.");
#endif
    }

    void failuresAreTold()
    {
        const Shown view(makeView());
        QSignalSpy failed(view.view.get(), &WebView::loadFailed);
        QSignalSpy commits(view.view.get(), &WebView::navigationCommitted);
        quint16 closedPort = 0;
        {
            QTcpServer reserved;
            QVERIFY(reserved.listen(QHostAddress::LocalHost));
            closedPort = reserved.serverPort();
        }
        LOAD(view, QUrl(u"http://127.0.0.1:%1/"_s.arg(closedPort)));
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().constFirst().value<LoadFailure>(), LoadFailure::Network);
        QCOMPARE(commits.size(), 0);
        // A server that is just starting over hangs up without an answer. That passes as well.
        QTcpServer restarting;
        connect(&restarting, &QTcpServer::newConnection, &restarting, [&restarting]
        {
            QTcpSocket* socket = restarting.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] { socket->readAll(); socket->disconnectFromHost(); });
        });
        QVERIFY(restarting.listen(QHostAddress::LocalHost));
        LOAD(view, QUrl(u"http://127.0.0.1:%1/"_s.arg(restarting.serverPort())));
        QCOMPARE(failed.size(), 2);
        QCOMPARE(failed.constLast().constFirst().value<LoadFailure>(), LoadFailure::Network);
        m_site->answer(u"/circle"_s, "HTTP/1.1 302 Found\r\nLocation: /circle\r\n", {});
        LOAD(view, m_site->url(u"/circle"_s));
        QCOMPARE(failed.size(), 3);
        QCOMPARE(failed.constLast().constFirst().value<LoadFailure>(), LoadFailure::Redirects);
        QCOMPARE(commits.size(), 0);
        // A server's own "not found" page is a page.
        LOAD(view, m_site->url(u"/nowhere"_s));
        EXPECT_TITLE(view, u"missing"_s);
        QCOMPARE(failed.size(), 3);
        QCOMPARE(commits.size(), 1);
    }

    void aPageFromTheInternetCannotReachThisComputer_data()
    {
        QTest::addColumn<bool>("isPublic");
        QTest::newRow("from the internet") << true;
        QTest::newRow("an app on this computer") << false;
    }

    /** All servers here are on this computer. A page can ask to be treated as one from the internet, though. */
    void aPageFromTheInternetCannotReachThisComputer()
    {
#if __has_include(<QWebEngineView>)
        if (QByteArray(qWebEngineChromiumVersion()).split('.').value(0).toInt() < 140) { QSKIP("This engine cannot refuse it."); }
#endif
        QFETCH(const bool, isPublic);
        Site router;
        router.answer(u"/secret"_s, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nAccess-Control-Allow-Origin: *\r\n", "marker");
        router.answer(u"/picture"_s, "HTTP/1.1 200 OK\r\nContent-Type: image/svg+xml\r\n", "<svg xmlns='http://www.w3.org/2000/svg' width='1' height='1'/>");
        router.page(u"/frame"_s, "inside");
        const QByteArray there = router.url(u""_s, u"localhost"_s).toEncoded();
        m_site->page(u"/visitor"_s, "<body><script>(async () => {"
                     "const read = await fetch('" + there + "/secret').then(reply => reply.text(), () => 'no');"
                     "const seen = await new Promise(done => { const picture = new Image; picture.onload = () => done('picture');"
                     " picture.onerror = () => done('no'); picture.src = '" + there + "/picture'; });"
                     "const frame = document.createElement('iframe'); frame.src = '" + there + "/frame'; document.body.append(frame);"
                     "setTimeout(() => { document.title = read + ' ' + seen; }, 500); })();</script>",
                     isPublic ? "Content-Security-Policy: treat-as-public-address\r\n" : "");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/visitor"_s));
        EXPECT_TITLE(view, isPublic ? u"no no"_s : u"marker picture"_s);
        QCOMPARE(router.request(u"/secret"_s).isEmpty(), isPublic);
        QCOMPARE(router.request(u"/picture"_s).isEmpty(), isPublic);
        QCOMPARE(router.request(u"/frame"_s).isEmpty(), isPublic);
    }

    /** Who may count as the app's own site hangs on it: see url::isLanding(). */
    void everyStepOfARedirectIsTold()
    {
        const auto step = [this](const QString& from, const QString& to)
        {
            m_site->answer(from, "HTTP/1.1 302 Found\r\nLocation: " + m_site->url(to).toEncoded() + "\r\n", {});
        };
        step(u"/first"_s, u"/second"_s);
        step(u"/second"_s, u"/hello"_s);
        const Shown view(makeView());
        QSignalSpy steps(view.view.get(), &WebView::navigating);
        QSignalSpy commits(view.view.get(), &WebView::navigationCommitted);
        qsizetype before = -1;
        connect(view.view.get(), &WebView::navigationCommitted, this, [&] { before = steps.size(); });
        LOAD(view, m_site->url(u"/first"_s));
        QCOMPARE(commits.size(), 1);
        QCOMPARE(before, 3);
        for (const auto& [index, page] : { std::pair(0, u"/first"_s), std::pair(1, u"/second"_s), std::pair(2, u"/hello"_s) })
        {
            QCOMPARE(steps.at(index).constFirst().toUrl(), m_site->url(page));
        }
    }

    void badCertificateIsRefused()
    {
        QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
        configuration.setPrivateKey(QSslKey(TestKey, QSsl::Ec));
        configuration.setLocalCertificate(QSslCertificate(TestCertificate));
        configuration.setPeerVerifyMode(QSslSocket::VerifyNone);
        auto server = std::make_unique<QSslServer>();
        server->setSslConfiguration(configuration);
        Site secure(std::move(server));
        secure.useTls();
        secure.page(u"/hello"_s, "<title>reached</title>");

        const Shown view(makeView());
        QSignalSpy failed(view.view.get(), &WebView::loadFailed);
        LOAD(view, secure.url(u"/hello"_s));
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().constFirst().value<LoadFailure>(), LoadFailure::Certificate);
        QVERIFY(view->title() != u"reached"_s);
        QVERIFY(secure.request(u"/hello"_s).isEmpty()); // Not one byte of the request was sent.
    }

    void onlyWebAddressesLoad()
    {
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/hello"_s));
        QSignalSpy loading(view.view.get(), &WebView::loadingChanged);
        for (const char* address : { "file:///etc/passwd", "chrome://version", "data:text/html,<title>data</title>", "about:blank",
                                     "javascript:document.title='js'", "view-source:http://127.0.0.1/", "qrc:/guest.js", "mailto:a@b.example" })
        {
            view->load(QUrl(QString::fromLatin1(address)));
        }
        QTest::qWait(300);
        QCOMPARE(loading.size(), 0);
        QCOMPARE(view->url(), m_site->url(u"/hello"_s));
    }

    void pageCannotLeaveTheWeb_data()
    {
        QTest::addColumn<QByteArray>("address");
        QTest::newRow("file") << QByteArray("'file:///etc/passwd'");
        QTest::newRow("data") << QByteArray("'data:text/html,<title>data</title>'");
        QTest::newRow("blob") << QByteArray("URL.createObjectURL(new Blob(['<title>blob</title>'], { type: 'text/html' }))");
        QTest::newRow("chrome") << QByteArray("'chrome://version'");
    }
    void pageCannotLeaveTheWeb()
    {
        QFETCH(QByteArray, address);
        m_site->page(u"/go"_s, "<title>before</title><script>setTimeout(() => { location.href = " + address
                                   + "; setTimeout(() => { document.title = 'still here'; }, 300); }, 50)</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/go"_s));
        EXPECT_TITLE(view, u"still here"_s);
        QCOMPARE(view->url(), m_site->url(u"/go"_s));
        QCOMPARE(m_delegate.external.size(), 0); // Nor does the desktop hear of it.
        // The app hears of the one that pages use in good faith, so that it can say what became of the click.
        QCOMPARE(m_delegate.navigations.size(), qstrcmp(QTest::currentDataTag(), "blob") == 0 ? 1 : 0);
    }

    void framesMayUseBlobAndData()
    {
        m_site->page(u"/frames"_s, "<title>0</title><script>let n = 0; addEventListener('message', () => { document.title = ++n; });</script>"
                                   "<iframe src=\"data:text/html,<script>parent.postMessage(1,'*')</script>\"></iframe>"
                                   "<iframe id=b></iframe><iframe srcdoc=\"<script>parent.postMessage(1,'*')</script>\"></iframe>"
                                   "<script>b.src = URL.createObjectURL(new Blob([\"<script>parent.postMessage(1,'*')</\" + \"script>\"], { type: 'text/html' }))</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/frames"_s));
        EXPECT_TITLE(view, u"3"_s);
    }

    void otherSchemesGoToTheApp()
    {
        m_site->page(u"/mail"_s, "<title>before</title><iframe id=f></iframe><script>setTimeout(() => {"
                                 " f.contentWindow.location = 'msteams:from-a-frame';"
                                 " setTimeout(() => { location.href = 'mailto:a@b.example'; setTimeout(() => { document.title = 'still here'; }, 300); }, 200);"
                                 " }, 50)</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/mail"_s));
        EXPECT_TITLE(view, u"still here"_s);
        // The frame asked without a click, so it was not even mentioned.
        QCOMPARE(m_delegate.external, QList<QUrl> { QUrl(u"mailto:a@b.example"_s) });
        QCOMPARE(m_delegate.externalByUser, QList<bool> { false });
        QCOMPARE(view->url(), m_site->url(u"/mail"_s));

        // Whatever the version of the engine, a click is told apart from a page that acts on its own.
        m_site->page(u"/link"_s, "<title>0</title><body style='height:90vh'><a href='mailto:c@d.example' style='position:fixed;inset:0'>x</a>" + InputProbe);
        LOAD(view, m_site->url(u"/link"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        QTRY_COMPARE(m_delegate.external.size(), 2);
        QCOMPARE(m_delegate.externalByUser, (QList<bool> { false, true }));
    }

    void aMutedPageStaysMuted()
    {
#if __has_include(<QWebEngineView>)
        const Shown view(makeView());
        const QWebEnginePage* const page = view->widget()->findChild<QWebEngineView*>()->page();
        LOAD(view, m_site->url(u"/hello"_s));
        QVERIFY(!page->isAudioMuted());

        const Shown silent(makeView());
        silent->setMuted(true);                             // Before there is anything that could make a sound.
        const QWebEnginePage* const silentPage = silent->widget()->findChild<QWebEngineView*>()->page();
        LOAD(silent, m_site->url(u"/hello"_s));
        QVERIFY(silentPage->isAudioMuted());
        LOAD(silent, m_site->url(u"/hello"_s, u"localhost"_s));
        QVERIFY(silentPage->isAudioMuted());
        silent->setMuted(false);
        QVERIFY(!silentPage->isAudioMuted());
#else
        QSKIP("tst_engine_edge has the other one.");
#endif
    }

    void aRefusedNavigationIsNoNewDocument()
    {
#if __has_include(<QWebEngineView>)
        m_site->page(u"/stay"_s, "<title>0</title><script>const go = (to, title) => { location.href = to;"
                                 " setTimeout(() => { document.title = title; }, 200); };"
                                 " setTimeout(() => go('mailto:a@b.example', '1'), 100); setTimeout(() => go('/second', '2'), 600);</script>");
        m_site->page(u"/third"_s, "<title>third</title>");
        m_delegate.onNavigation = [](WebView&, const QUrl& url) { return url.path() != "/second"_L1; };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/stay"_s));
        int commits = 0;
        QObject::connect(view.view.get(), &WebView::navigationCommitted, view.view.get(), [&]() { ++commits; });
        // On a busy computer the engine tells of progress when it has already been told no.
        QWebEnginePage* page = view->widget()->findChild<QWebEngineView*>()->page();
        int refusals = 0;
        const auto late = connect(page, &QWebEnginePage::navigationRequested, page, [&]() { ++refusals; emit page->loadProgress(10); });
        EXPECT_TITLE(view, u"1"_s);
        QCOMPARE(refusals, 1);
        QCOMPARE(commits, 0);
        EXPECT_TITLE(view, u"2"_s);
        QCOMPARE(refusals, 2);
        QCOMPARE(commits, 0);
        disconnect(late);
        LOAD(view, m_site->url(u"/third"_s));
        QCOMPARE(commits, 1);
#else
        QSKIP("The other engine says when there is a new document.");
#endif
    }

    void aPageThatIsRefusedWhileItLoadsIsNew_data()
    {
        QTest::addColumn<QByteArray>("script");
        QTest::newRow("at once") << QByteArray("location.href = 'mailto:a@b.example';");
        QTest::newRow("when loaded") << QByteArray("onload = () => { location.href = 'mailto:a@b.example'; };");
        QTest::newRow("a refused site") << QByteArray("location.href = '/second';");
    }

    void aPageThatIsRefusedWhileItLoadsIsNew()
    {
        QFETCH(QByteArray, script);
        m_site->page(u"/first"_s, "<title>first</title>");
        m_site->page(u"/launcher"_s, "<title>launcher</title><script>" + script + "</script>");
        m_delegate.onNavigation = [](WebView&, const QUrl& url) { return url.path() != "/second"_L1; };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/first"_s));
        QList<QUrl> commits;
        QObject::connect(view.view.get(), &WebView::navigationCommitted, view.view.get(), [&](const QUrl& url) { commits.append(url); });
        LOAD(view, m_site->url(u"/launcher"_s));
        EXPECT_TITLE(view, u"launcher"_s);
        QTRY_COMPARE(commits, QList<QUrl> { m_site->url(u"/launcher"_s) });
        QTest::qWait(200);
        QCOMPARE(commits.size(), 1);

        // The app may close the page there and then.
        auto going = std::make_unique<Shown>(makeView());
        connect(going->view.get(), &WebView::navigationCommitted, this, [&]() { going.reset(); });
        going->view->load(m_site->url(u"/launcher"_s));
        QTRY_VERIFY_WITH_TIMEOUT(!going, LoadMs);
        QTest::qWait(200);
    }

    void delegateCanStopANavigation()
    {
        m_site->page(u"/leave"_s, "<title>before</title><script>setTimeout(() => { location.href = '/second'; }, 50)</script>");
        m_delegate.onNavigation = [](WebView&, const QUrl&) { return false; };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/leave"_s)); // Our own load() is not the page's navigation.
        QTRY_COMPARE(m_delegate.navigations, QList<QUrl> { m_site->url(u"/second"_s) });
        QTest::qWait(300);
        QCOMPARE(view->title(), u"before"_s);
        QVERIFY(m_site->request(u"/second"_s).isEmpty());
    }

    // --- Profiles ----------------------------------------------------------------------------------------------------

    void appsDoNotShareStorage()
    {
        m_site->page(u"/write"_s, "<script>document.cookie = 'who=alpha; max-age=3600'; localStorage.who = 'alpha'; document.title = 'written'</script>");
        m_site->page(u"/read"_s, "<script>document.title = document.cookie + '|' + localStorage.who</script>");
        const Shown alpha(makeView(u"alpha"_s));
        LOAD(alpha, m_site->url(u"/write"_s));
        EXPECT_TITLE(alpha, u"written"_s);

        const Shown beta(makeView(u"beta"_s));
        LOAD(beta, m_site->url(u"/read"_s));
        EXPECT_TITLE(beta, u"|undefined"_s);
        const Shown again(makeView(u"alpha"_s));
        LOAD(again, m_site->url(u"/read"_s));
        EXPECT_TITLE(again, u"who=alpha|alpha"_s);
    }

    void googleAppsShareOneSignIn()
    {
        m_site->page(u"/write"_s, "<script>document.cookie = 'who=me; max-age=3600'; document.title = 'written'</script>");
        m_site->page(u"/read"_s, "<script>document.title = 'c:' + document.cookie</script>");
        const Shown mail(makeView(u"gmail"_s));
        LOAD(mail, m_site->url(u"/write"_s));
        EXPECT_TITLE(mail, u"written"_s);
        {
            const Shown calendar(makeView(u"calendar"_s));
            LOAD(calendar, m_site->url(u"/read"_s));
            EXPECT_TITLE(calendar, u"c:who=me"_s);
            QCOMPARE(liveProfiles(), 1);
        }
        // One of them falling asleep must not pull the profile away under the others.
        m_engine->releaseProfile(u"calendar"_s);
        QTest::qWait(300);
        QCOMPARE(liveProfiles(), 1);
        LOAD(mail, m_site->url(u"/read"_s));
        EXPECT_TITLE(mail, u"c:who=me"_s);
        const Shown tasks(makeView(u"tasks"_s));
        LOAD(tasks, m_site->url(u"/read"_s));
        EXPECT_TITLE(tasks, u"c:who=me"_s);
        QVERIFY(!QFileInfo::exists(folderOf(u"calendar"_s)) && !QFileInfo::exists(folderOf(u"tasks"_s)));
    }

    void signInSurvivesSleep()
    {
        // No max-age: a cookie for this session only, as some companies' sign-in pages set it.
        m_site->page(u"/signin"_s, "<script>document.cookie = 'session=1'; document.title = 'in'</script>");
        m_site->page(u"/check"_s, "<script>document.title = 'c:' + document.cookie</script>");
        const QString id = u"sleeper"_s;
        {
            const Shown view(makeView(id));
            LOAD(view, m_site->url(u"/signin"_s));
            EXPECT_TITLE(view, u"in"_s);
        }
        for (int round = 0; round < 5; ++round)
        {
            m_engine->releaseProfile(id);
            if (round % 2) { QTRY_COMPARE(liveProfiles(), 0); } // Else: woken again in the same moment.
            const Shown view(makeView(id));
            LOAD(view, m_site->url(u"/check"_s));
            EXPECT_TITLE(view, u"c:session=1"_s);
        }
        // The next start of Comms Hub ends the session, as closing a browser would. Not one that is its own work, for the dock.
        for (const bool goesOn : { true, false })
        {
            m_engine->releaseProfile(id);
            QTRY_COMPARE(liveProfiles(), 0); // The next one could not use the folder yet.
            QVERIFY(startEngine(goesOn));
            const Shown view(makeView(id));
            LOAD(view, m_site->url(u"/check"_s));
            EXPECT_TITLE(view, goesOn ? u"c:session=1"_s : u"c:"_s);
        }
    }

    /** The engine goes on writing after a profile has gone. A page that opened meanwhile had no cookie at all. */
    void signInSurvivesAQuickWake()
    {
#ifdef Q_OS_LINUX
        const auto restore = qScopeGuard([] { flushMs = 0; });
        flushMs = 100;
        m_site->page(u"/check"_s, "<script>document.title = 'c:' + document.cookie</script>");
        const QString id = u"quick"_s;
        for (const QByteArray number : { "1", "2", "3" })
        {
            m_site->page(u"/signin"_s, "<script>document.cookie = 'account=" + number + "; max-age=86400'; document.cookie = 'session=" + number
                                           + "'; document.title = 'in " + number + "'</script>");
            {
                const Shown view(makeView(id));
                LOAD(view, m_site->url(u"/signin"_s));
                EXPECT_TITLE(view, u"in "_s + QString::fromLatin1(number));
            }
            m_engine->releaseProfile(id);
            QTRY_COMPARE(liveProfiles(), 0);
            if (number == "3") { QVERIFY(startEngine(true)); } // As when somebody quits and starts again at once.
            const Shown view(makeView(id));
            LOAD(view, m_site->url(u"/check"_s));
            EXPECT_TITLE(view, u"c:account=%1; session=%1"_s.arg(QLatin1StringView(number)));
        }
#else
        QSKIP("Written for Linux, where the test can make the disk slow.");
#endif
    }

    void signInOutlastsAKill()
    {
#ifdef Q_OS_UNIX
        m_site->page(u"/signin"_s, "<script>document.cookie = 'account=1; max-age=86400'; document.title = 'in'</script>");
        m_site->page(u"/check"_s, "<script>document.title = 'c:' + document.cookie</script>");
        // The program is killed as soon as it is told that everything is written.
        const QString folder = m_folder->filePath(u"killed"_s);
        QProcess app;
        app.setProcessChannelMode(QProcess::ForwardedChannels);
        startSelf(app, { KilledSwitch, folder, m_site->url(u"/signin"_s).toString() });
        QTRY_COMPARE_WITH_TIMEOUT(app.state(), QProcess::NotRunning, 60000);
        QCOMPARE(app.exitStatus(), QProcess::CrashExit);

        QString error;
        const ProfileFolder profiles(folder);
        QVERIFY(profiles.isValid());
        const std::unique_ptr<Engine> next = Engine::create({ profiles.path() }, &error);
        QVERIFY2(next, qPrintable(error));
        const Shown view(next->createView(service(u"killed"_s), m_delegate));
        LOAD(view, m_site->url(u"/check"_s));
        EXPECT_TITLE(view, u"c:account=1"_s);
#else
        QSKIP("The self-test tries this on Windows.");
#endif
    }

    void removalDeletesEverythingOnce()
    {
        const QString id = u"doomed"_s;
        int calls = 0;
        bool ok = false;
        {
            const Shown view(makeView(id));
            LOAD(view, m_site->url(u"/hello"_s));
            QVERIFY(QFileInfo::exists(folderOf(id)));
            m_engine->deleteProfileData(id, [&](bool result) { ++calls; ok = result; });
            QTest::qWait(300);
            QCOMPARE(calls, 0); // The page still uses it.
        }
        QTRY_COMPARE(calls, 1);
        QVERIFY(ok);
        QTest::qWait(500);
        QCOMPARE(calls, 1);
        QVERIFY(!QFileInfo::exists(folderOf(id)));
        QVERIFY(QDir(m_profiles->filePath(u".trash"_s)).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));

        m_engine->deleteProfileData(u"never-existed"_s, [&](bool result) { ++calls; ok = result; });
        QCOMPARE(calls, 1);
        QTRY_COMPARE(calls, 2);
        QVERIFY(ok);
    }

    void removalFinishesAtTheNextStart()
    {
        // The app ends right after somebody has removed an app and its data.
        const QString id = u"doomed-later"_s;
        {
            const Shown view(makeView(id));
            LOAD(view, m_site->url(u"/hello"_s));
            m_engine->deleteProfileData(id, {});
        }
        QVERIFY(makeView(u"untouched"_s));
        m_engine.reset();
        QVERIFY(QFileInfo::exists(folderOf(id)));
        QVERIFY(startEngine());
        QVERIFY(!QFileInfo::exists(folderOf(id)));
        QVERIFY(QFileInfo::exists(folderOf(u"untouched"_s)));
        QTRY_VERIFY(!QFileInfo::exists(m_profiles->filePath(u".trash"_s)));
    }

    void whatIsWrittenLongAfterwardsGoesToo()
    {
        // As Chromium's cache does now and then: seconds after the data has been deleted, the folder is there again.
        const QString id = u"doomed-late-write"_s;
        const QString used = u"gmail"_s;
        for (const QString& each : { id, used })
        {
            bool done = false;
            {
                const Shown view(makeView(each));
                LOAD(view, m_site->url(u"/hello"_s));
                m_engine->deleteProfileData(each, [&](bool) { done = true; });
            }
            QTRY_VERIFY(done);
        }
        QVERIFY(QDir().mkpath(folderOf(id) + u"/cache/index-dir"_s));
        // And one whose removal is still under way when the program ends.
        const QString last = u"doomed-at-the-end"_s;
        {
            const Shown view(makeView(last));
            LOAD(view, m_site->url(u"/hello"_s));
            m_engine->deleteProfileData(last, {});
        }
        QTRY_VERIFY(!QFileInfo::exists(folderOf(last)));
        QVERIFY(QDir().mkpath(folderOf(last) + u"/cache/index-dir"_s));
        QVERIFY(makeView(used));                            // Somebody has signed in there again.
        m_engine->releaseProfile(used);
        QTRY_COMPARE(liveProfiles(), 0);
        m_engine.reset();
        QVERIFY(startEngine());
        QVERIFY(!QFileInfo::exists(folderOf(id)));
        QVERIFY(!QFileInfo::exists(folderOf(last)));
        QVERIFY(QFileInfo::exists(folderOf(used)));
    }

    void aClearedAppStartsAnew()
    {
        // "Sign out and clear data": the app stays, and opens again as soon as the engine is done.
        m_site->page(u"/signin"_s, "<script>document.cookie = 'account=1; max-age=86400'; document.title = 'in'</script>");
        m_site->page(u"/check"_s, "<script>document.title = 'c:' + document.cookie</script>");
        const QString id = u"gmail"_s;
        std::optional<bool> outcome;
        {
            const Shown view(makeView(id));
            LOAD(view, m_site->url(u"/signin"_s));
            EXPECT_TITLE(view, u"in"_s);
            m_engine->deleteProfileData(id, [&](bool result) { outcome = result; });
        }
        QTRY_COMPARE(outcome, true);
        QVERIFY(!QFileInfo::exists(folderOf(id)));
        {
            const Shown view(makeView(u"calendar"_s)); // The same sign-in.
            LOAD(view, m_site->url(u"/check"_s));
            EXPECT_TITLE(view, u"c:"_s);
            LOAD(view, m_site->url(u"/signin"_s));
            EXPECT_TITLE(view, u"in"_s);
        }
        // What was signed in to since then is not deleted by the next start.
        m_engine->releaseProfile(id);
        QTRY_COMPARE(liveProfiles(), 0);
        QVERIFY(startEngine());
        const Shown view(makeView(id));
        LOAD(view, m_site->url(u"/check"_s));
        EXPECT_TITLE(view, u"c:account=1"_s);
    }

    void aSignInAfterAFailedDeletionStays()
    {
        m_site->page(u"/signin"_s, "<script>document.cookie = 'account=1; max-age=86400'; document.title = 'in'</script>");
        m_site->page(u"/check"_s, "<script>document.title = 'c:' + document.cookie</script>");
        const QString id = u"half-deleted"_s;
        // What the engine leaves behind to go on with it at the next start.
        QVERIFY(QDir().mkpath(folderOf(id)));
        QFile mark(folderOf(id) + u"/delete-me"_s);
        QVERIFY(mark.open(QIODevice::WriteOnly));
        mark.close();
        {
            const Shown view(makeView(id));
            LOAD(view, m_site->url(u"/signin"_s));
            EXPECT_TITLE(view, u"in"_s);
        }
        m_engine->releaseProfile(id);
        QTRY_COMPARE(liveProfiles(), 0);
        QVERIFY(startEngine());
        const Shown view(makeView(id));
        LOAD(view, m_site->url(u"/check"_s));
        EXPECT_TITLE(view, u"c:account=1"_s);
    }

    // --- Drafts, unload, capture -------------------------------------------------------------------------------------

    void draftsAreNoticed()
    {
        m_site->page(u"/draft"_s, "<title>draft</title><textarea id=t autofocus></textarea><script>t.focus()</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/draft"_s));
        QVERIFY(acceptsInput(*view.view));
        GuestState state = guestState(*view.view);
        QVERIFY(state.answered);
        QVERIFY(!state.draft);
        QCOMPARE(state.captures, 0);
        QTest::keyClicks(inputOf(*view.view), u"hi"_s);
        QTRY_VERIFY(guestState(*view.view).draft);
        QTest::keyClick(inputOf(*view.view), Qt::Key_Backspace);
        QTest::keyClick(inputOf(*view.view), Qt::Key_Backspace);
        QTRY_VERIFY(!guestState(*view.view).draft);
    }

    void draftsThatDoNotCount_data()
    {
        QTest::addColumn<QByteArray>("editor");
        QTest::newRow("search role") << QByteArray("<input id=t role=searchbox>");
        QTest::newRow("search label") << QByteArray("<input id=t aria-label='Search people'>");
        QTest::newRow("search placeholder") << QByteArray("<div role=search><textarea id=t></textarea></div>");
        QTest::newRow("not text") << QByteArray("<input id=t type=date>");
    }
    void draftsThatDoNotCount()
    {
        QFETCH(QByteArray, editor);
        // Only the last key counts: those of acceptsInput() may still arrive after the page has said that it is ready.
        m_site->page(u"/search"_s, "<title>0</title>" + editor + "<script>t.focus(); addEventListener('keyup', ({ key }) => { if (key === '2') { document.title = 'typed'; } })</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/search"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::keyClicks(inputOf(*view.view), u"12"_s);
        EXPECT_TITLE(view, u"typed"_s);
        QVERIFY(!guestState(*view.view).draft);
    }

    void draftsInsideFrames_data()
    {
        QTest::addColumn<QByteArray>("html");
        const QByteArray report = "addEventListener('input', () => { top.postMessage('typed', '*'); });";
        const QByteArray fill = "const d = f.contentDocument; d.body.innerHTML = '<div id=e contenteditable>x</div>'; d.getElementById('e').textContent = '';"
                                "f.contentWindow.focus(); d.getElementById('e').focus(); f.contentWindow." + report;
        QTest::newRow("filled by script") << QByteArray("<iframe id=f></iframe><script>" + fill + "</script>");
        // What CKEditor and TinyMCE do: it takes the listeners off the frame's window.
        QTest::newRow("rewritten by script") << QByteArray("<iframe id=f></iframe><script>const o = f.contentDocument; o.open(); o.write('<body></body>'); o.close();" + fill + "</script>");
        QTest::newRow("inside a shadow tree") << QByteArray("<div id=h></div><script>const r = h.attachShadow({ mode: 'open' }); const f = document.createElement('iframe'); r.append(f);" + fill + "</script>");
        QTest::newRow("another site") << QByteArray("<iframe id=f src='http://localhost:{port}/editor'></iframe>");
        QTest::newRow("page rewritten") << QByteArray("<script>onload = () => setTimeout(() => { document.open(); document.write(\"<textarea id=t></textarea>\"); document.close(); t.focus();"
                                                      "addEventListener('input', () => { document.title = 'typed'; }); document.title = 'ready'; }, 50)</script>");
    }
    void draftsInsideFrames()
    {
        QFETCH(QByteArray, html);
        m_site->page(u"/editor"_s, "<textarea id=t></textarea><script>t.focus(); addEventListener('input', () => { top.postMessage('typed', '*'); }); top.postMessage('ready', '*')</script>");
        m_site->page(u"/host"_s, "<title>0</title><script>addEventListener('message', (e) => { document.title = e.data; });</script>" + html);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/host"_s));
        const QByteArray row(QTest::currentDataTag());
        if (row == "another site")
        {
            EXPECT_TITLE(view, u"ready"_s);
            QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(40, 30));
        }
        if (row == "page rewritten") { EXPECT_TITLE(view, u"ready"_s); }
        QTRY_VERIFY2_WITH_TIMEOUT((QTest::keyClicks(inputOf(*view.view), u"a"_s), QTest::qWait(50), view->title() == u"typed"_s),
            qPrintable(view->title()), 5000);
        const GuestState state = guestState(*view.view);
        QVERIFY(state.answered);
        QVERIFY(state.draft);
    }

    /** Mail editors that stop the browser and write by themselves. The browser then never says that text has changed. */
    void draftsWrittenByThePage_data()
    {
        QTest::addColumn<QByteArray>("script");
        QTest::newRow("beforeinput") << QByteArray("e.addEventListener('beforeinput', (v) => { v.preventDefault(); write(v.data); });");
        QTest::newRow("keydown") << QByteArray("e.addEventListener('keydown', (v) => { if (v.key.length === 1 && !v.ctrlKey) { v.preventDefault(); write(v.key); } });");
        QTest::newRow("in a frame it fills itself") << QByteArray("e.addEventListener('keydown', (v) => { if (v.key.length === 1) { v.preventDefault(); write(v.key); } });");
        QTest::newRow("paste") << QByteArray("e.addEventListener('beforeinput', (v) => v.preventDefault());"
                                             "e.addEventListener('paste', (v) => { v.preventDefault(); write(v.clipboardData.getData('text')); });");
    }
    void draftsWrittenByThePage()
    {
        QFETCH(QByteArray, script);
        const QByteArray row(QTest::currentDataTag());
        const bool inFrame = row.startsWith("in a frame");
        m_site->page(u"/host"_s, "<title>0</title><script>onload = () => {"
            + QByteArray(inFrame ? "const f = document.createElement('iframe'); document.body.append(f); const d = f.contentDocument, w = f.contentWindow;" : "const d = document, w = window;")
            + "const e = d.createElement('div'); e.contentEditable = true; d.body.append(e); w.focus(); e.focus();"
              "const write = (text) => { e.append(text); document.title = 'typed'; }; " + script + " };</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/host"_s));
        QVERIFY(!guestState(*view.view).draft);
        QApplication::clipboard()->setText(u"pasted"_s);
        QTRY_VERIFY2_WITH_TIMEOUT((row == "paste" ? QTest::keyClick(inputOf(*view.view), Qt::Key_V, Qt::ControlModifier) : QTest::keyClicks(inputOf(*view.view), u"a"_s),
            QTest::qWait(50), view->title() == u"typed"_s), qPrintable(view->title()), LoadMs);
        QVERIFY(guestState(*view.view).draft);
    }

    /** A key that is a command writes nothing, and an editor may be full before anyone touches it. */
    void shortcutsAreNoDraft()
    {
        m_site->page(u"/host"_s, "<title>0</title><textarea id=t>Best regards</textarea><script>t.focus(); addEventListener('keyup', ({ key }) => { if (key === 'b') { document.title = 'pressed'; } })</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/host"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::keyClick(inputOf(*view.view), Qt::Key_B, Qt::ControlModifier);
        QTest::keyClick(inputOf(*view.view), Qt::Key_End);
        EXPECT_TITLE(view, u"pressed"_s);
        QVERIFY(!guestState(*view.view).draft);
    }

    /** After sending, the page takes the editor's frame away, and its scripts may still hold on to what was in it. */
    void aSentMailIsNoDraft()
    {
        m_site->page(u"/host"_s, "<title>0</title><iframe id=f></iframe><script>onload = () => { const d = f.contentDocument; d.body.innerHTML = '<div id=e contenteditable></div>';"
                                 "const e = d.getElementById('e'); window.kept = [e]; f.contentWindow.focus(); e.focus();"
                                 "f.contentWindow.addEventListener('input', () => { document.title = 'typed'; }); onhashchange = () => { f.remove(); document.title = 'sent'; }; }</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/host"_s));
        QTRY_VERIFY2_WITH_TIMEOUT((QTest::keyClicks(inputOf(*view.view), u"a"_s), QTest::qWait(50), view->title() == u"typed"_s), qPrintable(view->title()), LoadMs);
        QVERIFY(guestState(*view.view).draft);
        view->load(m_site->url(u"/host#sent"_s));
        EXPECT_TITLE(view, u"sent"_s);
        QVERIFY(!guestState(*view.view).draft);
    }

    /** A frame of another site that hangs, such as an advertisement, does not silence the page around it. */
    void aHungFrameDoesNotHideADraft()
    {
        m_site->page(u"/advert"_s, "<script>onmessage = () => { while (true) {} }; parent.postMessage('ready', '*')</script>");
        m_site->page(u"/host"_s, "<title>0</title><textarea id=t></textarea><script>onmessage = () => { document.title = 'ready'; t.focus(); };"
                                 "oninput = () => { document.title = 'typed'; f.contentWindow.postMessage('hang', '*'); }</script>"
                                 "<iframe id=f src='http://localhost:{port}/advert'></iframe>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/host"_s));
        QTRY_VERIFY2_WITH_TIMEOUT((QTest::keyClicks(inputOf(*view.view), u"a"_s), QTest::qWait(50), view->title() == u"typed"_s), qPrintable(view->title()), LoadMs);
        QTest::qWait(200);
        const GuestState state = guestState(*view.view, true, 1000);
        QVERIFY(!state.answered);
        QVERIFY(state.draft);
    }

    void unloadVeto_data()
    {
        QTest::addColumn<QByteArray>("html");
        QTest::addColumn<bool>("vetoes");
        QTest::newRow("no handler") << QByteArray() << false;
        QTest::newRow("handler without objection") << QByteArray("<script>addEventListener('beforeunload', () => {})</script>") << false;
        QTest::newRow("preventDefault") << QByteArray("<script>addEventListener('beforeunload', (e) => e.preventDefault())</script>") << true;
        QTest::newRow("returnValue") << QByteArray("<script>addEventListener('beforeunload', (e) => { e.returnValue = 'x'; })</script>") << true;
        QTest::newRow("onbeforeunload") << QByteArray("<script>onbeforeunload = () => 'unsaved'</script>") << true;
        QTest::newRow("in a foreign frame") << QByteArray("<iframe src='http://localhost:{port}/objects'></iframe>") << true;
        QTest::newRow("in a nested frame") << QByteArray("<iframe src='/nested'></iframe>") << true;
    }
    void unloadVeto()
    {
        QFETCH(QByteArray, html);
        QFETCH(bool, vetoes);
        m_site->page(u"/objects"_s, "<script>onbeforeunload = () => 'unsaved'</script>");
        m_site->page(u"/nested"_s, "<iframe src='http://localhost:{port}/objects'></iframe>");
        m_site->page(u"/unload"_s, "<title>unload</title>" + html);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/unload"_s));
        QVERIFY(!guestState(*view.view, false).vetoesUnload); // Not asked, not told.
        const GuestState state = guestState(*view.view, true);
        QVERIFY(state.answered);
        QCOMPARE(state.vetoesUnload, vetoes);
    }

    void hostilePageCannotBreakTheQuery()
    {
        m_site->page(u"/hostile"_s, "<title>0</title><script>"
                                    "try { window.__commsHubState = () => 'x'.repeat(1e6); } catch {}"
                                    "try { delete window.__commsHubState; } catch {}"
                                    "try { Object.defineProperty(window, '__commsHubState', { value: 1 }); } catch {}"
                                    "Object.prototype.toJSON = () => 'x'; JSON.stringify = () => { throw 1; }; WeakRef.prototype.deref = () => { throw 1; };"
                                    "EventTarget.prototype.addEventListener = () => { throw 1; }; Array.prototype.some = () => { throw 1; };"
                                    "document.title = Object.keys(window).includes('__commsHubState') ? 'visible' : 'hidden';</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/hostile"_s));
        EXPECT_TITLE(view, u"hidden"_s);
        const GuestState state = guestState(*view.view, true);
        QVERIFY(state.answered);
        QVERIFY(!state.draft);
        QVERIFY(!state.vetoesUnload);
        QCOMPARE(state.captures, 0);
    }

    void hungPageAnswersByTheDeadline()
    {
        m_site->page(u"/hang"_s, "<title>hanging</title><script>setTimeout(() => { while (true) {} }, 200)</script>");
        auto view = std::make_unique<Shown>(makeView());
        LOAD(*view, m_site->url(u"/hang"_s));
        QTest::qWait(500);
        const QList<qint64> pids = (*view)->processIds();
        QElapsedTimer clock;
        clock.start();
        const GuestState state = guestState(*view->view, true, 700);
        QVERIFY(!state.answered);
        QVERIFY2(clock.elapsed() >= 600 && clock.elapsed() < 2000, qPrintable(QString::number(clock.elapsed())));
        view.reset();
        QCOMPARE(pids.size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!isRunning(pids.constFirst()), LoadMs);
    }

    void queryDiesWithItsView()
    {
        int calls = 0;
        auto view = std::make_unique<Shown>(makeView());
        LOAD(*view, m_site->url(u"/hello"_s));
        (*view)->queryGuestState(true, 200, [&](GuestState) { ++calls; });
        view.reset();
        QTest::qWait(500);
        QCOMPARE(calls, 0);
    }

    /** Which languages those are for which system: tst_core_languages.cpp. */
    void sitesAreToldTheLanguages()
    {
#if __has_include(<QWebEngineView>)
        // Workers that several pages share, and service workers, are told only one.
        m_site->page(u"/languages"_s, "<script>new SharedWorker('/worker').port.onmessage = said => fetch('/asked').then(() => {"
                                      "document.title = navigator.language + ' ' + navigator.languages + ' ' + said.data; });</script>");
        m_site->answer(u"/worker"_s, "HTTP/1.1 200 OK\r\nContent-Type: text/javascript\r\n", "onconnect = page => page.ports[0].postMessage(navigator.language);");
        m_site->page(u"/asked"_s, "x");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/languages"_s));
        const QStringList told = languagesForSites(QLocale::system().uiLanguages(QLocale::TagSeparator::Dash));
        const QString engines = QLocale().bcp47Name();
        const QString toWorkers = told.constFirst() == "en-US"_L1 || engines == "en-POSIX"_L1 ? u"en-US"_s : engines;
        EXPECT_TITLE(view, QStringList({ told.constFirst(), told.join(u','), toWorkers }).join(u' '));
        for (const QString& path : { u"/languages"_s, u"/asked"_s })
        {
            QVERIFY2(m_site->request(path).contains("\r\nAccept-Language: " + acceptLanguage(told).toLatin1() + "\r\n"), m_site->request(path));
        }
#else
        QSKIP("Edge asks Windows by itself.");
#endif
    }

    void findsDictionaries()
    {
#if __has_include(<QWebEngineView>)
        const QTemporaryDir first;
        const QTemporaryDir second;
        for (const QString& path : { first.filePath(u"en_US.bdic"_s), first.filePath(u"fr.txt"_s), second.filePath(u"de-AT.bdic"_s) })
        {
            QVERIFY(QFile(path).open(QIODevice::WriteOnly));
        }
        const QStringList folders { first.path(), u"/nowhere"_s, second.path() };
        QCOMPARE(dictionariesFor({ u"en-US"_s, u"en"_s }, folders), QStringList { u"en_US"_s });
        QCOMPARE(dictionariesFor({ u"fr"_s, u"de-AT"_s, u"en-US"_s }, folders), (QStringList { u"de-AT"_s, u"en_US"_s }));
        QVERIFY(dictionariesFor({ u"pl"_s }, folders).isEmpty());
#else
        QSKIP("Only Qt WebEngine needs dictionaries.");
#endif
    }

    void folderInUseGivesNoView()
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0) // Before, the engine does not notice.
        const Shown view(makeView(u"in-use"_s));
        LOAD(view, m_site->url(u"/hello"_s));
        std::unique_ptr<Engine> first = std::move(m_engine);
        const auto restore = qScopeGuard([&] { m_engine = std::move(first); });
        QVERIFY(startEngine());
        QVERIFY(!makeView(u"in-use"_s));
        QCOMPARE(liveProfiles(), 0);
#endif
    }

    void watchingAStreamCounts()
    {
#if __has_include(<QWebEngineView>)
        // One view plays the call's server and sends a picture without sound. The other one watches with the settings every
        // app gets: it captures nothing, nothing is heard, and it never gives its own address away.
        QString address; // Pages see a random name instead, which only works where the network can look it up.
        for (const QHostAddress& own : QNetworkInterface::allAddresses())
        {
            if (own.protocol() == QAbstractSocket::IPv4Protocol && !own.isLoopback()) { address = own.toString(); break; }
        }
        if (address.isEmpty()) { QSKIP("needs a network"); }
        const QByteArray stream = "<title>0</title><canvas id=c width=64 height=64></canvas><video id=v muted autoplay></video><script>"
            "const pen = c.getContext('2d'); let n = 0; setInterval(() => { pen.fillStyle = n++ % 2 ? 'red' : 'blue'; pen.fillRect(0, 0, 64, 64); }, 50);"
            "const wire = new BroadcastChannel('wire'), end = new RTCPeerConnection(), isServer = location.pathname === '/server'; let leaked = '';"
            "const say = () => wire.postMessage({ type: end.localDescription.type, sdp: end.localDescription.sdp });"
            "end.onicecandidate = ({ candidate: own }) => { if (!own?.candidate) { return; } if (!isServer) { leaked = ' leaked'; return; }"
            " wire.postMessage({ candidate: own.candidate.replace(/\\S+\\.local/, '" + address.toLatin1() + "'), sdpMid: own.sdpMid }); };"
            "wire.onmessage = async ({ data }) => { if (data.candidate) { await end.addIceCandidate(data); return; }"
            " await end.setRemoteDescription(data); if (data.type === 'offer') { await end.setLocalDescription(); say(); } };"
            "end.ontrack = (e) => { v.srcObject = new MediaStream([e.track]); };"
            "end.ondatachannel = () => { document.title = 'data'; };"
            "setInterval(() => { if (v.videoWidth && end.signalingState !== 'closed') { document.title = 'watching' + leaked; } }, 50);"
            "async function send() { await end.setLocalDescription(); say(); }"
            "const act = { '#data': () => { end.createDataChannel('only data'); send(); },"
            " '#picture': () => { end.addTrack(c.captureStream(20).getTracks()[0]); send(); }, '#leave': () => { end.close(); document.title = 'left'; } };"
            "onhashchange = () => act[location.hash](); document.title = 'ready';</script>";
        m_site->page(u"/server"_s, stream);
        m_site->page(u"/viewer"_s, stream);
        const Shown server(makeView(u"stream"_s));
        LOAD(server, m_site->url(u"/hello"_s));
        auto* serverView = server.window.findChild<QWebEngineView*>();
        QVERIFY(serverView);
        serverView->page()->settings()->setAttribute(QWebEngineSettings::WebRTCPublicInterfacesOnly, false);
        LOAD(server, m_site->url(u"/server"_s));
        EXPECT_TITLE(server, u"ready"_s);

        const Shown viewer(makeView(u"stream"_s));
        LOAD(viewer, m_site->url(u"/viewer"_s));
        EXPECT_TITLE(viewer, u"ready"_s);
        server->load(m_site->url(u"/server#data"_s));
        EXPECT_TITLE(viewer, u"data"_s);
        QCOMPARE(guestState(*viewer.view).captures, 0); // Chat apps keep such a connection open all day.
        QVERIFY(guestState(*viewer.view).watching);         // Some meetings send their pictures that way.

        server->load(m_site->url(u"/server#picture"_s));
        EXPECT_TITLE(viewer, u"watching"_s);
        QVERIFY(!viewer->isAudible());
        QCOMPARE(guestState(*viewer.view).captures, 1);
        viewer->load(m_site->url(u"/viewer#leave"_s));
        EXPECT_TITLE(viewer, u"left"_s);
        QCOMPARE(guestState(*viewer.view).captures, 0);
#else
        QSKIP("Only Qt WebEngine lets a test play the server.");
#endif
    }

    /** Then the app refuses before it asks, which is what screenShareSaysWhatIsMissing() is about. */
    static bool cannotShare()
    {
#ifdef COMMSHUB_NO_PIPEWIRE
        return qgetenv("XDG_SESSION_TYPE").startsWith("wayland") && qEnvironmentVariableIsSet("WAYLAND_DISPLAY");
#else
        return false;
#endif
    }

    void screenShareNeedsAChoice()
    {
        if (QGuiApplication::platformName() == u"offscreen"_s) { QSKIP("Listing the screens needs a real display."); }
        if (cannotShare()) { QSKIP("This engine cannot share a screen on Wayland."); }
        m_site->page(u"/share"_s, "<title>0</title><body style='height:90vh'><script>onclick = () => navigator.mediaDevices.getDisplayMedia({ video: true })"
                                  ".then((s) => { window.s = s; document.title = 'sharing'; }, (e) => { document.title = e.name; })</script>" + InputProbe);
        const Shown view(makeView());
        const auto picker = [&] { return view.window.findChild<Box*>(u"screenPicker"_s); };
        const auto shareButton = [&] { return picker()->findChild<QPushButton*>(u"share"_s); };
        const auto screenList = [&] { return picker()->findChild<QListView*>(u"screens"_s); };
        const auto ask = [&]
        {
            LOAD(view, m_site->url(u"/share"_s));
            QVERIFY(acceptsInput(*view.view));
            QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        };

        // The app says no: no picker, no capture.
        ask();
        QTRY_VERIFY(view->title().endsWith(u"Error"_s));
        QCOMPARE(m_delegate.screenOrigins, QList<QUrl> { m_site->url(u"/share"_s) });
        QVERIFY(!picker());

        // Or it says who asks: the picker is the only question, with nothing chosen, and cancelling it refuses.
        m_delegate.asker = u"Requested by somebody."_s;
        ask();
        QTRY_VERIFY(picker());
        QVERIFY(m_delegate.asked.isEmpty());
        QCOMPARE(picker()->text(), u"alpha wants to share your screen"_s);
        QVERIFY(picker()->detail().startsWith(m_delegate.asker));
        QCOMPARE(picker()->defaultButton()->text(), u"Don't share"_s);
        QTest::qWait(500); // Time for the sources to arrive.
        QVERIFY(!shareButton()->isEnabled());
        const bool hasScreen = screenList()->model()->rowCount() > 0;
        QCOMPARE(view->title(), u"ready"_s);
        picker()->reject();
        QTRY_VERIFY(view->title().endsWith(u"Error"_s));
        QTRY_VERIFY(!picker());

        // Leaving the page takes the question along.
        ask();
        QTRY_VERIFY(picker());
        LOAD(view, m_site->url(u"/hello"_s));
        QTRY_VERIFY(!picker());

        if (!hasScreen) { QSKIP("This display lists no screen to share."); }
        ask();
        QTRY_VERIFY(picker());
        auto* screens = screenList();
        QTRY_VERIFY(screens->model()->rowCount() > 0);
        screens->setCurrentIndex(screens->model()->index(0, 0));
        auto* share = shareButton();
        QVERIFY(share->isEnabled());
        QCOMPARE(m_delegate.screensChosen, 0);
        share->click();
        EXPECT_TITLE(view, u"sharing"_s);
        QCOMPARE(guestState(*view.view).captures, 1);
        QCOMPARE(m_delegate.screensChosen, 1);
    }

    /** Three windows, since a test machine may have none: the engine's list is exchanged while the picker is made. */
    void onlyTheUserChoosesWhatIsShared()
    {
        if (QGuiApplication::platformName() == u"offscreen"_s) { QSKIP("Listing the screens needs a real display."); }
        if (cannotShare()) { QSKIP("This engine cannot share a screen on Wayland."); }
        class Exchange : public QObject
        {
        public:
            QStringListModel windows { { u"a"_s, u"b"_s, u"c"_s } };
            bool eventFilter(QObject* watched, QEvent* event) override
            {
                auto* const list = event->type() == QEvent::StyleChange ? qobject_cast<QListView*>(watched) : nullptr;
                if (list && list->objectName() == u"windows"_s && list->model() != &windows) { list->setModel(&windows); }
                return false;
            }
        } exchange;
        qApp->installEventFilter(&exchange);
        const auto undress = qScopeGuard([] { qApp->setStyleSheet({}); });
        qApp->setStyleSheet(u"hub--Box QListView::item { height: 40px; }"_s); // The app's own look makes rows higher as well.
        m_site->page(u"/share"_s, "<title>0</title><script>navigator.mediaDevices.getDisplayMedia({ video: true }).catch(() => {})</script>");
        m_delegate.asker = u"Requested by somebody."_s;
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/share"_s));
        QPointer<Box> picker;
        QTRY_VERIFY(picker = view.window.findChild<Box*>(u"screenPicker"_s));
        auto* const list = picker->findChild<QListView*>(u"windows"_s);
        const auto* const share = picker->findChild<QPushButton*>(u"share"_s);
        QStringListModel& windows = exchange.windows;
        QCOMPARE(list->model(), &windows);
        QCOMPARE(list->visualRect(windows.index(1)).top(), 40); // No row lies over another.

        QVERIFY(!share->isEnabled());
        list->setCurrentIndex(windows.index(1));
        QVERIFY(share->isEnabled());
        windows.removeRow(1);                               // It closes, and no other takes its place.
        QVERIFY(!share->isEnabled());
        list->setCurrentIndex(windows.index(0));
        list->clearSelection();                             // As a choice in the other list does.
        windows.removeRow(0);
        QVERIFY(!share->isEnabled());
        picker->reject();
        QTRY_VERIFY(!picker);
    }

    void screenShareSaysWhatIsMissing()
    {
#ifdef COMMSHUB_NO_PIPEWIRE
        const auto restore = qScopeGuard([type = qgetenv("XDG_SESSION_TYPE"), display = qgetenv("WAYLAND_DISPLAY")]
        {
            type.isEmpty() ? qunsetenv("XDG_SESSION_TYPE") : qputenv("XDG_SESSION_TYPE", type);
            display.isEmpty() ? qunsetenv("WAYLAND_DISPLAY") : qputenv("WAYLAND_DISPLAY", display);
        });
        qputenv("XDG_SESSION_TYPE", "wayland");
        qputenv("WAYLAND_DISPLAY", "wayland-0");
        m_site->page(u"/share"_s, "<title>0</title><script>onhashchange = () => navigator.mediaDevices.getDisplayMedia({ video: true })"
                                  ".catch((e) => { document.title = e.name + location.hash; })</script>");
        const Shown view(makeView());
        const auto boxes = [&] { return view.window.findChildren<Box*>(); };
        LOAD(view, m_site->url(u"/share"_s));
        view->load(m_site->url(u"/share#1"_s));
        QTRY_VERIFY2(view->title().endsWith(u"Error#1"_s), qPrintable(view->title()));
        QCOMPARE(boxes().size(), 1);
        QVERIFY(boxes().first()->detail().contains(u"PipeWire"_s));
        QVERIFY(m_delegate.screenOrigins.isEmpty()); // A yes would be of no use.
        QVERIFY(!view.window.findChild<QDialog*>(u"screenPicker"_s));
        view->load(m_site->url(u"/share#2"_s)); // The page cannot pile them up.
        QTRY_VERIFY2(view->title().endsWith(u"Error#2"_s), qPrintable(view->title()));
        QCOMPARE(boxes().size(), 1);
        boxes().first()->accept();
        QTRY_VERIFY(boxes().isEmpty());
#else
        QSKIP("This engine can share a screen on Wayland.");
#endif
    }

    void screenCannotBeTakenUnasked_data()
    {
        QTest::addColumn<QByteArray>("source");
        QTest::newRow("whole desktop") << QByteArray("chromeMediaSource: 'desktop', chromeMediaSourceId: 'screen:-1:0'");
        QTest::newRow("old spelling") << QByteArray("chromeMediaSource: 'screen', chromeMediaSourceId: 'screen:-1:0'");
        QTest::newRow("unnamed") << QByteArray("chromeMediaSource: 'desktop'");
        QTest::newRow("tab") << QByteArray("chromeMediaSource: 'tab'");
    }
    void screenCannotBeTakenUnasked()
    {
        if (QGuiApplication::platformName() == u"offscreen"_s) { QSKIP("Listing the screens needs a real display."); }
        QFETCH(QByteArray, source);
        // In a frame made on the spot, where guest.js has not run: nothing may depend on scripts.
        m_site->page(u"/spy"_s, "<title>0</title><script>onload = () => { const f = document.createElement('iframe'); document.body.append(f);"
                                "f.contentWindow.navigator.mediaDevices.getUserMedia({ video: { mandatory: { " + source + " } } })"
                                ".then(() => { document.title = 'watching'; }, (e) => { document.title = e.name; }); }</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/spy"_s));
        QTRY_VERIFY2_WITH_TIMEOUT(view->title().endsWith(u"Error"_s), qPrintable(view->title()), LoadMs);
        QVERIFY(m_delegate.asked.size() <= 1); // At most the ordinary question, which nobody answered here.
    }

    // --- Permissions and notifications -------------------------------------------------------------------------------

    void unansweredPermissionIsDenied()
    {
        m_site->page(u"/ask"_s, "<title>0</title><script>Notification.requestPermission().then((p) => { document.title = p; })</script>");
        m_delegate.notificationsCount = true;
        const Shown view(makeView(u"perm"_s));
        LOAD(view, m_site->url(u"/ask"_s));
        EXPECT_TITLE(view, u"denied"_s);
        QVERIFY(m_delegate.asked.contains(Permission::Notifications));
        QCOMPARE(url(m_delegate.origins.constLast()), url(m_site->url(u"/"_s)));
    }

    void permissionCanBeAnsweredLater()
    {
        m_site->page(u"/ask"_s, "<title>0</title><body style='height:90vh'><script>onclick = () => {"
                                " document.title = 'asking'; Notification.requestPermission().then((p) => { document.title = p; }); }</script>" + InputProbe);
        m_delegate.notificationsCount = true;
        const Shown view(makeView(u"perm-late"_s));
        LOAD(view, m_site->url(u"/ask"_s));
        QVERIFY(acceptsInput(*view.view));
        std::function<void(bool)> kept;
        m_delegate.onPermission = [&](WebView&, Permission, std::function<void(bool)> answer) { kept = std::move(answer); };
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        QTRY_VERIFY(kept);
        QTest::qWait(200);
        QCOMPARE(view->title(), u"asking"_s);
        kept(true);
        EXPECT_TITLE(view, u"granted"_s);
        kept(false); // A second answer changes nothing.
        QTest::qWait(100);
        QCOMPARE(view->title(), u"granted"_s);
    }

    void permissionAnswerForAnotherDocumentIsIgnored()
    {
        m_site->page(u"/ask"_s, "<title>0</title><body style='height:90vh'><script>onclick = () => { Notification.requestPermission(); }</script>" + InputProbe);
        m_site->page(u"/state"_s, "<script>document.title = Notification.permission</script>");
        m_delegate.notificationsCount = true;
        std::function<void(bool)> kept;
        {
            const Shown view(makeView(u"perm-moved"_s));
            LOAD(view, m_site->url(u"/ask"_s));
            QVERIFY(acceptsInput(*view.view));
            m_delegate.onPermission = [&](WebView&, Permission, std::function<void(bool)> answer) { if (!kept) { kept = std::move(answer); } };
            QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
            QTRY_VERIFY(kept);
            LOAD(view, m_site->url(u"/state"_s));
            kept(true);
            LOAD(view, m_site->url(u"/state"_s));
            QTRY_VERIFY(!view->title().isEmpty());
            QVERIFY(view->title() != u"granted"_s);
        }
        kept(true); // And after the view is gone: harmless.
    }

    void deviceQuestionsNameTheDevice()
    {
        m_site->page(u"/ask"_s, "<title>0</title><script>navigator.geolocation.getCurrentPosition(() => {}, () => {"
                                " document.title = 'no place'; })</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/ask"_s));
        EXPECT_TITLE(view, u"no place"_s);
        QCOMPARE(m_delegate.asked.size(), 0); // Never a question for the user.
    }

    /** Asks for the microphone whenever M is pressed, in the page itself or in its frame `f`, and shows how that ended. */
    static QByteArray microphonePage(const QByteArray& frame = {})
    {
        return "<title>0</title>" + frame + "<script>const tracks = []; let n = 0;"
               "onkeydown = (e) => { if (e.key === 'm') { (window.f ? f.contentWindow : window).postMessage('ask', '*'); } };"
               "onmessage = async ({ data }) => { if (data !== 'ask') { document.title = data; return; } let got = 'no'; ++n;"
               " try { tracks.push(...(await navigator.mediaDevices.getUserMedia({ audio: true })).getTracks()); got = 'yes'; } catch {}"
               " setTimeout(() => { top.postMessage(n + ' ' + got + ' ' + tracks.map((track) => track.readyState), '*'); }, 300); };</script>" + InputProbe;
    }

    void oneTimeYesIsForOneUse()
    {
        m_site->page(u"/embedded"_s, microphonePage());
        m_site->page(u"/calls"_s, microphonePage("<iframe id=f allow=microphone src='http://localhost:{port}/embedded'></iframe>"));
        std::function<void(bool)> kept;
        m_delegate.onPermission = [&](WebView&, Permission, std::function<void(bool)> answer) { kept = std::move(answer); };
        const Shown view(makeView(u"once"_s));
        LOAD(view, m_site->url(u"/calls"_s));
        QVERIFY(acceptsInput(*view.view));
        const auto ask = [&](bool allow)
        {
            QTest::keyClick(inputOf(*view.view), Qt::Key_M);
            QTRY_VERIFY(kept);
            std::exchange(kept, nullptr)(allow);
        };
        ask(true);
        EXPECT_TITLE(view, u"1 yes live"_s);
        QCOMPARE(m_delegate.origins, QList<QUrl> { m_site->url(u"/"_s, u"localhost"_s) });
        ask(false); // Asked again, and the first use goes on.
        EXPECT_TITLE(view, u"2 no live"_s);
        ask(true); // A no is no rule either.
        EXPECT_TITLE(view, u"3 yes live,live"_s);
        QCOMPARE(m_delegate.asked, (QList<Permission> { Permission::Microphone, Permission::Microphone, Permission::Microphone }));
    }

    void oneTimeYesForThePageEndsWithIt()
    {
        m_site->page(u"/calls"_s, microphonePage());
        std::function<void(bool)> kept;
        m_delegate.onPermission = [&](WebView&, Permission, std::function<void(bool)> answer) { kept = std::move(answer); };
        const Shown view(makeView(u"once-page"_s));
        const auto ask = [&]
        {
            LOAD(view, m_site->url(u"/calls"_s));
            QVERIFY(acceptsInput(*view.view));
            QTest::keyClick(inputOf(*view.view), Qt::Key_M);
            QTRY_VERIFY(kept);
            std::exchange(kept, nullptr)(true);
            EXPECT_TITLE(view, u"1 yes live"_s);
        };
        ask();
        // Not asked again while it is shown: the engine would end what is running.
        QTest::keyClick(inputOf(*view.view), Qt::Key_M);
        EXPECT_TITLE(view, u"2 yes live,live"_s);
        QVERIFY(!kept);
        ask(); // Loaded again it is asked again.
        QCOMPARE(m_delegate.asked.size(), 2);

        view->forgetPermissions();
        QTest::keyClick(inputOf(*view.view), Qt::Key_M);
        QTRY_VERIFY(kept);
        std::exchange(kept, nullptr)(false);
        EXPECT_TITLE(view, u"2 no ended"_s); // Here the engine even ends what was running.
    }

    void ruleForTheMicrophoneStaysUntilForgotten()
    {
        m_site->page(u"/calls"_s, microphonePage());
        m_delegate.onPermission = [](WebView&, Permission, const std::function<void(bool)>& answer) { answer(true); };
        const Shown view(makeView(u"rule"_s));
        LOAD(view, m_site->url(u"/calls"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::keyClick(inputOf(*view.view), Qt::Key_M);
        EXPECT_TITLE(view, u"1 yes live"_s);
        QTest::keyClick(inputOf(*view.view), Qt::Key_M);
        EXPECT_TITLE(view, u"2 yes live,live"_s);
        QCOMPARE(m_delegate.asked.size(), 1);

        m_delegate.onPermission = [](WebView&, Permission, const std::function<void(bool)>& answer) { answer(false); };
        view->forgetPermissions();
        QTest::keyClick(inputOf(*view.view), Qt::Key_M);
        EXPECT_TITLE(view, u"3 no ended,ended"_s);
        QCOMPARE(m_delegate.asked.size(), 2);
    }

    void notificationsReachTheAppAndClicksThePage()
    {
        m_site->page(u"/notify"_s, "<title>0</title><script>document.title = Notification.permission;"
                                   "const n = new Notification('Ann', { body: 'Hello', tag: 'chat' }); n.onclick = () => { document.title = 'clicked'; };</script>");
        m_delegate.notificationsCount = true;
        m_delegate.onPermission = [](WebView&, Permission, const std::function<void(bool)>& answer) { answer(true); };
        {
            const Shown view(makeView(u"notes"_s));
            LOAD(view, m_site->url(u"/notify"_s));
            EXPECT_TITLE(view, u"granted"_s); // Known before the page's first script, so it need not nag.
            QTRY_COMPARE(m_delegate.notifications.size(), size_t(1));
            const WebNotification& shown = m_delegate.notifications.front();
            QCOMPARE(shown.title, u"Ann"_s);
            QCOMPARE(shown.body, u"Hello"_s);
            QCOMPARE(shown.tag, u"chat"_s);
            QCOMPARE(shown.origin.port(), m_site->url(u"/"_s).port());
            shown.click();
            EXPECT_TITLE(view, u"clicked"_s);
        }
        m_delegate.notifications.front().click(); // The page is gone.
        m_delegate.notifications.front().close();
        m_engine->releaseProfile(u"notes"_s);
        QTRY_COMPARE(liveProfiles(), 0);
        m_delegate.notifications.front().click(); // The profile too.
    }

    // --- Windows -----------------------------------------------------------------------------------------------------

    void unansweredWindowIsBlocked()
    {
        m_site->page(u"/open"_s, TryWindow);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/open"_s));
        EXPECT_TITLE(view, u"blocked"_s);
        QCOMPARE(m_delegate.windows, QList<QUrl> { m_site->url(u"/second"_s) });
        QVERIFY(m_site->request(u"/second"_s).isEmpty());
    }

    void windowsSayWhetherSomebodyClicked_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<int>("button");
        QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
        const QByteArray cover = " style='position:fixed;inset:0'>x</";
        const auto row = [](const char* name, const QByteArray& body, int button = Qt::LeftButton, Qt::KeyboardModifiers modifiers = {})
        { QTest::newRow(name) << body << button << modifiers; };
        row("script", "<script>onclick = () => { window.open('/second'); }</script>");
        row("script, empty", "<script>onclick = () => { window.open(''); }</script>");
        row("script, later", "<script>onclick = () => { setTimeout(() => { window.open('/second', 'x', 'noopener'); }, 500); }</script>");
        row("link", "<a target=_blank href='/second'" + cover + "a>");
        row("link with opener", "<a target=_blank rel=opener href='/second'" + cover + "a>");
        row("link without referrer", "<a target=_blank rel=noreferrer href='/second'" + cover + "a>");
        row("form", "<form target=_blank action='/second'><button" + cover + "button></form>");
        row("Ctrl and click", "<a href='/second'" + cover + "a>", Qt::LeftButton, Qt::ControlModifier);
        row("middle button", "<a href='/second'" + cover + "a>", Qt::MiddleButton);
        row("Enter", "<a id=a target=_blank href='/second'" + cover + "a><script>a.focus()</script>", Qt::NoButton);
        row("nobody", "<script>setTimeout(() => { window.open('/second'); }, 100)</script>", -1);
        row("nobody, link", "<a id=a target=_blank href='/second'>x</a><script>setTimeout(() => { a.click(); }, 100)</script>", -1);
    }
    void windowsSayWhetherSomebodyClicked()
    {
        QFETCH(QByteArray, body);
        QFETCH(int, button);
        QFETCH(Qt::KeyboardModifiers, modifiers);
        const bool clicked = button >= 0;
        m_site->page(u"/open"_s, "<title>0</title><body style='height:90vh'>" + body + (clicked ? InputProbe : QByteArray()));
        QList<bool> byUser;
        m_delegate.onNewWindow = [&](WebView&, const std::shared_ptr<NewWindowRequest>& request) { byUser.append(request->userInitiated); };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/open"_s));
        if (clicked)
        {
            QVERIFY(acceptsInput(*view.view));
            QCOMPARE(byUser.size(), 0);
            if (button == Qt::NoButton) { QTest::keyClick(inputOf(*view.view), Qt::Key_Return); }
            else { QTest::mouseClick(inputOf(*view.view), static_cast<Qt::MouseButton>(button), modifiers, QPoint(200, 200)); }
        }
        QTRY_COMPARE(byUser, QList<bool> { clicked });
    }

    void emptyWindowAsksWhereverItGoes_data()
    {
        QTest::addColumn<QByteArray>("move");
        QTest::newRow("address") << QByteArray("w.location = '/second'");
        QTest::newRow("replace") << QByteArray("w.location.replace('/second')");
        QTest::newRow("its own script") << QByteArray("w.document.write('<script>location.replace(\"/second\")</' + 'script>')");
        QTest::newRow("refresh") << QByteArray("w.document.write('<meta http-equiv=refresh content=\"0;url=/second\">'); w.document.close()");
    }
    void emptyWindowAsksWhereverItGoes()
    {
        QFETCH(QByteArray, move);
        m_site->page(u"/open"_s, "<title>0</title><script>const w = window.open('', 'x'); setTimeout(() => { " + move + "; }, 100)</script>");
        std::unique_ptr<Shown> popup;
        m_delegate.onNewWindow = [&](WebView&, const std::shared_ptr<NewWindowRequest>& request)
        {
            popup = std::make_unique<Shown>(makeView());
            request->accept(popup->view.get());
        };
        m_delegate.onNavigation = [&](WebView& source, const QUrl&) { return !popup || &source != popup->view.get(); };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/open"_s));
        QTRY_COMPARE(m_delegate.navigations, QList<QUrl> { m_site->url(u"/second"_s) });
        QTest::qWait(300);
        QVERIFY(popup);
        QVERIFY(m_site->request(u"/second"_s).isEmpty());
        QCOMPARE((*popup)->url().path(), u"blank"_s);
    }

    void acceptedWindowKeepsItsOpener()
    {
        m_site->page(u"/open"_s, "<title>0</title><script>addEventListener('message', (e) => { document.title = e.data; });"
                                 "window.w = window.open('/child', 'x', 'width=300,height=200,left=10,top=20')</script>");
        m_site->page(u"/child"_s, "<title>child</title><script>opener.postMessage('from child', '*'); setTimeout(() => close(), 300)</script>");
        std::unique_ptr<Shown> popup;
        std::optional<QRect> geometry;
        m_delegate.onNewWindow = [&](WebView&, const std::shared_ptr<NewWindowRequest>& request)
        {
            popup = std::make_unique<Shown>(makeView());
            geometry = request->requestedGeometry;
            request->accept(popup->view.get());
        };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/open"_s));
        EXPECT_TITLE(view, u"from child"_s);
        QVERIFY(popup);
        EXPECT_TITLE(*popup, u"child"_s);
        QCOMPARE(geometry, QRect(10, 20, 300, 200));
        QCOMPARE(m_delegate.navigations.size(), 0); // Going where window.open() said was agreed on already.
        QTRY_COMPARE(m_delegate.closing, QList<WebView*> { popup->view.get() });
    }

    void windowOfAnotherAppIsRefused()
    {
        m_site->page(u"/open"_s, TryWindow);
        std::unique_ptr<WebView> stranger = makeView(u"beta"_s);
        m_delegate.onNewWindow = [&](WebView&, const std::shared_ptr<NewWindowRequest>& request) { request->accept(stranger.get()); };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/open"_s));
        EXPECT_TITLE(view, u"blocked"_s);
        QVERIFY(m_site->request(u"/second"_s).isEmpty());
    }

    void aNewPageDoesNotFlash()
    {
#if __has_include(<QWebEngineView>)
        const auto before = qScopeGuard([palette = QApplication::palette()] { QApplication::setPalette(palette); });
        QPalette palette = QApplication::palette();
        const QColor around(0x20, 0x30, 0x40);
        palette.setColor(QPalette::Window, around);
        QApplication::setPalette(palette);
        const auto ground = [](const Shown& view) { return view.window.findChild<QWebEngineView*>()->page()->backgroundColor(); };

        m_site->page(u"/slow"_s, "<title>slow</title>text"); // Black on what is behind it, so that must be white again.
        m_site->delay(u"/slow"_s, 500);
        m_site->page(u"/open"_s, "<title>0</title><script>open('/slow', 'a', 'width=300,height=200'); open('', 'b', 'width=300,height=200')</script>");
        std::unique_ptr<Shown> loads, empty;
        m_delegate.onNewWindow = [&](WebView&, const std::shared_ptr<NewWindowRequest>& request)
        {
            std::unique_ptr<Shown>& popup = request->url.path() == u"/slow"_s ? loads : empty;
            popup = std::make_unique<Shown>(makeView());
            request->accept(popup->view.get());
        };
        const Shown view(makeView());
        QCOMPARE(ground(view), around);
        LOAD(view, m_site->url(u"/open"_s));
        QTRY_VERIFY(loads && empty);
        QCOMPARE(ground(*empty), QColor(Qt::white));         // Its opener may write into it right now.
        QCOMPARE(ground(*loads), around);
        EXPECT_TITLE(*loads, u"slow"_s);
        QTRY_COMPARE(ground(*loads), QColor(Qt::white));
        QTRY_COMPARE(ground(view), QColor(Qt::white));       // Although it is empty and never draws anything.
#else
        QSKIP("Only Qt WebEngine tells its colour.");
#endif
    }

    void lateWindowOpensWithoutOpener()
    {
        m_site->page(u"/open"_s, "<title>0</title><script>window.open('/child')</script>");
        m_site->page(u"/child"_s, "<script>document.title = opener === null ? 'alone' : 'has opener'</script>");
        std::shared_ptr<NewWindowRequest> kept;
        m_delegate.onNewWindow = [&](WebView&, std::shared_ptr<NewWindowRequest> request) { kept = std::move(request); };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/open"_s));
        QTRY_VERIFY(kept);
        const Shown popup(makeView());
        kept->accept(popup.view.get());
        EXPECT_TITLE(popup, u"alone"_s);
    }

    void reloadReplacesAPageThatHangs()
    {
        m_site->page(u"/hang"_s, "<title>hangs</title><script>setTimeout(() => { for (;;); }, 300)</script>");
        QWidget window;
        window.resize(400, 300);
        auto* layout = new QVBoxLayout(&window);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QElapsedTimer clock;
        clock.start();
        Service app = service(u"hanging"_s);
        app.url = m_site->url(u"/hang"_s);
        m_used.insert(app.id);
        HubConfig config;
        config.services = { app };
        config.settings.activeServiceId = app.id;
        ServiceManager manager([this](const Service& wanted) { return m_engine->createView(wanted, m_delegate); }, [&] { return clock.elapsed(); });
        int created = 0;
        connect(&manager, &ServiceManager::viewCreated, &window, [&](const QString&, WebView* view) { ++created; layout->addWidget(view->widget()); });
        connect(&manager, &ServiceManager::viewClosing, &window, [](const QString&, WebView* view) { view->widget()->setParent(nullptr); });
        manager.sync(config);
        QTRY_VERIFY(manager.view(app.id) && manager.view(app.id)->title() == u"hangs"_s);
        QTest::qWait(500);
        const qint64 pid = manager.view(app.id)->processIds().value(0);
        QVERIFY(isRunning(pid));

        m_site->page(u"/hang"_s, "<title>well</title>");
        manager.reload(app.id, false);
        QTRY_VERIFY_WITH_TIMEOUT(manager.view(app.id) && manager.view(app.id)->title() == u"well"_s, LoadMs);
        QCOMPARE(created, 2);
        QVERIFY(manager.view(app.id)->processIds().value(0) != pid);
        QTRY_VERIFY_WITH_TIMEOUT(!isRunning(pid), LoadMs); // It would keep a processor busy for good.

        // One that is well is only reloaded.
        m_site->page(u"/hang"_s, "<title>well again</title>");
        manager.reload(app.id, false);
        QTRY_VERIFY(manager.view(app.id)->title() == u"well again"_s);
        QTest::qWait(2300);
        QCOMPARE(created, 2);
    }

    void anEmptyErrorIsAFailure()
    {
        const auto error = [this](const QString& path, const QByteArray& type, const QByteArray& body)
        { m_site->answer(path, "HTTP/1.1 503 Service Unavailable\r\nContent-Type: " + type + "\r\n", body); };
        error(u"/nothing"_s, "text/html", {});
        error(u"/no-text"_s, "text/plain", "\n");
        error(u"/sorry"_s, "text/html", "<title>sorry</title>Back soon");
        error(u"/picture"_s, "text/html", "<img src=/x.png alt=''>");
        m_site->answer(u"/empty"_s, "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n", {});
        const Shown view(makeView());
        QSignalSpy failed(view.view.get(), &WebView::loadFailed);
        // The server's own words are the better explanation, and a page may be empty for a reason.
        for (const QString& path : { u"/sorry"_s, u"/picture"_s, u"/empty"_s }) { LOAD(view, m_site->url(path)); QTest::qWait(300); }
        QCOMPARE(failed.size(), 0);
        for (const QString& path : { u"/nothing"_s, u"/no-text"_s })
        {
            failed.clear();
            view->load(m_site->url(path));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().at(0).value<LoadFailure>(), LoadFailure::Other);
            QVERIFY(failed.constFirst().at(1).toString().contains(u"503"_s));
        }
        // Error 403 is told apart, and told once.
        const QScopedValueRollback wait(RefusalWatch::waitMs, 300);
        QSignalSpy refused(view.view.get(), &WebView::refused);
        m_site->answer(u"/refused"_s, "HTTP/1.1 403 Forbidden\r\nContent-Type: text/html\r\n", {});
        failed.clear();
        view->load(m_site->url(u"/refused"_s));
        QTRY_COMPARE(failed.size(), 1);
        QTest::qWait(800);
        QCOMPARE(failed.size() + refused.size(), 1);
        QCOMPARE(failed.constFirst().at(0).value<LoadFailure>(), LoadFailure::Refused);
        QVERIFY(failed.constFirst().at(1).toString().contains(u"403"_s));
        // An answer that comes late is not about the next page.
        LOAD(view, m_site->url(u"/nothing"_s));
        LOAD(view, m_site->url(u"/sorry"_s));
        failed.clear();
        QTest::qWait(300);
        QCOMPARE(failed.size(), 0);
    }

    void aSiteThatRefusesTheBrowserIsNoticed_data()
    {
        QTest::addColumn<QByteArray>("answer");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<bool>("isRefused");
        const QByteArray no = "403 Forbidden";
        const QByteArray words = "<title>Network Error</title><h1>Temporary Network Error</h1><p>Look at the <a href=/status>Status Page</a>.</p>";
        QTest::newRow("words and a link") << no << words << true;
        QTest::newRow("a frame that is not to be seen") << no << words + "<iframe src=/frame width=1 height=1 style='position: absolute; visibility: hidden'></iframe>" << true;
        QTest::newRow("a button that is not to be seen") << no << words + "<button style='display: none'>Go on</button>" << true;
        QTest::newRow("another error") << QByteArray("404 Not Found") << words << false;
        QTest::newRow("no error") << QByteArray("200 OK") << words << false;
        QTest::newRow("only a frame") << QByteArray("200 OK") << words + "<iframe src=/refused-frame></iframe>" << false;
        QTest::newRow("a button") << no << words + "<button>I am human</button>" << false;
        QTest::newRow("a form") << no << words + "<form><input type=password></form>" << false;
        QTest::newRow("a check in a frame") << no << words + "<iframe src=/frame></iframe>" << false;
        QTest::newRow("a check in a closed part") << no << words + "<div id=check></div><input type=hidden name=answer><script>"
            "check.attachShadow({ mode: 'closed' }).innerHTML = '<input type=checkbox>';</script>" << false;
        QTest::newRow("a check in an open part") << no << words + "<div id=check></div><script>"
            "check.attachShadow({ mode: 'open' }).innerHTML = '<div onclick=\"\">I am human</div>';</script>" << false;
        QTest::newRow("goes on by itself") << no << words + "<script>setTimeout(() => location.replace('/inside'), 100);</script>" << false;
        QTest::newRow("goes on to a slow page") << no << words + "<script>setTimeout(() => location.replace('/slow'), 100);</script>" << false;
        QTest::newRow("loads again and is let in") << no << words + "<script>setTimeout(() => location.reload(), 100);</script>" << false;
    }
    void aSiteThatRefusesTheBrowserIsNoticed()
    {
        QFETCH(QByteArray, answer);
        QFETCH(QByteArray, body);
        QFETCH(bool, isRefused);
        const QScopedValueRollback wait(RefusalWatch::waitMs, 600);
        const auto serves = [&](const QByteArray& status) { m_site->answer(u"/start"_s, "HTTP/1.1 " + status + "\r\nContent-Type: text/html\r\n", body); };
        serves(answer);
        m_site->answer(u"/refused-frame"_s, "HTTP/1.1 403 Forbidden\r\nContent-Type: text/html\r\n", "No");
        m_site->page(u"/frame"_s, "<title>frame</title>A frame");
        m_site->page(u"/inside"_s, "<title>inside</title>Welcome");
        m_site->page(u"/slow"_s, "<title>slow</title>Welcome");
        m_site->delay(u"/slow"_s, 1200);
        int asked = 0;
        m_site->onRequest = [&](const QString& path)
        {
            if (path != u"/start"_s || ++asked < 2) { return; }
            if (body.contains("reload()")) { m_site->page(path, "<title>inside</title>Welcome"); }
        };

        const Shown view(makeView());
        QSignalSpy refused(view.operator->(), &WebView::refused);
        QSignalSpy failed(view.operator->(), &WebView::loadFailed);
        LOAD(view, m_site->url(u"/start"_s));
        QCOMPARE(refused.size(), 0);                        // It may still go on.
        QTest::qWait(2000);
        QCOMPARE(refused.size(), isRefused ? 1 : 0);
        QCOMPARE(failed.size(), 0);                         // There is a page, and it stays.
        if (body.contains("script>setTimeout")) { QVERIFY(view->title() == u"inside"_s || view->title() == u"slow"_s); }
        if (!isRefused) { return; }

        // The user tries again: once more the same, and then it is let in.
        view->reload(false);
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 2, LoadMs);
        serves("200 OK");
        LOAD(view, m_site->url(u"/start"_s));
        QTest::qWait(1000);
        QCOMPARE(refused.size(), 2);
    }

    /** The same, as the app gets to know of it. */
    void onlyTheFirstPageSaysThatTheSiteRefusesTheBrowser()
    {
        const QScopedValueRollback wait(RefusalWatch::waitMs, 300);
        const QByteArray no = "HTTP/1.1 403 Forbidden\r\nContent-Type: text/html\r\n";
        m_site->answer(u"/home"_s, no, "<title>home</title>Not with this browser");
        m_site->answer(u"/deep"_s, no, "<title>deep</title>Not for you");
        QWidget window;
        auto* const layout = new QVBoxLayout(&window);
        window.resize(500, 400);
        QElapsedTimer clock;
        clock.start();
        ServiceManager manager([this](const Service& wanted) { return m_engine->createView(wanted, m_delegate); }, [&] { return clock.elapsed(); });
        connect(&manager, &ServiceManager::viewCreated, &window, [&](const QString&, WebView* view) { layout->addWidget(view->widget()); });
        connect(&manager, &ServiceManager::viewClosing, &window, [](const QString&, WebView* view) { view->widget()->setParent(nullptr); });
        window.show();
        Service app = service(u"refused"_s);
        app.url = m_site->url(u"/home#part"_s);             // To load such an address again can be no more than a jump.
        m_used.insert(app.id);
        HubConfig config;
        config.services = { app };
        config.settings.activeServiceId = app.id;
        manager.sync(config);
        const auto isRefused = [&] { return manager.state(app.id).reason == LoadFailure::Refused; };
        QTRY_VERIFY_WITH_TIMEOUT(isRefused(), LoadMs);
        QVERIFY(!manager.activeView());

        manager.retryFailed();
        QVERIFY(!isRefused());
        QTRY_VERIFY_WITH_TIMEOUT(manager.activeView(), LoadMs); // It has come anew.
        QTRY_VERIFY_WITH_TIMEOUT(isRefused(), LoadMs);
        manager.reload(app.id, false);
        QTRY_VERIFY_WITH_TIMEOUT(manager.activeView(), LoadMs);
        QTest::qWait(1000);
        QVERIFY(!isRefused());                              // The user has asked for the page itself.

        // Let in, and on to a page that is forbidden, before the first one has come to its end: then the engine tells of one load only.
        manager.sync({});
        QTRY_VERIFY(!manager.view(app.id));
        m_site->page(u"/home"_s, "<title>let in</title>Welcome<script src=/script></script>");
        m_site->page(u"/script"_s, "");
        m_site->delay(u"/script"_s, LoadMs);
        manager.sync(config);
        WebView* const view = manager.view(app.id);
        QVERIFY(view);
        QSignalSpy committed(view, &WebView::navigationCommitted);
        QSignalSpy loading(view, &WebView::loadingChanged);
        QTRY_COMPARE_WITH_TIMEOUT(committed.size(), 1, LoadMs);
        QCOMPARE(loading.size(), 1);                        // It has begun and not ended.
        view->load(m_site->url(u"/deep"_s));
        QTRY_COMPARE_WITH_TIMEOUT(view->title(), u"deep"_s, LoadMs);
        QTest::qWait(1000);
        QVERIFY(!isRefused());
        QVERIFY(manager.activeView());
    }

    void aRefusedAppIsAskedForAtItsAddress_data()
    {
        QTest::addColumn<std::function<void(ServiceManager&)>>("again");
        const auto row = [](const char* name, std::function<void(ServiceManager&)> again) { QTest::newRow(name) << std::move(again); };
        row("try again", [](ServiceManager& manager) { manager.reloadActive(false); });
        row("home", [](ServiceManager& manager) { manager.goHome(); });
        row("the network is back", [](ServiceManager& manager) { manager.retryFailed(); });
    }
    /** The address has led to a page that refuses everybody. Meanwhile it leads somewhere else. */
    void aRefusedAppIsAskedForAtItsAddress()
    {
        QFETCH(const std::function<void(ServiceManager&)>, again);
        const QScopedValueRollback wait(RefusalWatch::waitMs, 300);
        m_site->answer(u"/home"_s, "HTTP/1.1 302 Found\r\nLocation: /blocked\r\n", {});
        m_site->answer(u"/blocked"_s, "HTTP/1.1 403 Forbidden\r\nContent-Type: text/html\r\n", "<title>blocked</title>Not from this network");
        QWidget window;
        QElapsedTimer clock;
        clock.start();
        ServiceManager manager([this](const Service& wanted) { return m_engine->createView(wanted, m_delegate); }, [&] { return clock.elapsed(); });
        connect(&manager, &ServiceManager::viewCreated, &window, [&](const QString&, WebView* view) { view->widget()->setParent(&window); view->widget()->show(); });
        connect(&manager, &ServiceManager::viewClosing, &window, [](const QString&, WebView* view) { view->widget()->setParent(nullptr); });
        window.show();
        Service app = service(u"refused"_s);
        app.url = m_site->url(u"/home"_s);
        m_used.insert(app.id);
        HubConfig config;
        config.services = { app };
        config.settings.activeServiceId = app.id;
        manager.sync(config);
        QTRY_COMPARE_WITH_TIMEOUT(manager.state(app.id).reason, LoadFailure::Refused, LoadMs);
        m_site->page(u"/home"_s, "<title>let in</title>Welcome");
        again(manager);
        QTRY_COMPARE_WITH_TIMEOUT(manager.view(app.id)->title(), u"let in"_s, LoadMs);
    }

    // --- Downloads ---------------------------------------------------------------------------------------------------

    /** How a page that failed is tried again by itself: the server is asked once more, but no order is placed twice. */
    void loadingAgainSendsNoForm()
    {
#if __has_include(<QWebEngineView>)
        m_site->answer(u"/order"_s, "HTTP/1.1 500 Internal Server Error\r\nContent-Type: text/html\r\n", "");
        m_site->page(u"/basket"_s, "<title>basket</title><form id=f method=post action='/order#part'><input name=n value=1></form>");
        QStringList asked;
        m_site->onRequest = [&](const QString& path) { if (path == u"/order"_s) { asked.append(QString::fromLatin1(m_site->request(path).split(' ').first())); } };
        const Shown view(makeView());
        QSignalSpy failed(view.operator->(), &WebView::loadFailed);
        LOAD(view, m_site->url(u"/basket"_s));
        view.window.findChild<QWebEngineView*>()->page()->runJavaScript(u"f.submit()"_s);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, LoadMs);
        QCOMPARE(asked, QStringList { u"POST"_s });
        QCOMPARE(view->url(), m_site->url(u"/order#part"_s));
        view->load(view->url());
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 2, LoadMs);
        QCOMPARE(asked, (QStringList { u"POST"_s, u"GET"_s }));
#endif
    }

#if __has_include(<QWebEngineView>)
    /** Serves /start with a form in it, and notes how often `path` was asked for and by which method. */
    void serveForm(const QByteArray& form, const QString& path, QStringList& asked)
    {
        m_site->page(u"/start"_s, "<title>start</title><form id=f " + form + "><input name=n value=1></form>");
        m_site->onRequest = [this, path, &asked](const QString& wanted)
        { if (wanted == path) { asked.append(QString::fromLatin1(m_site->request(wanted).split(' ').first())); } };
    }
    static void run(const Shown& view, const QString& script) { view.window.findChild<QWebEngineView*>()->page()->runJavaScript(script); }
#endif

    void aReloadSendsNoFormUnasked_data()
    {
        QTest::addColumn<bool>("bypassCache");
        QTest::newRow("reload") << false;
        QTest::newRow("reload without the cache") << true;
    }

    void aReloadSendsNoFormUnasked()
    {
#if __has_include(<QWebEngineView>)
        QFETCH(bool, bypassCache);
        QStringList asked;
        serveForm("method=post action='/order'", u"/order"_s, asked);
        m_site->page(u"/order"_s, "<title>order</title>ordered");
        const Shown view(makeView());
        QSignalSpy held(view.operator->(), &WebView::formHeld);
        LOAD(view, m_site->url(u"/start"_s));
        QSignalSpy committed(view.operator->(), &WebView::navigationCommitted);
        run(view, u"f.submit()"_s);
        EXPECT_TITLE(view, u"order"_s);
        QTRY_COMPARE_WITH_TIMEOUT(committed.size(), 1, LoadMs); // On a busy machine that comes after the title.
        committed.clear();

        run(view, u"document.title = 'as it was'"_s);
        EXPECT_TITLE(view, u"as it was"_s);
        for (int time = 1; time <= 2; ++time)
        {
            view->reload(bypassCache);
            QTRY_COMPARE_WITH_TIMEOUT(held.size(), time, LoadMs);
            QCOMPARE(held.constLast().constFirst().toBool(), bypassCache);
        }
        QTest::qWait(300);
        QCOMPARE(asked, QStringList { u"POST"_s });
        QCOMPARE(view->title(), u"as it was"_s);
        QCOMPARE(committed.size(), 0);

        // The page still works, and a yes is good for one time.
        view->reloadWithForm(bypassCache);
        EXPECT_TITLE(view, u"order"_s);
        QCOMPARE(asked, (QStringList { u"POST"_s, u"POST"_s }));
        QCOMPARE(held.size(), 2);
        view->reload(bypassCache);
        QTRY_COMPARE_WITH_TIMEOUT(held.size(), 3, LoadMs);
        // Nor does anything of it stay behind.
        LOAD(view, m_site->url(u"/hello"_s));
        view->reload(bypassCache);
        QTRY_COMPARE_WITH_TIMEOUT(committed.size(), 3, LoadMs);
        QCOMPARE(held.size(), 3);
        QCOMPARE(asked.size(), 2);
#endif
    }

    void aReloadWithoutAFormAsksNothing_data()
    {
        QTest::addColumn<QByteArray>("form");
        QTest::addColumn<QByteArray>("head");
        QTest::addColumn<QString>("last"); // What the page on screen came of.
        QTest::newRow("a search") << QByteArray("method=get action='/find'") << QByteArray() << u"/find?n=1"_s;
        QTest::newRow("sent on after an order, as most do") << QByteArray("method=post action='/order'")
                                                          << QByteArray("HTTP/1.1 303 See Other\r\nLocation: /done\r\n") << u"/done"_s;
        QTest::newRow("sent on the old way") << QByteArray("method=post action='/order'") << QByteArray("HTTP/1.1 302 Found\r\nLocation: /done\r\n")
                                             << u"/done"_s;
    }

    void aReloadWithoutAFormAsksNothing()
    {
#if __has_include(<QWebEngineView>)
        QFETCH(QByteArray, form);
        QFETCH(QByteArray, head);
        QFETCH(QString, last);
        QStringList asked;
        serveForm(form, last, asked);
        m_site->page(last, "<title>there</title>there");
        if (!head.isEmpty()) { m_site->answer(u"/order"_s, head, ""); }
        const Shown view(makeView());
        QSignalSpy held(view.operator->(), &WebView::formHeld);
        LOAD(view, m_site->url(u"/start"_s));
        run(view, u"f.submit()"_s);
        EXPECT_TITLE(view, u"there"_s);
        view->reload(false);
        QTRY_COMPARE_WITH_TIMEOUT(asked, (QStringList { u"GET"_s, u"GET"_s }), LoadMs);
        QCOMPARE(held.size(), 0);
#endif
    }

    /** A server that passes the form itself on, a form in a window of its own, and one that is answered with an empty error. */
    void everyFormIsHeld()
    {
#if __has_include(<QWebEngineView>)
        QStringList asked;
        serveForm("method=post action='/passed'", u"/order"_s, asked);
        m_site->answer(u"/passed"_s, "HTTP/1.1 307 Temporary Redirect\r\nLocation: /order\r\n", "");
        m_site->page(u"/order"_s, "<title>order</title>ordered");
        const Shown view(makeView());
        QSignalSpy held(view.operator->(), &WebView::formHeld);
        LOAD(view, m_site->url(u"/start"_s));
        run(view, u"f.submit()"_s);
        EXPECT_TITLE(view, u"order"_s);
        view->reload(false);
        QTRY_COMPARE_WITH_TIMEOUT(held.size(), 1, LoadMs);

        std::unique_ptr<Shown> window;
        m_delegate.onNewWindow = [&](WebView&, const std::shared_ptr<NewWindowRequest>& request)
        {
            window = std::make_unique<Shown>(makeView());
            request->accept(window->view.get());
        };
        LOAD(view, m_site->url(u"/start"_s));
        run(view, u"f.target = '_blank'; f.submit()"_s);
        QTRY_VERIFY(window);
        EXPECT_TITLE(window->view, u"order"_s);
        QSignalSpy heldThere(window->view.get(), &WebView::formHeld);
        window->view->reload(false);
        QTRY_COMPARE_WITH_TIMEOUT(heldThere.size(), 1, LoadMs);
        window.reset();
        QCOMPARE(asked, (QStringList { u"POST"_s, u"POST"_s }));

        // It says again what was wrong, or an empty page would stand there once the user has said no.
        m_site->answer(u"/order"_s, "HTTP/1.1 500 Internal Server Error\r\nContent-Type: text/html\r\n", "");
        QSignalSpy failed(view.operator->(), &WebView::loadFailed);
        LOAD(view, m_site->url(u"/start"_s));
        run(view, u"f.submit()"_s);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, LoadMs);
        asked.clear();
        view->reload(false);
        QTRY_COMPARE_WITH_TIMEOUT(held.size(), 2, LoadMs);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 2, LoadMs);
        QCOMPARE(failed.at(1), failed.at(0));
        QCOMPARE(asked, QStringList());
        m_site->page(u"/order"_s, "<title>order</title>ordered");
        view->reloadWithForm(false);
        EXPECT_TITLE(view, u"order"_s);
        QCOMPARE(asked, QStringList { u"POST"_s });
#endif
    }

    /** "Leave this page?" comes before the engine tells of the form. Who has said yes to both is not asked a third time. */
    void aFormIsNotAskedAboutTwice()
    {
#if __has_include(<QWebEngineView>)
        QStringList asked;
        serveForm("method=post action='/order'", u"/order"_s, asked);
        m_site->page(u"/order"_s, "<title>0</title><input id=i autofocus><script>onbeforeunload = (e) => { e.preventDefault(); };"
                                  "i.oninput = () => { document.title = 'typed'; }</script>" + InputProbe);
        const Shown view(makeView());
        QSignalSpy held(view.operator->(), &WebView::formHeld);
        LOAD(view, m_site->url(u"/start"_s));
        run(view, u"f.submit()"_s);
        EXPECT_TITLE(view, u"0"_s);
        QVERIFY(acceptsInput(*view.view));
        QTest::keyClicks(inputOf(*view.view), u"x"_s);
        EXPECT_TITLE(view, u"typed"_s);
        QStringList boxes;
        QTimer person;
        connect(&person, &QTimer::timeout, this, [&]
        {
            auto* const box = qobject_cast<Box*>(QApplication::activeModalWidget());
            if (box) { boxes.append(box->text()); box->done(1); }
        });
        person.start(20);
        view->reload(false);
        QTRY_COMPARE_WITH_TIMEOUT(held.size(), 1, LoadMs);
        QCOMPARE(boxes, QStringList { u"Leave this page?"_s });
        QCOMPARE(view->title(), u"typed"_s);
        view->reloadWithForm(false);
        EXPECT_TITLE(view, u"0"_s);
        QCOMPARE(boxes.size(), 1);
        QCOMPARE(asked, (QStringList { u"POST"_s, u"POST"_s }));
#endif
    }

    void loadingAgainKeepsThePlace_data()
    {
        QTest::addColumn<bool>("shownBefore");
        QTest::addColumn<bool>("answers");
        QTest::newRow("never there") << false << false;
        QTest::newRow("there, and then the line is gone") << true << false;
        QTest::newRow("never there, an empty error") << false << true;
        QTest::newRow("there, and then an empty error") << true << true;
    }

    /** An address with a part after '#' is one to the engine that it need not load when it is there already. */
    void loadingAgainKeepsThePlace()
    {
        QFETCH(bool, shownBefore);
        QFETCH(bool, answers);
        const QUrl mail = m_site->url(u"/mail#inbox"_s);
        m_site->page(u"/mail"_s, "<title>mail</title>mail");
        const Shown view(makeView());
        QSignalSpy failed(view.operator->(), &WebView::loadFailed);
        if (shownBefore) { LOAD(view, mail); }
        if (answers) { m_site->answer(u"/mail"_s, "HTTP/1.1 503 Service Unavailable\r\nContent-Type: text/html\r\n", ""); }
        else { m_site->drop(u"/mail"_s); }
        if (shownBefore) { view->reload(false); }
        else { view->load(mail); }
        for (int time = 1; time <= 2; ++time)
        {
            QTRY_COMPARE_WITH_TIMEOUT(failed.size(), time, LoadMs);
            view->load(mail);
        }
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 3, LoadMs);
        m_site->page(u"/mail"_s, "<title>mail again</title>mail");
        m_site->drop({});
        view->load(mail);
        EXPECT_TITLE(view, u"mail again"_s);
        QCOMPARE(view->url(), mail);
        // Then it is a jump again, and the page stays as it is.
        int asked = 0;
        m_site->onRequest = [&](const QString&) { ++asked; };
        view->load(m_site->url(u"/mail#sent"_s));
        QTRY_COMPARE(view->url(), m_site->url(u"/mail#sent"_s));
        QTest::qWait(200);
        QCOMPARE(asked, 0);
    }

    void downloads()
    {
        m_site->answer(u"/file"_s, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=\"../../re:port.txt\"\r\n", "contents");
        m_site->page(u"/get"_s, "<title>get</title><script>setTimeout(() => { location.href = '/file'; }, 50)</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/get"_s));
        QSignalSpy failed(view.view.get(), &WebView::loadFailed);
        QTRY_COMPARE(m_delegate.downloads.size(), 1);
        QTest::qWait(300);
        QCOMPARE(m_delegate.finished.size(), 0); // No path: refused.

        const QString target = m_folder->filePath(u"saved here.txt"_s);
        m_delegate.onDownload = [&](WebView&, const QString&) { return target; };
        LOAD(view, m_site->url(u"/get"_s));
        QTRY_COMPARE(m_delegate.finished.size(), 1);
        QVERIFY(m_delegate.finished.constFirst().second);
        QCOMPARE(m_delegate.finished.constFirst().first, target);
        QFile file(target);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), "contents");
        const QString name = m_delegate.downloads.constLast();
        QVERIFY2(name.endsWith(u".txt"_s) && !name.contains(u'/') && !name.contains(u".."_s) && !name.contains(u':'), qPrintable(name));
        QCOMPARE(view->title(), u"get"_s); // The page stays.
        QCOMPARE(failed.size(), 0);
    }

    /** What the app needs to hold back a frame that saves one file after another, see DownloadGate, and to let go of them again. */
    void aDownloadTellsWhereItIsFrom()
    {
#if __has_include(<QWebEngineView>)
        const QByteArray save = "<script>const save = address => { const link = document.createElement('a'); link.href = address;"
                                " link.download = 'made.txt'; document.body.append(link); link.click(); };</script>";
        m_site->answer(u"/file"_s, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=\"a.txt\"\r\n", "contents");
        m_site->page(u"/frame"_s, save + "<body><script>save('/file')</script>");
        m_site->page(u"/own"_s, save + "<title>own</title><body><script>onmouseup = () => save(URL.createObjectURL(new Blob(['made here'])));</script>" + InputProbe);
        const Shown view(makeView());
        m_site->page(u"/get"_s, "<title>get</title><iframe src='" + m_site->url(u"/frame"_s, u"localhost"_s).toEncoded() + "'></iframe>");
        LOAD(view, m_site->url(u"/get"_s));
        QTRY_COMPARE(m_delegate.downloadOrigins.size(), 1);
        DownloadOrigin from = m_delegate.downloadOrigins.constFirst();
        QCOMPARE(from.url, m_site->url(u"/file"_s, u"localhost"_s));
        QVERIFY(from.isUnasked);

        // It was refused. The user says yes to it later.
        const auto saved = [this](const QString& name)
        {
            QFile file(m_folder->filePath(name));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QTest::qWait(300);
        m_delegate.onDownload = [&](WebView&, const QString& name) { return m_folder->filePath(u"again "_s + name); };
        from.again();
        QTRY_COMPARE(m_delegate.finished.size(), 1);
        // The link and the server each have a name for it. Which one counts depends on the age of the engine.
        const QString fetched = QFileInfo(m_delegate.finished.constFirst().first).fileName();
        QCOMPARE(saved(fetched), "contents");
        QVERIFY(QFile::remove(m_folder->filePath(fetched)));

        LOAD(view, m_site->url(u"/own"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        QTRY_COMPARE(m_delegate.downloadOrigins.size(), 3);
        from = m_delegate.downloadOrigins.constLast();
        QTRY_COMPARE(m_delegate.finished.size(), 2);
        QVERIFY(!from.isUnasked);
        QCOMPARE(from.url.scheme(), u"blob"_s);
        QVERIFY2(from.url.path().startsWith(m_site->url(u"/"_s).toString()), qPrintable(from.url.toString()));
        QCOMPARE(saved(u"again made.txt"_s), "made here");
        QVERIFY(QFile::remove(m_folder->filePath(u"again made.txt"_s)));
        from.again();
        QTRY_COMPARE(m_delegate.finished.size(), 3);
        QCOMPARE(saved(u"again made.txt"_s), "made here");
#else
        QSKIP("Edge asks about them itself.");
#endif
    }

    /** Some servers pack a file for longer than a click counts. The next one that comes without a click is nobody's wish. */
    void aLateDownloadBelongsToItsClick()
    {
#if __has_include(<QWebEngineView>)
        m_site->page(u"/own"_s, "<title>own</title><body><script>let clicks = 0; const save = () => { const link = document.createElement('a');"
                                " link.href = URL.createObjectURL(new Blob(['made here'])); link.download = 'made.txt'; link.click(); };"
                                " onmouseup = () => { if (++clicks === 1) { save(); } else { setTimeout(save, 16000); setTimeout(save, 17000); } };</script>"
                                + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/own"_s));
        QVERIFY(acceptsInput(*view.view));
        for (int click = 0; click < 2; ++click)
        {
            QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
            QTRY_COMPARE(m_delegate.downloadOrigins.size(), 1);
        }
        QTRY_COMPARE_WITH_TIMEOUT(m_delegate.downloadOrigins.size(), 3, 25000);
        QVERIFY(!m_delegate.downloadOrigins.at(0).isUnasked);
        QVERIFY(!m_delegate.downloadOrigins.at(1).isUnasked);
        QVERIFY(m_delegate.downloadOrigins.at(2).isUnasked);
#else
        QSKIP("Edge asks about them itself.");
#endif
    }

    void aFailedDownloadSaysWhy_data()
    {
        QTest::addColumn<bool>("cut");
        QTest::addColumn<DownloadProblem>("problem");
        QTest::newRow("the line was cut") << true << DownloadProblem::ConnectionLost;
        QTest::newRow("the folder is locked") << false << DownloadProblem::NotWritable;
    }

    void aFailedDownloadSaysWhy()
    {
        QFETCH(const bool, cut);
        QFETCH(const DownloadProblem, problem);
#ifdef Q_OS_UNIX
        if (!cut && geteuid() == 0) { QSKIP("No folder is locked for this user."); }
#endif
#if __has_include(<QWebEngineView>)
        const QScopedValueRollback quicker(ProfileHost::downloadPatienceMs, cut ? 1200 : 60000); // The disk is not waited for.
#endif
        const QString path = u"/file-%1"_s.arg(cut);
        m_site->answer(path, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=\"a.bin\"\r\n", QByteArray(5000, 'x'));
        if (cut) { m_site->cut(path); }
        m_site->page(u"/get-one"_s, "<title>get</title><script>setTimeout(() => { location.href = '" + path.toLatin1() + "'; }, 50)</script>");
        QTemporaryDir folder;
        if (!cut) { QVERIFY(QFile::setPermissions(folder.path(), QFile::ReadOwner | QFile::ExeOwner)); }
        m_delegate.onDownload = [&](WebView&, const QString& name) { return folder.filePath(name); };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/get-one"_s));
        QTRY_COMPARE(m_delegate.finished.size(), 1);
        QVERIFY(!m_delegate.finished.constFirst().second);
        QCOMPARE(m_delegate.problems.constFirst(), problem);
        QFile::setPermissions(folder.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QTRY_COMPARE(QDir(folder.path()).entryList(QDir::Files).size(), 0); // Nothing half done stays behind.
    }

    void aDownloadOutlastsALossOfTheLine()
    {
#if __has_include(<QWebEngineView>)
        QCOMPARE(ProfileHost::downloadPatienceMs, 60000);
        const QScopedValueRollback quicker(ProfileHost::downloadPatienceMs, 6000);
#endif
        // Sends half of a file and is gone, like the network when the lid is closed. Later it is back and has the rest.
        const QByteArray content = QByteArray(3000, 'a') + QByteArray(3000, 'b');
        const QByteArray head = "Content-Type: application/octet-stream\r\nETag: \"x\"\r\nAccept-Ranges: bytes\r\nConnection: close\r\n";
        QTcpServer server;
        int requests = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&]
        {
            QTcpSocket* const socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket]
            {
                const QByteArray request = socket->readAll();
                if (++requests == 1)
                {
                    socket->write("HTTP/1.1 200 OK\r\n" + head + "Content-Length: 6000\r\n\r\n" + content.first(3000));
                    server.close();
                }
                else if (request.contains("Range: bytes=3000-"))
                {
                    socket->write("HTTP/1.1 206 Partial Content\r\n" + head + "Content-Range: bytes 3000-5999/6000\r\nContent-Length: 3000\r\n\r\n" + content.sliced(3000));
                }
                else { socket->write("HTTP/1.1 200 OK\r\n" + head + "Content-Length: 6000\r\n\r\n" + content); }
                socket->disconnectFromHost();
            });
        });
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const quint16 port = server.serverPort();
        m_site->page(u"/get-half"_s, "<title>get</title><script>setTimeout(() => { location.href = 'http://127.0.0.1:" + QByteArray::number(port) + "/big.bin'; }, 50)</script>");
        const QString target = m_folder->filePath(u"big.bin"_s);
        m_delegate.onDownload = [&](WebView&, const QString&) { return target; };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/get-half"_s));
        QTRY_VERIFY(!server.isListening());
        QTest::qWait(1700); // Long enough for tries that fail.
        QCOMPARE(m_delegate.finished.size(), 0);
        QVERIFY(server.listen(QHostAddress::LocalHost, port));
        QTRY_COMPARE_WITH_TIMEOUT(m_delegate.finished.size(), 1, LoadMs);
        QVERIFY(m_delegate.finished.constFirst().second);
        QFile file(target);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), content);
    }

    void windowOpenedOnlyForADownloadIsClosed()
    {
        m_site->answer(u"/file"_s, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=a.bin\r\n", "contents");
        m_site->page(u"/open"_s, "<title>0</title><script>window.open('/file')</script>");
        std::unique_ptr<Shown> popup;
        m_delegate.onNewWindow = [&](WebView&, const std::shared_ptr<NewWindowRequest>& request)
        {
            popup = std::make_unique<Shown>(makeView());
            request->accept(popup->view.get());
        };
        m_delegate.onDownload = [&](WebView&, const QString& name) { return m_folder->filePath(name); };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/open"_s));
        QTRY_COMPARE(m_delegate.closing.size(), 1);
        QCOMPARE(m_delegate.closing.constFirst(), popup->view.get());
        popup.reset(); // Its download may still be running; the app then hears of it from the other page.
        QTRY_COMPARE(m_delegate.finished.size(), 1);
        QVERIFY(m_delegate.finished.constFirst().second);
    }

    // --- Dialogs -----------------------------------------------------------------------------------------------------

    void messageBoxesCannotTrapTheUser()
    {
        m_site->page(u"/alerts"_s, "<title>0</title><script>setTimeout(() => { let n = 0; while (n < 50) { alert(++n); } document.title = 'done'; }, 50)</script>");
        const Shown view(makeView());
        int boxes = 0;
        QTimer closer;
        connect(&closer, &QTimer::timeout, this, [&]
        {
            if (auto* box = qobject_cast<Box*>(QApplication::activeModalWidget())) { ++boxes; box->accept(); }
        });
        closer.start(20);
        LOAD(view, m_site->url(u"/alerts"_s));
        EXPECT_TITLE(view, u"done"_s);
        QVERIFY2(boxes >= 1 && boxes <= 4, qPrintable(QString::number(boxes)));
    }

    void theFirstDocumentMayAsk()
    {
        // In its head, so before the app has shown any of it.
        m_site->page(u"/head"_s, "<script>document.title = 'c:' + confirm('sure?') + ' p:' + prompt('Name?')</script>");
        const Waiting view(makeView());
        QVERIFY(view->widget()->isHidden());
        int asked = 0;
        QTimer typist;
        connect(&typist, &QTimer::timeout, this, [&]
        {
            auto* box = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!box) { return; }
            ++asked;
            if (auto* field = box->findChild<QLineEdit*>()) { field->setText(u"Ann"_s); }
            box->accept();
        });
        typist.start(20);
        LOAD(view, m_site->url(u"/head"_s));
        EXPECT_TITLE(view, u"c:true p:Ann"_s);
        QCOMPARE(asked, 2);
    }

    /** A box comes up when the page says so: perhaps under the second click, or in the middle of a word. */
    void boxesTakeNoHastyAnswer()
    {
        m_site->protect(u"/private"_s, "ann:secret");
        m_site->page(u"/hasty"_s, "<script>alert('a'); const c = confirm('b'); document.title = c + ',' + prompt('c'); location.href = '/private';</script>");
        const Shown view(makeView());
        QStringList hasty;
        QSet<QWidget*> tried;
        QTimer typist;
        connect(&typist, &QTimer::timeout, this, [&]
        {
            const QPointer<QDialog> box = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!box || !box->isVisible()) { return; }
            if (!tried.contains(box)) { tried.insert(box); return; }  // It has the keyboard by now.
            const auto* sheet = qobject_cast<Sheet*>(box.data());
            QVERIFY(sheet && sheet->isAskedByPage());
            const QList<QPushButton*> buttons = box->findChildren<QPushButton*>();
            QTest::keyClick(box, Qt::Key_Return);
            if (box && box->isVisible()) { QTest::keyClick(box, Qt::Key_Escape); }
            if (box && box->isVisible()) { QTest::mouseClick(buttons.constLast(), Qt::LeftButton); }
            if (!box || !box->isVisible()) { hasty.append(u"answered"_s); return; }
            hasty.append(u"held"_s);
            tried.remove(box);
            box->reject();
        });
        typist.start(20);
        LOAD(view, m_site->url(u"/hasty"_s));
        QTRY_COMPARE_WITH_TIMEOUT(hasty.size(), 4, LoadMs);
        QCOMPARE(hasty, QStringList(4, u"held"_s));
        EXPECT_TITLE(view, u"refused"_s);
    }

    void boxesNameWhoAsks()
    {
        m_site->page(u"/advert"_s, "<script>onmessage = () => { alert('<b>from the frame</b>'); confirm('sure?'); top.postMessage('frame got ' + prompt('Session expired. Password:'), '*'); }</script>");
        m_site->page(u"/boxes"_s, "<title>0</title><iframe id=f src='http://localhost:{port}/advert'></iframe><script>"
                                  "onmessage = ({ data }) => { document.title = data + ', page got ' + prompt('Your name?', 'nobody'); };"
                                  "onload = () => { f.contentWindow.postMessage(0, '*'); };</script>");
        const Shown view(makeView());
        QStringList boxes;
        QTimer typist;
        connect(&typist, &QTimer::timeout, this, [&]
        {
            auto* box = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!box) { return; }
            QStringList lines;
            for (const QLabel* label : box->findChildren<QLabel*>())
            {
                if (label->text().isEmpty()) { continue; }
                lines.append(label->textFormat() == Qt::PlainText ? label->text() : u"MARKUP"_s);
            }
            boxes.append(lines.join(u'|'));
            if (auto* field = box->findChild<QLineEdit*>()) { field->setText(u"Ann"_s); }
            box->accept();
        });
        typist.start(20);
        LOAD(view, m_site->url(u"/boxes"_s));
        EXPECT_TITLE(view, u"frame got null, page got Ann"_s);
        const QString page = u"alpha (%1)"_s.arg(url(m_site->url(u"/"_s)));
        const QString frame = url(m_site->url(u"/"_s, u"localhost"_s)) + u", a page inside alpha,"_s;
        QCOMPARE(boxes, (QStringList { frame + u" says:|<b>from the frame</b>"_s, frame + u" asks:|sure?"_s,
                                       frame + u" asked you to type something.|Comms Hub refused, because the answer might not go to alpha."_s,
                                       page + u" asks:|Your name?"_s }));
    }

    void backgroundPageShowsNoMessageBox_data()
    {
        QTest::addColumn<int>("how");
        QTest::newRow("another app is in front") << 0;
        QTest::newRow("window hidden") << 1;
        QTest::newRow("window minimised") << 2;
    }

    void backgroundPageShowsNoMessageBox()
    {
        QFETCH(const int, how);
        m_site->page(u"/later"_s, "<title>0</title><script>setTimeout(() => { alert('hello'); document.title = 'c:' + confirm('sure?'); }, 800)</script>");
        Shown view(makeView());
        LOAD(view, m_site->url(u"/later"_s));
        if (how == 0) { view->widget()->setParent(nullptr); }  // As the app does it.
        else if (how == 1) { view.window.hide(); }
        else { view.window.showMinimized(); }
        EXPECT_TITLE(view, u"c:false"_s); // Blocks here if a box opens: nobody would close it.
    }

    /** A page that was typed into and objects to leaving. "go" makes it leave by itself. */
    std::unique_ptr<Shown> typedInto(const QString& id)
    {
        m_site->page(u"/typed"_s, "<title>0</title><textarea autofocus style='width:300px;height:200px'></textarea><script>"
                                  "onbeforeunload = () => 'unsaved'; onkeyup = (e) => { document.title = e.key === 'a' ? 'typed' : 'ready'; };"
                                  "onmessage = ({ data }) => { location.href = data; };"
                                  "document.onvisibilitychange = () => { document.title = document.visibilityState; };"
                                  "setInterval(() => { if (document.title === 'hidden') { document.title = 'leaves'; location.href = '/second'; } }, 100);</script>");
        m_site->page(u"/second"_s, "<title>second</title>");
        auto shown = std::make_unique<Shown>(makeView(id));
        shown->view->load(m_site->url(u"/typed"_s));
        const bool typed = QTest::qWaitFor([&] { return shown->view->title() == u"0"_s; }, LoadMs) && acceptsInput(*shown->view)
            && QTest::qWaitFor([&]
            {
                QTest::mouseClick(inputOf(*shown->view), Qt::LeftButton, {}, QPoint(50, 50));
                QTest::keyClick(inputOf(*shown->view), Qt::Key_A);
                return QTest::qWaitFor([&] { return shown->view->title() == u"typed"_s; }, 200);
            }, LoadMs);
        return typed ? std::move(shown) : nullptr;
    }

    void aHiddenPageThatLeavesKeepsWhatWasTyped()
    {
        const std::unique_ptr<Shown> view = typedInto(u"alpha"_s);
        QVERIFY(view);
        view->view->widget()->setParent(nullptr);           // Another app comes to the front.
        view->view->setPace(Pace::Hidden);
        QTRY_COMPARE_WITH_TIMEOUT(view->view->title(), u"leaves"_s, LoadMs);
        QTest::qWait(700);
        QCOMPARE(view->view->title(), u"leaves"_s);         // It wanted to, and it stays, and no box asked.
        QCOMPARE(view->view->url(), m_site->url(u"/typed"_s));
        QVERIFY(!QApplication::activeModalWidget());
        // The app sends it away only after somebody has agreed.
        view->view->load(m_site->url(u"/second"_s));
        QTRY_COMPARE_WITH_TIMEOUT(view->view->title(), u"second"_s, LoadMs);
        QVERIFY(!QApplication::activeModalWidget());
    }

    void aVisiblePageAsksBeforeItLeaves()
    {
        const std::unique_ptr<Shown> view = typedInto(u"alpha"_s);
        QVERIFY(view);
        QStringList asked;
        int answer = 0;
        QTimer person;
        connect(&person, &QTimer::timeout, this, [&]
        {
            auto* const box = qobject_cast<Box*>(QApplication::activeModalWidget());
            if (!box) { return; }
            asked.append(box->text() + u" "_s + box->buttons().constLast()->text());
            box->done(answer);
        });
        person.start(20);
        view->view->load(m_site->url(u"/second"_s));
        QTRY_COMPARE(asked, QStringList { u"Leave this page? Leave"_s });
        QTest::qWait(500);
        QCOMPARE(view->view->title(), u"typed"_s);          // Still there.
        answer = 1;
        view->view->reload(false);
        QTRY_COMPARE_WITH_TIMEOUT(view->view->title(), u"0"_s, LoadMs);
        QCOMPARE(asked.size(), 2);
    }

    void aPageBehindItsBoxDoesNotCountAsHanging()
    {
        m_site->page(u"/waits"_s, "<title>0</title><script>setTimeout(() => { alert('hello'); document.title = 'done'; }, 200)</script>");
        Shown view(makeView());
        LOAD(view, m_site->url(u"/waits"_s));
        std::optional<GuestState> behind;
        QTimer person;
        connect(&person, &QTimer::timeout, this, [&]
        {
            auto* const box = qobject_cast<Box*>(QApplication::activeModalWidget());
            if (!box) { return; }
            person.stop();
            view->queryGuestState(false, 300, [&behind, box](const GuestState& state) { behind = state; box->done(0); });
        });
        person.start(20);
        QTRY_VERIFY_WITH_TIMEOUT(behind.has_value(), LoadMs);
        QVERIFY(!behind->answered);
        QVERIFY(behind->heldByBox);
        QTRY_COMPARE_WITH_TIMEOUT(view->title(), u"done"_s, LoadMs);
        const GuestState later = guestState(*view.view);
        QVERIFY(later.answered);
        QVERIFY(!later.heldByBox);
    }

    void viewCanGoWhileItsMessageBoxIsOpen_data()
    {
        QTest::addColumn<QByteArray>("script");
        QTest::newRow("while it loads") << QByteArray("alert('hello');");
        QTest::newRow("later") << QByteArray("onload = () => setTimeout(() => { alert('hello'); }, 200);");
    }

    void viewCanGoWhileItsMessageBoxIsOpen()
    {
        QFETCH(const QByteArray, script);
        m_site->page(u"/alert"_s, "<title>0</title><script>" + script + "</script>");
        auto view = std::make_unique<Shown>(makeView());
        bool gone = false;
        QTimer killer;
        connect(&killer, &QTimer::timeout, this, [&]
        {
            if (view && QApplication::activeModalWidget()) { view.reset(); gone = true; }
        });
        killer.start(20);
        (*view)->load(m_site->url(u"/alert"_s));             // Nothing says "loaded" any more when the view goes first.
        QTRY_VERIFY_WITH_TIMEOUT(gone, LoadMs);
        QTRY_VERIFY(!QApplication::activeModalWidget());
    }

    void anotherViewCanGoWhileAMessageBoxIsOpen()
    {
        m_site->page(u"/asks"_s, "<title>0</title><script>setTimeout(() => { alert('hello'); document.title = 'done'; }, 50)</script>");
        m_site->page(u"/other"_s, "<title>other</title>");
        std::unique_ptr<WebView> other = makeView(u"beta"_s);
        LOAD(other, m_site->url(u"/other"_s));
        EXPECT_TITLE(other, u"other"_s);
        const QPointer<WebView> watched = other.get();
        const Shown view(makeView());
        // The app frees a page inside such a loop only when the page is not itself waiting there: this is how it knows.
        QList<bool> waiting;
        QTimer killer;
        connect(&killer, &QTimer::timeout, this, [&]
        {
            QWidget* const box = QApplication::activeModalWidget();
            if (!box) { return; }
            if (other)
            {
                waiting = { view->isInCall(), other->isInCall() };
                other.release()->deleteLater();
            }
            else if (!watched) { box->close(); }
        });
        killer.start(20);
        LOAD(view, m_site->url(u"/asks"_s));
        EXPECT_TITLE(view, u"done"_s);
        QCOMPARE(waiting, (QList<bool> { true, false }));
        QVERIFY(!watched);
        QVERIFY(!view->isInCall());
    }

    void signInDialogNamesTheHost()
    {
        m_site->page(u"/private"_s, "<title>private</title>");
        m_site->protect(u"/private"_s, "ann:secret");
        const Shown view(makeView(u"auth"_s));
        QString text;
        QTimer typist;
        connect(&typist, &QTimer::timeout, this, [&]
        {
            QWidget* dialog = QApplication::activeModalWidget();
            if (!dialog || dialog->objectName() != u"signInDialog"_s) { return; }
            for (const QLabel* label : dialog->findChildren<QLabel*>()) { text += label->text() + u'\n'; }
            const QList<QLineEdit*> fields = dialog->findChildren<QLineEdit*>();
            for (QLineEdit* field : fields)
            {
                if (!field->text().isEmpty()) { text += u"PREFILLED"_s; }
                field->setText(field->echoMode() == QLineEdit::Password ? u"secret"_s : u"ann"_s);
            }
            qobject_cast<QDialog*>(dialog)->accept();
        });
        typist.start(20);
        LOAD(view, m_site->url(u"/private"_s));
        EXPECT_TITLE(view, u"private"_s);
        QVERIFY2(text.contains(u"http://127.0.0.1:"_s), qPrintable(text));
        QVERIFY(text.contains(u"not encrypted"_s));
        QVERIFY(!text.contains(u"PREFILLED"_s));
    }

    void theFirstPageMayAskForASignIn_data()
    {
        QTest::addColumn<bool>("proxy");
        QTest::newRow("site") << false;
        QTest::newRow("proxy") << true;
    }

    /** The answer that asks for it is the first thing an app hears of its site, so its page is still hidden then. */
    void theFirstPageMayAskForASignIn()
    {
        QFETCH(const bool, proxy);
        const auto restore = qScopeGuard([before = QNetworkProxy::applicationProxy()] { QNetworkProxy::setApplicationProxy(before); });
        const QUrl address = proxy ? QUrl(u"http://office.test/"_s) : m_site->url(u"/private"_s);
        const QString path = proxy ? address.toString() : u"/private"_s;
        m_site->page(path, "<title>private</title>");
        if (proxy)
        {
            m_site->guard(path, "ann:secret");
            const QUrl own = m_site->url(u"/"_s);
            QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, own.host(), quint16(own.port())));
        }
        else { m_site->protect(path, "ann:secret"); }
        const Waiting view(makeView(u"first"_s));
        QVERIFY(view->widget()->isHidden());
        int asked = 0;
        QTimer typist;
        connect(&typist, &QTimer::timeout, this, [&]
        {
            QWidget* dialog = QApplication::activeModalWidget();
            if (!dialog || dialog->objectName() != u"signInDialog"_s) { return; }
            ++asked;
            for (QLineEdit* field : dialog->findChildren<QLineEdit*>())
            {
                field->setText(field->echoMode() == QLineEdit::Password ? u"secret"_s : u"ann"_s);
            }
            qobject_cast<QDialog*>(dialog)->accept();
        });
        typist.start(20);
        LOAD(view, address);
        EXPECT_TITLE(view, u"private"_s);
        QCOMPARE(asked, 1);
    }

    void picturesCannotAskForPasswords()
    {
        m_site->protect(u"/secret.png"_s, "ann:secret");
        m_site->page(u"/tricky"_s, "<title>0</title><img src='http://localhost:{port}/secret.png' onerror=\"document.title = 'refused'\">");
        const Shown view(makeView(u"auth-2"_s));
        bool asked = false;
        QTimer watcher;
        connect(&watcher, &QTimer::timeout, this, [&]
        {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) { asked = true; dialog->reject(); }
        });
        watcher.start(20);
        LOAD(view, m_site->url(u"/tricky"_s));
        EXPECT_TITLE(view, u"refused"_s);
        QVERIFY(!asked);
    }

    void framesCannotAskForPasswords()
    {
        // Nor once the page has set off for the frame's own site, when that answers with nothing and so the page stays.
        m_site->protect(u"/secret"_s, "ann:secret");
        m_site->answer(u"/nothing"_s, "HTTP/1.1 204 No Content\r\n", {});
        m_site->page(u"/frame"_s, "<script>onmessage = async () => { const { status } = await fetch('/secret'); top.postMessage(status, '*'); }</script>");
        m_site->page(u"/tricky"_s, "<title>0</title><iframe id=f src='http://localhost:{port}/frame'></iframe><script>let n = 0;"
                                   "onmessage = ({ data }) => { document.title = ++n + ':' + data;"
                                   " if (n === 1) { location.href = 'http://localhost:{port}/nothing'; setTimeout(() => f.contentWindow.postMessage(0, '*'), 600); } };"
                                   "onload = () => f.contentWindow.postMessage(0, '*');</script>");
        const Shown view(makeView(u"auth-4"_s));
        bool asked = false;
        QTimer watcher;
        connect(&watcher, &QTimer::timeout, this, [&]
        {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) { asked = true; dialog->reject(); }
        });
        watcher.start(20);
        LOAD(view, m_site->url(u"/tricky"_s));
        EXPECT_TITLE(view, u"2:401"_s);
        QVERIFY(!m_site->request(u"/nothing"_s).isEmpty());
        QVERIFY(!asked);
    }

    void backgroundPagesCannotAskForPasswords()
    {
        m_site->protect(u"/private"_s, "ann:secret");
        Shown view(makeView(u"auth-3"_s));
        view.window.hide();
        bool asked = false;
        QTimer watcher;
        connect(&watcher, &QTimer::timeout, this, [&]
        {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) { asked = true; dialog->reject(); }
        });
        watcher.start(20);
        LOAD(view, m_site->url(u"/private"_s));
        EXPECT_TITLE(view, u"refused"_s);
        QVERIFY(!asked);
    }

    /** Another app comes to the front while it is open. */
    void theQuestionForAPasswordGoesWithItsPage()
    {
        m_site->protect(u"/private"_s, "ann:secret");
        const Shown view(makeView(u"auth-5"_s));
        const QSignalSpy failures(view.view.get(), &WebView::loadFailed);
        QElapsedTimer away;
        bool wasLeft = false;
        QTimer person;
        connect(&person, &QTimer::timeout, this, [&]
        {
            auto* const box = qobject_cast<SignInDialog*>(QApplication::activeModalWidget());
            if (!box) { return; }
            if (!away.isValid()) { view->widget()->setParent(nullptr); away.start(); }
            else if (away.elapsed() > 1000) { wasLeft = true; box->reject(); }
        });
        person.start(20);
        LOAD(view, m_site->url(u"/private"_s));
        EXPECT_TITLE(view, u"refused"_s);
        QVERIFY(away.isValid());
        QVERIFY2(!wasLeft, "the question lay in front of another app");
        QCOMPARE(failures.size(), 0);
    }

    void aReloadAsksForAPasswordOnce()
    {
        m_site->page(u"/private"_s, "<title>before</title>");
        const Shown view(makeView(u"auth-6"_s));
        LOAD(view, m_site->url(u"/private"_s));
        EXPECT_TITLE(view, u"before"_s);
        m_site->page(u"/private"_s, "<title>private</title>");
        m_site->protect(u"/private"_s, "ann:secret");
        const QSignalSpy failures(view.view.get(), &WebView::loadFailed);
        qsizetype atOnce = 0;
        QElapsedTimer reloaded;
        QTimer person;
        connect(&person, &QTimer::timeout, this, [&]
        {
            QList<SignInDialog*> boxes = view->widget()->findChildren<SignInDialog*>();
            boxes.removeIf([](const SignInDialog* box) { return !box->isVisible(); });
            atOnce = std::max(atOnce, boxes.size());
            if (boxes.isEmpty()) { return; }
            if (!reloaded.isValid()) { reloaded.start(); view->reload(false); }
            else if (reloaded.elapsed() > 1000)
            {
                for (QLineEdit* field : boxes.constLast()->findChildren<QLineEdit*>())
                {
                    field->setText(field->echoMode() == QLineEdit::Password ? u"secret"_s : u"ann"_s);
                }
                boxes.constLast()->accept();
            }
        });
        person.start(20);
        view->reload(false);
        EXPECT_TITLE(view, u"private"_s);
        QVERIFY(reloaded.isValid());
        QCOMPARE(atOnce, 1);
        QCOMPARE(failures.size(), 0);
    }

    void foldersAreUploadedOnlyAfterAQuestion()
    {
        const QString folder = m_folder->filePath(u"<b>papers"_s);
        QVERIFY(QDir().mkpath(folder));
        for (const QString& name : { u"a.txt"_s, u"b.txt"_s })
        {
            QFile file(folder + u'/' + name);
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write("x") == 1);
        }
        m_site->page(u"/upload"_s, "<title>0</title><body style='height:90vh'><input type=file id=f webkitdirectory hidden><script>"
                                   "f.onchange = () => { document.title = 'files: ' + f.files.length; }; f.oncancel = () => { document.title = 'none'; };"
                                   "onclick = () => { document.title = 'asking'; f.click(); }</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/upload"_s));
        QVERIFY(acceptsInput(*view.view));

        bool agree = false;
        bool hastyFolder = false;
        QStringList questions;
        QTimer person;
        connect(&person, &QTimer::timeout, this, [&]
        {
            QWidget* open = QApplication::activeModalWidget();
            if (auto* chooser = qobject_cast<QFileDialog*>(open))
            {
                // Somebody types, or clicks once more, just as it opens.
                if (!std::exchange(hastyFolder, true)) { QTest::keyClick(chooser, Qt::Key_Return); }
                if (!chooser->isVisible()) { return; }
                chooser->setDirectory(folder);
                chooser->findChild<QLineEdit*>()->setText(folder);
                QMetaObject::invokeMethod(chooser, "accept");
            }
            else if (auto* box = qobject_cast<Box*>(open))
            {
                QTest::keyClick(box, Qt::Key_U);
                QTest::keyClick(box, Qt::Key_Return);
                QVERIFY(box->isVisible());
                QCOMPARE(box->defaultButton()->text(), u"Cancel"_s);
                questions.append(box->text() + u'|' + box->detail());
                for (const QLabel* label : box->findChildren<QLabel*>()) { QVERIFY(label->text().isEmpty() || label->textFormat() == Qt::PlainText); }
                box->done(agree ? 1 : 0);
            }
        });
        person.start(50);
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        QTRY_COMPARE_WITH_TIMEOUT(questions.size(), 1, LoadMs);
        QVERIFY2(questions.constFirst().contains(QDir::toNativeSeparators(folder)), qPrintable(questions.constFirst()));
        EXPECT_TITLE(view, u"none"_s);

        agree = true;
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        EXPECT_TITLE(view, u"files: 2"_s);
        QCOMPARE(questions.size(), 2);
    }

    void aPageThatWasGivenAFileMayBeSendingIt_data()
    {
        QTest::addColumn<QByteArray>("field");
        QTest::newRow("in the document") << QByteArray("const f = document.createElement('input'); document.body.append(f);");
        QTest::newRow("outside of it") << QByteArray("const f = document.createElement('input');");
    }
    void aPageThatWasGivenAFileMayBeSendingIt()
    {
        QFETCH(const QByteArray, field);
        const QString path = m_folder->filePath(u"report.txt"_s);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("x") == 1);
        file.close();
        m_site->page(u"/upload"_s, "<title>0</title><body style='height:90vh'><script>" + field + "f.type = 'file'; f.hidden = true;"
                                   "f.addEventListener('change', () => { document.title = 'files: ' + f.files.length; }); f.oncancel = () => { document.title = 'none'; };"
                                   "onclick = (e) => { if (e.target !== f) { f.click(); } }</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/upload"_s));
        QVERIFY(acceptsInput(*view.view));
        bool agree = false;
        QTimer person;
        connect(&person, &QTimer::timeout, this, [&]
        {
            auto* const chooser = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!chooser || !chooser->isVisible()) { return; }
            chooser->setDirectory(m_folder->path());
            chooser->findChild<QLineEdit*>()->setText(path);
            QMetaObject::invokeMethod(chooser, agree ? "accept" : "reject");
        });
        person.start(50);
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        EXPECT_TITLE(view, u"none"_s);
        QVERIFY(guestState(*view.view).answered);
        QVERIFY(!guestState(*view.view).sending);
        agree = true;
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        EXPECT_TITLE(view, u"files: 1"_s);
        QVERIFY(guestState(*view.view).sending);
        LOAD(view, m_site->url(u"/hello"_s));               // The upload has gone with the page.
        QVERIFY(!guestState(*view.view).sending);
    }

    void aPastedPictureMayBeOnItsWay()
    {
        m_site->page(u"/chat"_s, "<title>0</title><textarea id=t autofocus></textarea><script>t.focus();"
                                 "addEventListener('paste', (e) => { document.title = 'pasted ' + e.clipboardData.files.length; })</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/chat"_s));
        QVERIFY(acceptsInput(*view.view));
        QImage picture(8, 8, QImage::Format_RGB32);
        picture.fill(Qt::red);
        const auto paste = [&] { QTest::keyClick(inputOf(*view.view), Qt::Key_V, Qt::ControlModifier); };
        QGuiApplication::clipboard()->setText(u"words"_s);
        paste();
        EXPECT_TITLE(view, u"pasted 0"_s);
        QVERIFY(!guestState(*view.view).sending);
        QGuiApplication::clipboard()->setImage(picture);
        paste();
        EXPECT_TITLE(view, u"pasted 1"_s);
        QVERIFY(guestState(*view.view).sending);
        QGuiApplication::clipboard()->clear();
    }

    void fileSystemAccessIsOff()
    {
        // Qt WebEngine's process crashes on some of these pickers, and a page can open them after a single click.
        m_site->page(u"/pickers"_s, "<script>document.title = [typeof showOpenFilePicker, typeof showSaveFilePicker, typeof showDirectoryPicker, typeof navigator.storage.getDirectory]</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/pickers"_s));
        EXPECT_TITLE(view, u"undefined,undefined,undefined,function"_s); // A site's own private storage stays.
    }

    void signInPromptsWaitForTheUser()
    {
        // A signed-out page that asks for a passkey by itself, the moment it loads.
        m_site->page(u"/passkey"_s, "<title>0</title><script>const from = performance.now();"
                                    "navigator.credentials.get({ publicKey: { challenge: new Uint8Array(16), rpId: 'localhost' } })"
                                    ".catch((error) => { document.title = error.name + (performance.now() - from > 400 ? ' held back' : ''); })</script>");
        const Shown view(makeView(u"passkey"_s));
        LOAD(view, m_site->url(u"/passkey"_s, u"localhost"_s));
        EXPECT_TITLE(view, u"NotAllowedError held back"_s);
        QVERIFY(!QApplication::activeModalWidget());
    }

    void aSecurityKeyIsAskedForByAPress()
    {
#if __has_include(<QWebEngineView>)
        const QByteArray request = "{ publicKey: { challenge: new Uint8Array(16), rpId: 'localhost' } }";
        m_site->page(u"/key"_s, "<title>0</title><body style='height:90vh'><script>onmousedown = () => { document.title = 'asked';"
                                "navigator.credentials.get(" + request + ").catch((e) => { document.title = e.name; }); }</script>" + InputProbe);
        // In a frame made on the spot, where guest.js has not run and holds nothing back.
        m_site->page(u"/sneaky"_s, "<title>0</title><script>onload = () => { const f = document.createElement('iframe'); document.body.append(f);"
                                   "f.contentWindow.navigator.credentials.get(" + request + ").catch((e) => { document.title = e.name; }); }</script>");
        m_site->page(u"/autofill"_s, "<title>0</title><input autocomplete='username webauthn' autofocus><script>onkeyup = () => { navigator.credentials.get("
                                     "Object.assign(" + request + ", { mediation: 'conditional' })).catch((e) => {}); document.title = 'ready'; }</script>");
        const auto box = [] { const QWidgetList all = QApplication::topLevelWidgets();
            const auto found = std::ranges::find_if(all, [](const QWidget* one) { return one->isVisible() && one->objectName() == u"securityKeyBox"_s; });
            return found == all.end() ? nullptr : static_cast<Box*>(*found); };
        const Shown view(makeView(u"key"_s));
        LOAD(view, m_site->url(u"/sneaky"_s, u"localhost"_s));
        if (!TellsOfWaiting<QWebEngineWebAuthUxRequest::WebAuthUxState>)
        {
            QTest::qWait(1000);
            QVERIFY(!box());
            QSKIP("This Qt does not tell when a page waits for a key.");
        }
        EXPECT_TITLE(view, u"NotAllowedError"_s);
        QVERIFY(!box());

        LOAD(view, m_site->url(u"/key"_s, u"localhost"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        QTRY_VERIFY(box());
        QCOMPARE(view->title(), u"asked"_s);
        QVERIFY(box()->detail().contains(u"localhost"_s));
        QTest::keyClick(box(), Qt::Key_Escape); // Meant for the page: too early to be an answer.
        QVERIFY(box());
        box()->reject();
        EXPECT_TITLE(view, u"NotAllowedError"_s);
        QTRY_VERIFY(!box());

        // The page goes, and its box with it.
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        QTRY_VERIFY(box());
        LOAD(view, m_site->url(u"/autofill"_s, u"localhost"_s));
        QTRY_VERIFY(!box());
        QVERIFY(acceptsInput(*view.view));
        QTest::qWait(500);
        QVERIFY(!box()); // Suggestions in a field are no question.
#endif
    }

    // --- Printing ----------------------------------------------------------------------------------------------------

    void printingAsksWhereTo()
    {
#if __has_include(<QWebEngineView>)
        m_site->page(u"/paper"_s, "<title>A <b>/ title</title><body style='height:90vh'>Words on paper<script>onmousedown = () => { for (let i = 0; i < 10; ++i) { print(); } }</script>"
                                  "<script>addEventListener('keyup', () => { document.title = 'ready'; setTimeout(() => { document.title = 'A <b>/ title'; }, 100); }, { once: true })</script>");
        m_site->page(u"/nagging"_s, "<title>nagging</title><script>setInterval(print, 100)</script>");
        std::optional<Shown> view(makeView(u"paper"_s));
        LOAD(*view, m_site->url(u"/paper"_s));
        QVERIFY(acceptsInput(*view->view));
        QTRY_VERIFY((*view)->title().startsWith(u"A "_s));
        QTest::mouseClick(inputOf(*view->view), Qt::LeftButton, {}, QPoint(200, 200));
        QTRY_COMPARE(printBoxes().size(), 1);
        QTest::keyClick(printBoxes().first(), Qt::Key_Escape); // Meant for the page: too early to be an answer.
        QTest::qWait(500);
        QCOMPARE(printBoxes().size(), 1);
        QCOMPARE(QApplication::activeModalWidget(), printBoxes().first());

        // Another page gets none meanwhile, and one that nobody sees gets none ever.
        Shown other(makeView(u"nagging"_s));
        LOAD(other, m_site->url(u"/nagging"_s));
        QTest::qWait(500);
        QCOMPARE(printBoxes().size(), 1);

        // The page goes as soon as the printing has begun. The file is whole all the same.
        other.window.hide();
        const QString target = m_folder->filePath(u"paper.pdf"_s);
        printTo(target);
        view.reset();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(target).size() > 0, LoadMs);
        QTRY_VERIFY(printBoxes().isEmpty());
        QFile file(target);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray written = file.readAll();
        QVERIFY(written.startsWith("%PDF") && written.trimmed().endsWith("%%EOF"));
        QTest::qWait(500);
        QCOMPARE(printBoxes().size(), 0);

        // A page that asks by itself gets its box, but not for ever.
        other.window.show();
        for (int round = 0; round < 3; ++round)
        {
            QTRY_COMPARE(printBoxes().size(), 1);
            printBoxes().first()->reject();
        }
        QTest::qWait(1000);
        QCOMPARE(printBoxes().size(), 0);
#endif
    }

    void aWindowOpenedToPrintStaysForIt()
    {
#if __has_include(<QWebEngineView>)
        m_site->page(u"/ticket"_s, "<title>ticket</title>Seat 12<script>setTimeout(() => { print(); close(); }, 300)</script>");
        const Shown view(makeView());
        view->load(m_site->url(u"/ticket"_s));
        QTRY_COMPARE_WITH_TIMEOUT(printBoxes().size(), 1, LoadMs);
        QTest::qWait(300);
        QVERIFY(m_delegate.closing.isEmpty());
        const QString target = m_folder->filePath(u"ticket.pdf"_s);
        printTo(target);
        QTRY_COMPARE_WITH_TIMEOUT(m_delegate.closing.size(), 1, LoadMs);
        QVERIFY(QFileInfo(target).size() > 0);
#endif
    }

    /**
     * A click on another app's notification puts that app in front of the page, but not in front of the print box. And the whole window
     * can go meanwhile, to the tray for instance: then the page gets the window's colour for its ground, until it has drawn again.
     */
    void aPageThatNobodySeesPrintsAsItLooks_data()
    {
        QTest::addColumn<bool>("isWindow");
        QTest::addColumn<bool>("isBack");
        QTest::addColumn<bool>("isPrinted");
        QTest::newRow("another app is in front") << false << false << true;
        QTest::newRow("the window is gone") << true << false << true;
        QTest::newRow("the window was gone") << true << true << true;
        QTest::newRow("the window is gone, and nothing is printed") << true << false << false;
    }
    void aPageThatNobodySeesPrintsAsItLooks()
    {
#if __has_include(<QWebEngineView>)
        const auto before = qScopeGuard([palette = QApplication::palette()] { QApplication::setPalette(palette); });
        QPalette dark = QApplication::palette();
        dark.setColor(QPalette::Window, QColor(10, 20, 30));
        QApplication::setPalette(dark);
        // What is on the sheet: every part of the file that can be unpacked. The rest has the time in it.
        const auto sheet = [](const QString& path)
        {
            QFile file(path);
            const QByteArray all = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray(), begin = "stream\n";
            QByteArray drawn;
            if (!all.trimmed().endsWith("%%EOF")) { return drawn; } // It is still being written.
            for (qsizetype at = all.indexOf(begin); at >= 0; at = all.indexOf(begin, at + 1))
            {
                if (all.sliced(0, at).endsWith("end")) { continue; }
                const qsizetype from = at + begin.size();
                drawn += qUncompress(QByteArray::fromHex("00100000") + all.sliced(from, all.indexOf("endstream", from) - from));
            }
            return drawn;
        };
        m_site->page(u"/bare"_s, "<title>bare</title>Words on paper<script>onload = () => { setTimeout(print, 500); }</script>");
        QFETCH(bool, isWindow);
        QFETCH(bool, isBack);
        QFETCH(bool, isPrinted);
        const QColor ground = dark.color(QPalette::Window);
        QByteArray inView;
        for (const bool isSeen : { true, false })
        {
            Shown view(makeView());
            const QWebEnginePage& page = *view->widget()->findChild<QWebEngineView*>()->page();
            view->load(m_site->url(u"/bare"_s));
            QTRY_COMPARE_WITH_TIMEOUT(printBoxes().size(), 1, LoadMs);
            QTRY_COMPARE(page.backgroundColor(), QColor(Qt::white)); // It has drawn.
            QWidget* const hidden = isSeen ? nullptr : isWindow ? &view.window : view->widget();
            if (hidden)
            {
                hidden->hide();
                QTest::qWait(300);
                QCOMPARE(page.backgroundColor(), isWindow ? ground : QColor(Qt::white));
                if (isBack)
                {
                    hidden->resize(hidden->size() + QSize(20, 0)); // So the picture that Qt has kept of the page is no good any more.
                    hidden->show();
                    QCOMPARE(page.backgroundColor(), ground);
                }
            }
            const QString target = m_folder->filePath(u"%1, %2.pdf"_s.arg(QLatin1StringView(QTest::currentDataTag()), isSeen ? u"seen"_s : u"unseen"_s));
            if (isSeen || isPrinted)
            {
                printTo(target);
                QTRY_VERIFY_WITH_TIMEOUT(sheet(target).contains(" Tf"), LoadMs); // Text.
                if (isSeen) { inView = sheet(target); }
                else { QVERIFY(sheet(target) == inView); }
            }
            else { printBoxes().first()->reject(); }
            QTRY_VERIFY(printBoxes().isEmpty());
            // And what the window shows is as before.
            if (hidden && isWindow && !isBack) { QTRY_COMPARE(page.backgroundColor(), ground); QTest::qWait(300); QCOMPARE(page.backgroundColor(), ground); }
            if (hidden) { hidden->show(); }
            QTRY_COMPARE(page.backgroundColor(), QColor(Qt::white));
        }
#endif
    }

    void aFramePrintsToAFile()
    {
#if __has_include(<QWebEngineView>)
        // Pages like to put what is to be printed in a frame of its own.
        m_site->page(u"/receipt"_s, "<title>receipt</title><p>One coffee</p>");
        m_site->page(u"/shop"_s, "<title>shop</title><iframe id=f src='/receipt'></iframe><script>onload = () => { f.contentWindow.print(); }</script>");
        const Shown view(makeView());
        view->load(m_site->url(u"/shop"_s));
        QTRY_COMPARE_WITH_TIMEOUT(printBoxes().size(), 1, LoadMs);
        const QString target = m_folder->filePath(u"receipt.pdf"_s);
        printTo(target);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(target).size() > 0, LoadMs);
        QTRY_VERIFY(printBoxes().isEmpty());
        QVERIFY(view.window.findChildren<Box*>().isEmpty());
#endif
    }

    void aPrintThatFailsSaysSo()
    {
#if __has_include(<QWebEngineView>)
        m_site->page(u"/ticket"_s, "<title>ticket</title>Seat 12<script>onload = () => { print(); }</script>");
        const Shown view(makeView());
        view->load(m_site->url(u"/ticket"_s));
        QTRY_COMPARE_WITH_TIMEOUT(printBoxes().size(), 1, LoadMs);
        QTemporaryDir folder;
        printTo(folder.filePath(u"ticket.pdf"_s), [&] { folder.remove(); });
        QTRY_COMPARE_WITH_TIMEOUT(view.window.findChildren<Box*>().size(), 1, LoadMs);
        Box* const told = view.window.findChild<Box*>();
        QTRY_VERIFY(told->isVisible());
        QCOMPARE(told->text(), u"This page could not be printed"_s);
        told->accept();
#endif
    }

    void aPressPaysForOnePrintBox()
    {
#if __has_include(<QWebEngineView>)
        m_site->page(u"/again"_s, "<title>again</title><script>onmousedown = () => { setInterval(print, 20); }</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/again"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        // One for the press, and what any page gets.
        int boxes = 0;
        while (QTest::qWaitFor([] { return !printBoxes().isEmpty(); }, 1500)) { ++boxes; printBoxes().first()->reject(); QVERIFY(boxes < 10); }
        QCOMPARE(boxes, 4);
#endif
    }

    /** Elsewhere print() returns when its box is gone, and pages go on to the next one right after it. */
    void aPageThatGoesOnIsPrintedFirst()
    {
#if __has_include(<QWebEngineView>)
        m_site->page(u"/receipt"_s, "<title>receipt</title>One coffee<script>onload = () => { print(); setTimeout(() => { location.href = '/second'; }, 200); }</script>");
        const Shown view(makeView());
        view->load(m_site->url(u"/receipt"_s));
        QTRY_COMPARE_WITH_TIMEOUT(printBoxes().size(), 1, LoadMs);
        QTest::qWait(500);
        QCOMPARE(printBoxes().size(), 1);
        QCOMPARE(view->title(), u"receipt"_s);
        const QString target = m_folder->filePath(u"coffee.pdf"_s);
        printTo(target);
        EXPECT_TITLE(view, u"second"_s);
        QVERIFY(QFileInfo(target).size() > 0);
        QCOMPARE(m_delegate.navigations.count(m_site->url(u"/second"_s)), 1);

        // A page that goes for another reason takes its box along: the next one is not what was asked about.
        view->load(m_site->url(u"/receipt"_s));
        QTRY_COMPARE_WITH_TIMEOUT(printBoxes().size(), 1, LoadMs);
        view->load(m_site->url(u"/hello"_s));
        EXPECT_TITLE(view, u"hello"_s);
        QTRY_VERIFY(printBoxes().isEmpty());
        QTest::qWait(300);
        QCOMPARE(view->title(), u"hello"_s);

        // The next one is there already, but the old page is still at work and only then wants to go on. That must not win.
        m_site->page(u"/busy"_s, "<title>busy</title>One tea<script>onload = () => { print(); setTimeout(() => {"
                                 "for (const end = Date.now() + 1500; Date.now() < end;) {} location.href = '/second'; }, 300); }</script>");
        view->load(m_site->url(u"/busy"_s));
        QTRY_COMPARE_WITH_TIMEOUT(printBoxes().size(), 1, LoadMs);
        QTest::qWait(500);
        view->load(m_site->url(u"/hello"_s));
        EXPECT_TITLE(view, u"hello"_s);
        QTRY_VERIFY(printBoxes().isEmpty());
        QTest::qWait(500);
        QCOMPARE(view->title(), u"hello"_s);
#endif
    }

    /** After a press the engine gives the next page up for a wish of the old one. That wish waits for the print, so neither would come. */
    void theNextPageIsNotLostToAPrint()
    {
#if __has_include(<QWebEngineView>)
        m_site->page(u"/ticket"_s, "<title>0</title>One ticket<script>onclick = () => { print(); setTimeout(() => { location.href = '/second'; }, 500); }</script>"
                                   + InputProbe);
        m_site->page(u"/next"_s, "<title>next</title>");
        m_site->delay(u"/next"_s, 1500);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/ticket"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        QTRY_COMPARE_WITH_TIMEOUT(printBoxes().size(), 1, LoadMs);
        view->load(m_site->url(u"/next"_s));
        QTRY_COMPARE(m_delegate.navigations.count(m_site->url(u"/second"_s)), 1);
        EXPECT_TITLE(view, u"next"_s);
        QTRY_VERIFY(printBoxes().isEmpty());
        QTest::qWait(300);
        QCOMPARE(view->title(), u"next"_s);
#endif
    }

    void aPageThatHangsOrCrashesDoesNotKeepItsPrint_data()
    {
        QTest::addColumn<bool>("crashes");
        QTest::newRow("hangs") << false;
        QTest::newRow("crashes") << true;
    }

    /** The page stays until its print is done, and with it its profile. That must not take minutes when nothing comes any more. */
    void aPageThatHangsOrCrashesDoesNotKeepItsPrint()
    {
#if __has_include(<QWebEngineView>)
        QFETCH(bool, crashes);
        m_site->page(u"/stuck"_s, "<title>stuck</title>Words<script>onload = () => { print(); setTimeout(() => { for (;;) {} }, 200); }</script>");
        const Shown other(makeView());
        LOAD(other, m_site->url(u"/hello"_s));
        std::optional<Shown> view(makeView());
        QSignalSpy gone(view->view.get(), &WebView::rendererGone);
        (*view)->load(m_site->url(u"/stuck"_s));
        QTRY_COMPARE_WITH_TIMEOUT(printBoxes().size(), 1, LoadMs);
        QTest::qWait(500);
        const QPointer<QObject> page = view->window.findChild<QWebEngineView*>()->page();
        const qint64 process = (*view)->processIds().value(0);
        QVERIFY(process > 0);
        const QString target = m_folder->filePath(u"stuck.pdf"_s);
        printTo(target);
        QTest::qWait(300);
        if (crashes)
        {
            QCOMPARE(::kill(pid_t(process), SIGKILL), 0);
            QTRY_COMPARE(gone.size(), 1);
        }
        QElapsedTimer closed;
        closed.start();
        view.reset();
        QVERIFY(page); // It still gets its time.
        QTRY_VERIFY_WITH_TIMEOUT(!page, 9000);
        QVERIFY(crashes ? closed.elapsed() < 2000 : closed.elapsed() > 3000);
        QTRY_VERIFY(!isRunning(process));
        // Who has closed the window hears of it all the same. Of a crash the app tells.
        QCOMPARE(other.window.findChildren<Box*>().size(), crashes ? 0 : 1);
        if (Box* const told = other.window.findChild<Box*>()) { QCOMPARE(told->text(), u"This page could not be printed"_s); told->accept(); }
#endif
    }

    // --- Input and view ----------------------------------------------------------------------------------------------

    void appSeesKeysFirst()
    {
        m_site->page(u"/keys"_s, "<title>0</title><script>onkeydown = (e) => { if (e.key !== 'Shift') { document.title += e.key; } }</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/keys"_s));
        QVERIFY(acceptsInput(*view.view));
        m_delegate.keys.clear();
        m_delegate.swallow = Qt::Key_B;
        QTest::keyClicks(inputOf(*view.view), u"abc"_s);
        EXPECT_TITLE(view, u"readyac"_s);
        QCOMPARE(m_delegate.keys, (QList<int> { Qt::Key_A, Qt::Key_B, Qt::Key_C }));
    }

    void pagesCopyOnlyAfterAPress()
    {
        // Four times a second each tries both ways, and one to read, which must never work. Out of sight that is once a second.
        for (const QByteArray name : { "a", "b" })
        {
            m_site->page(u'/' + QString::fromLatin1(name), "<title>0</title><textarea id=t>old way</textarea><script>const tell = (what) => fetch('/" + name + "-' + what);"
                "addEventListener('keydown', () => { navigator.clipboard.writeText('by key').then(() => tell('key-wrote'), () => tell('key-refused')); });"
                "addEventListener('mousedown', () => { document.title = 'pressed'; });"
                "setInterval(async () => { t.select(); document.execCommand('copy');"
                "try { await navigator.clipboard.writeText('new way'); tell('wrote'); } catch { tell('refused'); }"
                "try { await navigator.clipboard.readText(); tell('read'); } catch {} }, 250)</script>");
        }
        QStringList seen;
        QStringList never; // Any reading, and the writing of a page that nobody touched.
        m_site->onRequest = [&](const QString& path) { (path.endsWith(u"-read"_s) || path == u"/a-wrote"_s ? never : seen).append(path); };
        QClipboard& clipboard = *QGuiApplication::clipboard();
        const Shown a(makeView());
        LOAD(a, m_site->url(u"/a"_s));
        a.view->widget()->hide();
        const Shown b(makeView()); // One more of the same app: a press counts for the page it was in.
        LOAD(b, m_site->url(u"/b"_s));
        clipboard.setText(u"mine"_s);
        seen.clear();
        QTRY_VERIFY(seen.count(u"/a-refused"_s) >= 2 && seen.count(u"/b-refused"_s) >= 2);
        QCOMPARE(clipboard.text(), u"mine"_s);

        // The very press that turns it on counts, as when Enter is pressed on a "Copy" button.
        const auto keys = [&] { return seen.filter(u"/b-key-"_s); };
        QVERIFY(QTest::qWaitFor([&] { QTest::keyClick(inputOf(*b.view), Qt::Key_Return); QTest::qWait(100); return !keys().isEmpty(); }, LoadMs));
        QCOMPARE(keys().first(), u"/b-key-wrote"_s);
        QTRY_VERIFY(seen.contains(u"/b-wrote"_s));
        QTRY_COMPARE(clipboard.text(), u"new way"_s);

        // Five seconds later it is over.
        QTest::qWait(5500);
        clipboard.setText(u"mine again"_s);
        seen.clear();
        QTRY_VERIFY(seen.count(u"/b-refused"_s) >= 5);
        QVERIFY(!seen.contains(u"/b-wrote"_s));
        QCOMPARE(clipboard.text(), u"mine again"_s);

        QVERIFY(QTest::qWaitFor([&] { QTest::mousePress(inputOf(*b.view), Qt::LeftButton, {}, QPoint(300, 300)); QTest::qWait(50); return b->title() == u"pressed"_s; }, LoadMs));
        QTest::mouseRelease(inputOf(*b.view), Qt::LeftButton, {}, QPoint(300, 300));
        QTRY_VERIFY(seen.contains(u"/b-wrote"_s));
        QTRY_COMPARE(clipboard.text(), u"new way"_s);
        QCOMPARE(never, QStringList());
    }

    /** The five seconds are for the page that was pressed, for as long as somebody sees it. */
    void theRightToCopyStaysWithThePage()
    {
        // Told by a frame of another site: it has the page's right, but none of its own from a press beside it, as the page has.
        // The old way to copy asks for no focus either.
        const QByteArray tries = "<p id=t>taken</p><script>let n = 0; setInterval(() => { getSelection().selectAllChildren(t); document.execCommand('copy'); if (++n % 10 === 0 || document.hidden) { fetch('/tried'); } }, 20)</script>";
        m_site->page(u"/frame"_s, tries);
        const QByteArray frame = "<iframe style='height:50px' src='http://localhost:{port}/frame'></iframe>";
        m_site->answer(u"/file"_s, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=a.bin\r\n", "contents");
        m_site->page(u"/first"_s, "<title>first</title><a id=here href='#here'>x</a><a id=file href='/file'>x</a><a id=on href='/next'>x</a>" + frame + InputProbe);
        m_site->page(u"/next"_s, "<title>next</title>" + frame + tries);
        m_site->delay(u"/next"_s, 1000);
        int tried = 0;
        m_site->onRequest = [&](const QString& path) { tried += path == u"/tried"_s ? 1 : 0; };
        QClipboard& clipboard = *QGuiApplication::clipboard();
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/first"_s));
        QVERIFY(acceptsInput(*view.view));
        const auto press = [&] { QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(300, 300)); };
        const auto isTaken = [&]
        {
            QTest::qWait(300);
            clipboard.setText(u"mine"_s);
            tried = 0;
            if (!QTest::qWaitFor([&] { return tried >= 3; }, LoadMs)) { qWarning("The page does not try."); return true; }
            return clipboard.text() != u"mine"_s;
        };
        press();
        QVERIFY(isTaken());

        // Another app comes in front, with a click or with a key that the app keeps.
        press();
        view.view->widget()->hide();
        QVERIFY(!isTaken());
        view.view->widget()->show();
        view->focusPage();
        QVERIFY(!isTaken());
        m_delegate.swallow = Qt::Key_2;
        QTest::keyClick(inputOf(*view.view), Qt::Key_2, Qt::ControlModifier);
        QVERIFY(!isTaken());
#if __has_include(<QWebEngineView>)
        // A place in the same page is no other page.
        QWebEnginePage* const page = view.window.findChild<QWebEngineView*>()->page();
        page->runJavaScript(u"here.click()"_s);
        QTRY_COMPARE(view->url().fragment(), u"here"_s);
        press();
        QVERIFY(isTaken());

        // Nor is a file.
        page->runJavaScript(u"file.click()"_s);
        QTRY_COMPARE(m_delegate.downloads.size(), 1);
        QTest::qWait(300);
        press();
        QVERIFY(isTaken());

        // The next page has none, even when the user goes on typing while it is on its way.
        page->runJavaScript(u"on.click()"_s);
        QTRY_VERIFY(!m_site->request(u"/next"_s).isEmpty());
        for (int i = 0; i < 10; ++i) { QTest::keyClick(inputOf(*view.view), Qt::Key_X); QTest::qWait(20); }
        EXPECT_TITLE(view, u"next"_s);
        QVERIFY(!isTaken());
        press();
        QVERIFY(isTaken());
#endif
    }

    void ctrlFCanBeMeantForThePage()
    {
        struct Around : QObject
        {
            int keys = 0;
            bool eventFilter(QObject*, QEvent* event) override { keys += event->type() == QEvent::KeyPress ? 1 : 0; return false; }
        } around;
        m_site->page(u"/search"_s, "<title>0</title><script>onkeydown = (e) => { if (e.key !== 'Shift' && e.key !== 'Control') { document.title = [e.key, e.code, e.ctrlKey, e.isTrusted].join(); } }</script>" + InputProbe);
        Shown view(makeView());
        LOAD(view, m_site->url(u"/search"_s));
        QVERIFY(acceptsInput(*view.view));
        m_delegate.keys.clear();
        m_delegate.swallow = Qt::Key_F;
        QTest::keyClick(inputOf(*view.view), Qt::Key_F, Qt::ControlModifier);
        QTest::qWait(200);
        QCOMPARE(view->title(), u"ready"_s);
        QCOMPARE(m_delegate.keys.count(Qt::Key_F), 1);
        view.window.installEventFilter(&around);
        view->pressFind();
        QTRY_VERIFY(view->title() != u"ready"_s);
#if __has_include(<QWebEngineView>)
        QCOMPARE(view->title(), u"f,KeyF,true,true"_s);
#endif
        QCOMPARE(m_delegate.keys.count(Qt::Key_F), 1); // The app has had it already.
        QTest::qWait(200);
        QCOMPARE(around.keys, 0); // Nor does it hear of a key that the page has no use for.
    }

    void focusReachesThePage()
    {
        m_site->page(u"/focus"_s, "<title>0</title><input><script>setInterval(() => { document.title = document.hasFocus(); }, 50)</script>");
        const Shown view(makeView());
        QLineEdit elsewhere;
        view.window.layout()->addWidget(&elsewhere);
        LOAD(view, m_site->url(u"/focus"_s));
        if (!QTest::qWaitForWindowActive(view->widget(), 1000)) { QSKIP("This display gives no window the focus."); }
        // Apps show no notification for a chat that has the focus, so the page has to know.
        view->focusPage();
        EXPECT_TITLE(view, u"true"_s);
        elsewhere.setFocus();
        EXPECT_TITLE(view, u"false"_s);
        // Loading something must not take the keyboard away from where the user is typing.
        LOAD(view, m_site->url(u"/focus"_s));
        QTest::qWait(200);
        QVERIFY(elsewhere.hasFocus());
        view->focusPage();
        EXPECT_TITLE(view, u"true"_s);
    }

    void rightClickMenu()
    {
        m_site->page(u"/menu"_s, "<title>0</title><body style='margin:0'><a href='/second' style='display:block;height:150px'>x</a>"
                                 "<input id=t style='display:block;height:50px;width:300px' value='text'>" + InputProbe);
        auto view = std::make_unique<Shown>(makeView());
        LOAD(*view, m_site->url(u"/menu"_s));
        QVERIFY(acceptsInput(*view->view));
        const auto open = [&](const QPoint& at) { QTest::mouseClick(inputOf(*view->view), Qt::RightButton, {}, at); };
        const auto menu = [] { return qobject_cast<QMenu*>(QApplication::activePopupWidget()); };
        const auto labels = [&]
        {
            QStringList found;
            for (const QAction* action : menu()->actions()) { if (!action->isSeparator()) { found.append(action->text()); } }
            return found;
        };

        open(QPoint(20, 20));
        QTRY_VERIFY(menu());
        QCOMPARE(labels(), (QStringList { u"Open link in browser"_s, u"Copy link address"_s, u"Inspect"_s }));
        menu()->actions().constFirst()->trigger();
        QCOMPARE(m_delegate.external, QList<QUrl> { m_site->url(u"/second"_s) });
        menu()->close();

        open(QPoint(20, 170));
        QTRY_VERIFY(menu());
        QVERIFY(labels().startsWith(u"Undo"_s) && labels().contains(u"Paste as plain text"_s));
        menu()->close();

        open(QPoint(20, 400));
        QTRY_VERIFY(menu());
        QCOMPARE(labels(), (QStringList { u"Back"_s, u"Forward"_s, u"Reload"_s, u"Open page in browser"_s, u"Inspect"_s }));
        view.reset(); // The page goes while its menu is open.
        QTRY_VERIFY(!menu());
    }

    void aBusyPageOpensOneMenu()
    {
        m_site->page(u"/busy"_s, "<title>0</title><body>x<script>addEventListener('mousedown', () => { const since = Date.now(); while (Date.now() - since < 300) {} });"
                                 "let menus = 0; addEventListener('contextmenu', () => { document.title = 'menu ' + ++menus; })</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/busy"_s));
        QVERIFY(acceptsInput(*view.view));
        const auto menus = [&]
        {
            QList<QMenu*> found = view.view->widget()->findChildren<QMenu*>();
            found.removeIf([](const QMenu* one) { return !one->isVisible(); });
            return found;
        };
        for (int i = 0; i < 2; ++i) { QTest::mouseClick(inputOf(*view.view), Qt::RightButton, {}, QPoint(200, 200)); }
        EXPECT_TITLE(view, u"menu 2"_s);                    // It has answered both.
        QTRY_COMPARE(menus().size(), 1);
        QTest::qWait(300);
        QCOMPARE(menus().size(), 1);
        QCOMPARE(QApplication::activePopupWidget(), menus().constFirst());
        menus().constFirst()->close();
        QVERIFY(!QApplication::activePopupWidget());

        // The user did not wait and has opened another one meanwhile, the menu of an app say.
        QMenu other;
        other.addAction(u"Other"_s);
        QTest::mouseClick(inputOf(*view.view), Qt::RightButton, {}, QPoint(200, 200));
        other.popup(QPoint(10, 10));
        EXPECT_TITLE(view, u"menu 3"_s);
        QTest::qWait(300);
        QVERIFY(other.isVisible());
        QCOMPARE(menus().size(), 0);
    }

    void zoomStaysAcrossSites()
    {
        Service zoomed = service(u"zoomed"_s);
        zoomed.zoom = 1.5;
        // Asked again and again: a zoom that comes before the page is first laid out makes no "resize".
        m_site->page(u"/zoom"_s, "<script>setInterval(() => { document.title = devicePixelRatio; }, 20)</script>");
        const Shown view(makeView(zoomed));
        QSignalSpy changes(view.view.get(), &WebView::zoomChanged);
        LOAD(view, m_site->url(u"/zoom"_s));
        EXPECT_TITLE(view, u"1.5"_s);
        LOAD(view, m_site->url(u"/zoom"_s, u"localhost"_s));
        EXPECT_TITLE(view, u"1.5"_s);
        QCOMPARE(changes.size(), 0); // Only the user's own zooming is told.

        QWidget* target = inputOf(*view.view);
        const QPointF at(100, 100);
        QWheelEvent wheel(at, target->mapToGlobal(at), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(target, &wheel);
        QTRY_COMPARE(changes.size(), 1);
        QVERIFY(changes.constFirst().constFirst().toDouble() > 1.5);
    }

    void aPageHasTheShellsGroundUntilItHasDrawn()
    {
#if __has_include(<QWebEngineView>)
        const QColor shell(20, 60, 40);
        const auto before = qScopeGuard([palette = QApplication::palette()] { QApplication::setPalette(palette); });
        QPalette palette = QApplication::palette();
        palette.setColor(QPalette::Window, shell);
        QApplication::setPalette(palette);
        m_site->page(u"/words"_s, "<title>words</title>words on no ground of their own");
        Shown front(makeView());
        const Shown behind(makeView());
        behind.view->widget()->hide();
        const auto ground = [](const Shown& view) { return view.view->widget()->findChild<QWebEngineView*>()->page()->backgroundColor(); };
        for (const Shown* view : { &std::as_const(front), &behind })
        {
            QCOMPARE(ground(*view), shell);
            LOAD((*view), m_site->url(u"/words"_s));
        }
        // The engine begins with a black picture. Until the page has drawn, the shell's colour lies over it too, and lets clicks through.
        const auto covered = [&](const Shown& view)
        {
            const QWidget* top = nullptr;
            for (const QObject* child : view.view->widget()->children())
            {
                if (const auto* widget = qobject_cast<const QWidget*>(child); widget && !widget->isHidden()) { top = widget; }
            }
            return top && !qobject_cast<const QWebEngineView*>(top) && top->geometry() == view.view->widget()->rect() && top->autoFillBackground()
                && top->palette().color(top->backgroundRole()) == shell && top->testAttribute(Qt::WA_TransparentForMouseEvents);
        };
        QVERIFY(covered(behind));
        QTRY_COMPARE(ground(front), QColor(Qt::white));
        QVERIFY(!covered(front));
        // One that has loaded but was never on screen has drawn nothing yet.
        QTest::qWait(300);
        QCOMPARE(ground(behind), shell);
        behind.view->widget()->show();
        QTRY_COMPARE(ground(behind), QColor(Qt::white));

        // Behind another app the engine keeps the page's picture. When the window goes it does not.
        behind.view->widget()->hide();
        QTest::qWait(100);
        QCOMPARE(ground(behind), QColor(Qt::white));
        front.window.hide();
        QTRY_COMPARE(ground(front), shell);
        front.window.resize(500, 400);
        front.window.show();
        QVERIFY(covered(front));
        QTRY_COMPARE(ground(front), QColor(Qt::white));
        QVERIFY(!covered(front));
#else
        QSKIP("Only Qt WebEngine tells which colour lies below a page.");
#endif
    }

    void openPagesFollowLightAndDark()
    {
        // The app sets the scheme on Qt. A page that is already open, shown or in the background, has to hear of it too.
        QStyleHints* hints = QGuiApplication::styleHints();
        hints->setColorScheme(Qt::ColorScheme::Dark);
        const auto undo = qScopeGuard([hints] { hints->unsetColorScheme(); });
        if (!QTest::qWaitFor([hints] { return hints->colorScheme() == Qt::ColorScheme::Dark; }, 1000)) { QSKIP("Qt can't change the scheme on this desktop."); }
        m_site->page(u"/scheme"_s, "<script>const dark = matchMedia('(prefers-color-scheme: dark)'); let turns = 0;"
                                   "const say = () => { document.title = (dark.matches ? 'dark ' : 'light ') + turns++; };"
                                   "dark.onchange = say; say();</script>");
        const Shown front(makeView());
        const Shown behind(makeView());
        LOAD(front, m_site->url(u"/scheme"_s));
        LOAD(behind, m_site->url(u"/scheme"_s));
        EXPECT_TITLE(front, u"dark 0"_s);
        EXPECT_TITLE(behind, u"dark 0"_s);
        behind.view->widget()->hide();
        hints->setColorScheme(Qt::ColorScheme::Light);
        EXPECT_TITLE(front, u"light 1"_s);
        QTest::qWait(100);
        behind.view->widget()->show(); // A page tells its scripts about it when it draws the next time.
        EXPECT_TITLE(behind, u"light 1"_s);
        hints->setColorScheme(Qt::ColorScheme::Dark);
        EXPECT_TITLE(front, u"dark 2"_s);
        EXPECT_TITLE(behind, u"dark 2"_s);
    }

    void findCounts()
    {
        m_site->page(u"/text"_s, "<title>text</title>word word word");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/text"_s));
        QSignalSpy results(view.view.get(), &WebView::findResult);
        view->find(u"word"_s, true);
        QTRY_VERIFY(!results.isEmpty() && results.constLast().at(1).toInt() == 3);
        QCOMPARE(results.constLast().at(0).toInt(), 1);
    }

    void backgroundPageKeepsRunning()
    {
        m_site->page(u"/tick"_s, "<title>0</title><script>setInterval(() => { document.title = document.visibilityState + Date.now(); }, 200)</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/tick"_s));
        view->setPace(Pace::Hidden);
        QTRY_VERIFY(view->title().startsWith(u"hidden"_s));
        const QString before = view->title();
        QTRY_VERIFY_WITH_TIMEOUT(view->title() != before, 5000);
        view->setPace(Pace::Full);
        QTRY_VERIFY(view->title().startsWith(u"visible"_s));
    }

#ifdef Q_OS_LINUX
    /** The engine looks for the last picture of a hidden page 60 times a second until somebody has taken it. */
    void hiddenPageLeavesNothingTicking()
    {
        m_site->page(u"/draws"_s, "<title>draws</title><style>@keyframes r{to{transform:rotate(1turn)}}div{width:50px;height:50px;background:red;"
                                  "animation:r 1s linear infinite}</style><div></div>");
        const auto wakeUps = []
        {
            constexpr QByteArrayView Name = "\nvoluntary_ctxt_switches:";
            qint64 sum = 0;
            for (const QString& thread : QDir(u"/proc/self/task"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            {
                QFile status(u"/proc/self/task/%1/status"_s.arg(thread));
                if (!status.open(QIODevice::ReadOnly)) { continue; }
                const QByteArray text = status.readAll();
                if (!text.startsWith("Name:\tVizCompositorTh")) { continue; }
                sum += text.mid(text.indexOf(Name) + Name.size(), 20).simplified().split(' ').first().toLongLong();
            }
            return sum;
        };
        const auto during = [&](int ms) { const qint64 before = wakeUps(); QTest::qWait(ms); return wakeUps() - before; };
        for (int round = 0; round < 6; ++round)
        {
            const Shown view(makeView());
            LOAD(view, m_site->url(u"/draws"_s));
            if (round == 4) { view->setPace(Pace::Slow); }
            if (round == 3)                                 // Another site is another process, with a canvas of its own.
            {
                QUrl other = m_site->url(u"/draws"_s);
                other.setHost(other.host() == u"localhost"_s ? u"127.0.0.1"_s : u"localhost"_s);
                LOAD(view, other);
            }
            QTest::qWait(700 + round * 37);
            const qint64 seen = during(1000);
            QVERIFY2(seen > 5, qPrintable(QString::number(seen))); // Or this looks at the wrong thread.
            if (round == 5) { view->setPace(Pace::Hidden); } // Its window is there, but can't be seen.
            else { view->widget()->hide(); }
            QTest::qWait(800);
            const qint64 hidden = during(1000);
            QVERIFY2(hidden < 15, qPrintable(QString::number(hidden)));
        }
    }

    /** As every app that is loaded behind the open one at the start. */
    void aPageThatNeverHadASizeIsLeftAlone()
    {
        QTest::failOnWarning(QRegularExpression(u"QPainter"_s));
        const auto view = makeView();
        view->setPace(Pace::Hidden);
        LOAD(view, m_site->url(u"/hello"_s));
        QTest::qWait(500);
        view->setPace(Pace::Hidden);
        QTest::qWait(200);
    }

    /** Animations and animation frames slow down. Timers, and so everything a page waits for, do not. */
    void slowedPageDrawsLessAndMissesNothing()
    {
        m_site->page(u"/draws"_s, "<title>0</title><style>@keyframes r{to{transform:rotate(1turn)}}div{width:50px;height:50px;background:red;"
                                  "animation:r 1s linear infinite}</style><div></div><script>let frames = 0, ticks = 0;"
                                  "const draw = () => { ++frames; requestAnimationFrame(draw); }; draw();"
                                  "setInterval(() => { document.title = `${frames} ${++ticks}`; }, 100)</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/draws"_s));
        const auto counts = [&] { const QStringList parts = view->title().split(u' '); return std::pair(parts.value(0).toInt(), parts.value(1).toInt()); };
        const auto during = [&](int ms) { const auto before = counts(); QTest::qWait(ms); const auto after = counts(); return std::pair(after.first - before.first, after.second - before.second); };
        const auto isSlow = [&]
        {
            const auto [frames, ticks] = during(3000);
            const QByteArray both = QByteArray::number(frames) + " frames, " + QByteArray::number(ticks) + " ticks";
            QVERIFY2(frames >= 6 && frames <= 20 && ticks >= 25, both); // Five a second.
        };
        QTRY_VERIFY(counts().second > 3);
        QSignalSpy held(view.view.get(), &WebView::pictureHeld);
        const int before = during(2000).first;
        QCOMPARE(held.size(), 0);
        view->setPace(Pace::Slow);
        QTest::qWait(1000);
        isSlow();
        QVERIFY(held.size() > 0 && held.size() < 40);
        view->setPace(Pace::Full);
        QTest::qWait(300);
        const int after = during(2000).first;
        QVERIFY2(after > 20 && 3 * after > before, qPrintable(u"%1, then %2"_s.arg(before).arg(after)));

        // The engine puts another canvas in for another site. The pace holds there too, without being told again.
        view->setPace(Pace::Slow);
        QUrl other = m_site->url(u"/draws"_s);
        other.setHost(other.host() == u"localhost"_s ? u"127.0.0.1"_s : u"localhost"_s);
        LOAD(view, other);
        QTRY_VERIFY(counts().second > 8);
        isSlow();
    }

    /** Only pictures wait, not what a page has to say. */
    void alertsWaitForNoPicture()
    {
        m_site->page(u"/alerts"_s, "<title>0</title><style>@keyframes r{to{transform:rotate(1turn)}}div{width:50px;height:50px;background:red;"
                                   "animation:r 1s linear infinite}</style><div></div><script>"
                                   "setInterval(() => { new Notification(Date.now(), { body: 'now' }); }, 1000)</script>");
        m_delegate.notificationsCount = true;
        m_delegate.onPermission = [](WebView&, Permission, const std::function<void(bool)>& answer) { answer(true); };
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/alerts"_s));
        for (const Pace pace : { Pace::Slow, Pace::Hidden })
        {
            view->setPace(pace);
            QTest::qWait(500);
            for (int alert = 0; alert < 4; ++alert)
            {
                const size_t before = m_delegate.notifications.size();
                QVERIFY(QTest::qWaitFor([&] { return m_delegate.notifications.size() > before; }, 5000));
                const qint64 late = QDateTime::currentMSecsSinceEpoch() - m_delegate.notifications.back().title.toLongLong();
                QVERIFY2(late < 500, qPrintable(QString::number(late)));
            }
        }
    }

    /** From a slowed page as from any other, and before the page gets it. */
    void whoUsesAPageIsNoticed()
    {
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/hello"_s));
        view->setPace(Pace::Slow);
        QWidget* const input = inputOf(*view.view);
        const QPointF middle(100, 100);
        const auto noticed = [&](const std::function<void()>& action)
        {
            QTest::qWait(300);                              // They are not all told of.
            QSignalSpy used(view.view.get(), &WebView::used);
            action();
            return used.size();
        };
        const auto move = [&](const QPointF& to)
        {
            QMouseEvent moved(QEvent::MouseMove, to, input->mapToGlobal(to), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(input, &moved);
        };
        QCOMPARE(noticed([&] { move(middle); }), 1);
        QCOMPARE(noticed([&] { QTest::keyClick(input, Qt::Key_A); }), 1);
        QCOMPARE(noticed([&] { QTest::mouseClick(input, Qt::LeftButton, {}, middle.toPoint()); }), 1);
        QCOMPARE(noticed([&]
        {
            QWheelEvent wheel(middle, input->mapToGlobal(middle), {}, { 0, 120 }, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(input, &wheel);
        }), 1);
        QCOMPARE(noticed([&]
        {
            QInputMethodEvent composing(u"a"_s, {});
            QCoreApplication::sendEvent(input, &composing);
        }), 1);
        QCOMPARE(noticed([&] { for (int step = 0; step < 50; ++step) { move(middle + QPointF(step, 0)); } }), 1);
        QCOMPARE(noticed([] { QTest::qWait(500); }), 0);
    }

    void comesBackWithItsPicture_data()
    {
        QTest::addColumn<int>("way");
        QTest::newRow("from another desktop") << 0;
        QTest::newRow("from behind another app") << 1;
        QTest::newRow("in a window that opens again") << 2;
        QTest::newRow("in a window that was minimised") << 3;
    }

    /** Somebody looks at the page again. Not even for one picture may there be anything but the page. */
    void comesBackWithItsPicture()
    {
        QFETCH(const int, way);
        m_site->page(u"/red"_s, "<title>red</title><style>@keyframes r{to{transform:rotate(1turn)}}div{width:50px;height:50px;background:#0f0;"
                                "animation:r 1s linear infinite}</style><body style='background:#f00'><div></div>");
        m_site->page(u"/still"_s, "<title>still</title><body style='background:#f00'>");
        for (const bool moves : { true, false })
        {
            Shown view(makeView());
            QWidget mark(&view.window);                     // Tells whether the window is on the screen.
            mark.setStyleSheet(u"background:#00f"_s);
            mark.setGeometry(0, 0, 40, 40);
            mark.show();
            mark.raise();
            LOAD(view, m_site->url(moves ? u"/red"_s : u"/still"_s));
            const auto look = [&](QPoint at)
            {
                const QPoint place = view.window.mapToGlobal(at);
                return QColor(view.window.screen()->grabWindow(0, place.x(), place.y(), 1, 1).toImage().pixel(0, 0));
            };
            if (!QTest::qWaitFor([&] { return look({ 20, 20 }) == QColor(0, 0, 255) && look({ 400, 300 }) == QColor(255, 0, 0); }, 5000)) { QSKIP("needs a screen that can be read"); }

            struct Watch : QObject
            {
                bool eventFilter(QObject* watched, QEvent* event) override
                {
                    const auto* const window = qobject_cast<QWindow*>(watched);
                    if (window && event->type() == QEvent::Expose && window->isExposed()) { view->setPace(Pace::Full); } // As PaceKeeper does.
                    isPainted |= event->type() == QEvent::UpdateRequest;
                    return false;
                }
                WebView* view = nullptr;
                bool isPainted = false;
            } watch;
            watch.view = view.view.get();
            QWidget& page = *view.view->widget();
            const auto back = qScopeGuard([way] { if (way == 0) { screens::goToDesktop(0); } });
            switch (way)
            {
            case 0:
                if (!screens::goToDesktop(1)) { QSKIP("needs a window manager"); }
                if (!QTest::qWaitFor([&] { return !view.window.windowHandle()->isExposed(); }, 2000)) { QSKIP("needs a window manager with several desktops"); }
                break;
            case 1: page.hide(); break;
            case 2: view.window.hide(); break;
            default: view.window.showMinimized(); break;
            }
            QTest::qWait(100);
            view->setPace(Pace::Hidden);
            QTest::qWait(1500);
            switch (way)
            {
            case 0:
                view.window.windowHandle()->installEventFilter(&watch);
                screens::goToDesktop(0);
                break;
            case 1:
                view->setPace(Pace::Full);
                page.show();
                break;
            case 2: view.window.show(); break;
            default: view.window.showNormal(); break;
            }
            if (way > 1) { view->setPace(Pace::Full); }
            view.window.installEventFilter(&watch);
            QElapsedTimer clock;
            clock.start();
            int seen = 0;
            QStringList wrong;
            while (clock.elapsed() < 1000)
            {
                QCoreApplication::processEvents();
                const QColor corner = look({ 20, 20 });
                const QColor place = look({ 400, 300 });
                if (corner != QColor(0, 0, 255) || (way == 1 && !watch.isPainted)) { continue; }
                ++seen;
                if (place != QColor(255, 0, 0)) { wrong.append(u"%1 ms %2"_s.arg(clock.elapsed()).arg(place.name())); }
            }
            QVERIFY2(seen > 10, qPrintable(QString::number(seen)));
            QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join(u", "_s)));
        }
    }

    /** Without a graphics card a page as large as the screen takes tens of MB for each of its pictures. */
    void aHiddenPageHasNoPictureInItsWidget()
    {
        if (QQuickWindow::sceneGraphBackend() != u"software"_s) { QSKIP("only without a graphics card"); }
        m_site->page(u"/red"_s, "<title>red</title><body style='background:#f00'>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/red"_s));
        const auto hasPicture = [&]
        {
            auto* const canvas = view->widget()->findChild<QQuickWidget*>();
            QImage image(canvas->size(), QImage::Format_RGB32);
            image.fill(Qt::blue);
            canvas->render(&image, {}, {}, QWidget::RenderFlags());
            return image.pixelColor(300, 200) == QColor(255, 0, 0);
        };
        QTRY_VERIFY(hasPicture());
        for (int round = 0; round < 3; ++round)
        {
            view->widget()->hide();
            QTRY_VERIFY(!hasPicture());
            QTest::qWait(300);
            QVERIFY(!hasPicture());
            view->widget()->show();
            QVERIFY(hasPicture());                          // At once, not only when the event loop runs again.
        }
        // One that counted as visible before its window came.
        view->widget()->hide();
        view->widget()->findChild<QWebEngineView*>()->page()->setVisible(true);
        QTRY_VERIFY(!hasPicture());
        view->widget()->show();
        QTRY_VERIFY(hasPicture());
    }

    /** Neither while it is hidden nor when it comes back, and not even when it loads itself anew in between. */
    void aPageDoesNotLearnWhatBecomesOfItsPictures()
    {
        const QByteArray note = "<script>const sizes = new Set(), note = () => sizes.add(`${innerWidth}x${innerHeight}@${devicePixelRatio}`); note(); onresize = note;</script>";
        m_site->page(u"/list"_s, "<title>0</title>" + note + "<body style='margin:0'><textarea id='text' style='position:fixed'></textarea><div style='height:9000px'></div><script>"
                                 "let resized = 0; addEventListener('resize', () => ++resized); scrollTo(0, 4000); text.focus();"
                                 "text.addEventListener('input', () => setInterval(() => { note();"
                                 "document.title = `${[...sizes]} ${resized} ${scrollY} ${text.value} ${document.activeElement.id}`; }, 50), { once: true })</script>" + InputProbe);
        m_site->page(u"/again"_s, "<title>0</title>" + note + "<script>const again = sessionStorage.again; sessionStorage.again = 1;"
                                  "setTimeout(() => { if (again) { note(); document.title = `twice ${[...sizes]}`; } else { location.reload(); } }, 1500)</script>");
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/list"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::keyClicks(inputOf(*view.view), u"typed"_s);
        const QString size = u"%1x%2@%3"_s.arg(view->widget()->width()).arg(view->widget()->height()).arg(view->widget()->devicePixelRatio());
        const QString before = size + u" 0 4000 typed text"_s;
        EXPECT_TITLE(view, before);
        for (const int hidden : { 100, 1500, 300 })
        {
            view->widget()->hide();
            QTest::qWait(hidden);
            QCOMPARE(view->title(), before);
            view->widget()->show();
            view->focusPage();
            QTest::qWait(300);
            QCOMPARE(view->title(), before);
        }
        QTest::keyClicks(inputOf(*view.view), u"more"_s);
        EXPECT_TITLE(view, size + u" 0 4000 typedmore text"_s);

        LOAD(view, m_site->url(u"/again"_s));
        view->widget()->hide();
        EXPECT_TITLE(view, u"twice "_s + size);
    }

    /** Most of them write in black. In a dark window the shell's colour below them would make that hard to read, for as long as the page is busy. */
    void aPageWithoutAGroundOfItsOwnComesBackWhite()
    {
        const auto before = qScopeGuard([palette = QApplication::palette()] { QApplication::setPalette(palette); });
        QPalette dark = QApplication::palette();
        dark.setColor(QPalette::Window, QColor(10, 20, 30));
        QApplication::setPalette(dark);
        m_site->page(u"/red"_s, "<title>red</title><body style='background:#f00'>");
        m_site->page(u"/bare"_s, "<title>bare</title>words<script>document.addEventListener('visibilitychange', () => { if (!document.hidden) {"
                                 "setTimeout(() => { for (const end = performance.now() + 200; performance.now() < end;) {} }, 8); } })</script>");
        QWidget window;
        window.resize(640, 480);
        window.show();
        const std::unique_ptr<WebView> bare = makeView(), red = makeView();
        const auto apart = qScopeGuard([&] { for (WebView* view : { bare.get(), red.get() }) { view->widget()->setParent(nullptr); } });
        const auto show = [&](WebView& one, WebView& other)
        {
            other.widget()->hide();
            one.widget()->setGeometry(window.rect());
            one.widget()->show();
        };
        const auto look = [&window]
        {
            const QPoint place = window.mapToGlobal(QPoint(400, 300));
            return QColor(window.screen()->grabWindow(0, place.x(), place.y(), 1, 1).toImage().pixel(0, 0));
        };
        for (WebView* view : { bare.get(), red.get() }) { view->widget()->setParent(&window); }
        show(*bare, *red);
        LOAD(bare, m_site->url(u"/bare"_s));
        if (!QTest::qWaitFor([&] { return look() == QColor(Qt::white); }, 5000)) { QSKIP("needs a screen that can be read"); }
        show(*red, *bare);
        LOAD(red, m_site->url(u"/red"_s));
        QTRY_COMPARE(look(), QColor(255, 0, 0));
        for (int round = 0; round < 6; ++round)
        {
            show(*bare, *red);
            QStringList seen;
            for (const QDeadlineTimer end(500); !end.hasExpired();)
            {
                QCoreApplication::processEvents();
                if (const QString color = look().name(); !seen.contains(color)) { seen.append(color); }
            }
            seen.removeAll(u"#ff0000"_s);
            QVERIFY2(seen == QStringList(u"#ffffff"_s), qPrintable(u"%1: %2"_s.arg(round).arg(seen.join(u", "_s))));
            show(*red, *bare);
            QTRY_COMPARE(look(), QColor(255, 0, 0));
            QTest::qWait(300);
        }
    }
#endif

    void aFilmIsToldOf_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<bool>("watched");
        // A canvas is a film without a file.
        const QByteArray play = "<script>const canvas = document.createElement('canvas'); const pen = canvas.getContext('2d');"
                                "setInterval(() => { pen.fillStyle = `hsl(${Date.now() % 360} 90% 50%)`; pen.fillRect(0, 0, 300, 150); }, 50);"
                                "const play = async (video) => { video.srcObject = canvas.captureStream(); await video.play(); document.title = 'plays'; };";
        QTest::newRow("none") << QByteArray("<script>document.title = 'plays'</script>") << false;
        QTest::newRow("paused") << QByteArray("<video></video><script>document.title = 'plays'</script>") << false;
        QTest::newRow("muted") << "<video muted></video>" + play + "play(document.querySelector('video'))</script>" << true;
        QTest::newRow("muted, for ever") << "<video muted loop></video>" + play + "play(document.querySelector('video'))</script>" << false;
        QTest::newRow("in a shadow tree") << "<p></p>" + play + "const root = document.querySelector('p').attachShadow({ mode: 'open' });"
                                             "root.innerHTML = '<div><video muted></video></div>'; play(root.querySelector('video'))</script>" << true;
        QTest::newRow("in a closed shadow tree") << "<p></p>" + play + "const root = document.querySelector('p').attachShadow({ mode: 'closed' });"
                                                    "root.innerHTML = '<div><video muted></video></div>'; play(root.querySelector('video'))</script>" << true;
        const QByteArray outside = play + "const video = document.createElement('video'); video.muted = true;";
        QTest::newRow("painted by the page") << outside + "play(video)</script>" << true;
        QTest::newRow("painted, for ever") << outside + "video.loop = true; play(video)</script>" << false;
        QTest::newRow("painted, over") << outside + "play(video).then(() => video.pause())</script>" << false;
    }

    void aFilmIsToldOf()
    {
        QFETCH(const QByteArray, body);
        QFETCH(const bool, watched);
        m_site->page(u"/film"_s, "<title>0</title>" + body);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/film"_s));
        EXPECT_TITLE(view, u"plays"_s);
        const GuestState state = guestState(*view.view);
        QVERIFY(state.answered);
        QCOMPARE(state.watching, watched);

        // In a frame of another site as well.
        QByteArray host = m_site->url({}).host() == u"localhost"_s ? "127.0.0.1" : "localhost";
        m_site->page(u"/frame"_s, "<title>frame</title><iframe src='http://" + host + ":{port}/film'></iframe>");
        LOAD(view, m_site->url(u"/frame"_s));
        if (watched) { QTRY_VERIFY(guestState(*view.view).watching); }
        else { QTest::qWait(500); QVERIFY(!guestState(*view.view).watching); }
    }

    void fullScreenIsAnnouncedAndLeft()
    {
        m_site->page(u"/full"_s, "<title>0</title><body style='height:90vh'><script>onclick = () => document.documentElement.requestFullscreen();"
                                 "document.onfullscreenchange = () => { document.title = document.fullscreenElement ? 'full' : 'normal'; }</script>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/full"_s));
        QVERIFY(acceptsInput(*view.view));
        const auto fullWindow = [&]() -> QWidget*
        {
            for (QWidget* window : QApplication::topLevelWidgets()) { if (window != &view.window && window->isVisible() && window->isFullScreen()) { return window; } }
            return nullptr;
        };
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        EXPECT_TITLE(view, u"full"_s);
        QVERIFY(fullWindow());
        QVERIFY(fullWindow()->findChild<QLabel*>()->text().contains(u"Press Esc"_s));
        QTest::keyClick(inputOf(*view.view), Qt::Key_Escape);
        EXPECT_TITLE(view, u"normal"_s);
        QTRY_VERIFY(!fullWindow());
        QVERIFY(view.view->widget()->isVisible());
    }

    /** A click counts for some seconds. By then the user may be typing into another program. */
    void aPageCannotTakeTheScreenFromAnotherProgram()
    {
        m_site->page(u"/full"_s, "<title>0</title><body style='height:90vh'><script>let late = 500; onclick = () => { setTimeout(() => document.documentElement"
                                 ".requestFullscreen(), late); late = 0; };"
                                 "document.onfullscreenchange = () => { document.title = document.fullscreenElement ? 'full' : 'normal'; }</script>" + InputProbe);
        Shown view(makeView());
        LOAD(view, m_site->url(u"/full"_s));
        QVERIFY(acceptsInput(*view.view));
        const QSignalSpy filled(view.view.get(), &WebView::fullScreenChanged);
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        QTest::qWait(150);
        screens::keyboardElsewhere();
        if (QGuiApplication::focusWindow()) { QSKIP("This Qt cannot take the keyboard away."); }
        EXPECT_TITLE(view, u"normal"_s);                    // It hears that it may not.
        QVERIFY(filled.isEmpty() && !QGuiApplication::focusWindow());
        QVERIFY(view.view->widget()->isVisible());

        view.window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&view.window));
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        EXPECT_TITLE(view, u"full"_s);                      // Now the user wants it.
        QCOMPARE(filled.count(), 1);
    }

    void questionsEndFullScreen()
    {
        m_site->page(u"/full"_s, "<title>0</title><body style='height:90vh'><script>onclick = () => document.documentElement.requestFullscreen();"
                                 "document.onfullscreenchange = () => { document.title = document.fullscreenElement ? 'full' : 'normal'; }</script>" + InputProbe);
        Shown view(makeView());
        LOAD(view, m_site->url(u"/full"_s));
        QVERIFY(acceptsInput(*view.view));
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        EXPECT_TITLE(view, u"full"_s);
        // The page's own menu does not, nor does a pop-out.
        QTest::mouseClick(inputOf(*view.view), Qt::RightButton, {}, QPoint(200, 200));
        QMenu* menu = nullptr;
        QTRY_VERIFY((menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) != nullptr);
        QTest::qWait(300);
        menu->close();
        QWidget popOut;
        popOut.show();
        popOut.activateWindow();
        QTRY_VERIFY(popOut.isActiveWindow());
        QTest::qWait(300);
        QCOMPARE(view->title(), u"full"_s);

        // As the app asks: the box belongs to the app's window, and that gets the keyboard once it is answered.
        QMessageBox box(QMessageBox::Question, u"Allow?"_s, u"Allow?"_s, QMessageBox::Yes | QMessageBox::No, &view.window);
        box.open();
        box.activateWindow();
        EXPECT_TITLE(view, u"normal"_s);
        QVERIFY(box.isVisible());
        box.reject();
        QTRY_VERIFY(view->widget()->isVisible());
        for (const QWidget* window : QApplication::topLevelWidgets()) { QVERIFY(!window->isVisible() || !window->isFullScreen()); }
    }

    /** The film ends for it, and the page has never left its window. It hears of that only after the answer. */
    void theBoxOfAPageGoesWithItsWindowAndNotWithAFilm()
    {
        m_site->page(u"/full"_s, "<title>0</title><body style='height:90vh'><script>onclick = () => document.documentElement.requestFullscreen();"
                                 "document.onfullscreenchange = () => { if (!document.fullscreenElement) { return; }"
                                 "setTimeout(() => { document.title = confirm('one') + ' ' + confirm('two'); }, 100); }</script>" + InputProbe);
        QWidget whole;
        new QVBoxLayout(&whole);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/full"_s));
        QVERIFY(acceptsInput(*view.view));
        const QSignalSpy films(view.view.get(), &WebView::fullScreenChanged);
        qint64 stood = -1;
        const QWidget* second = nullptr;
        QElapsedTimer first;
        QTimer person;
        connect(&person, &QTimer::timeout, this, [&]
        {
            auto* const box = qobject_cast<Box*>(QApplication::activeModalWidget());
            if (box && box->detail() == "one"_L1 && !first.isValid()) { first.start(); }
            else if (box && box->detail() == "one"_L1 && stood < 0 && first.elapsed() > 300)
            {
                stood = first.elapsed();
                whole.layout()->addWidget(view->widget());
                whole.show();
            }
            else if (box && box->detail() == "one"_L1 && first.elapsed() > 3000) { box->accept(); }
            else if (box && box->detail() == "two"_L1) { second = box->parentWidget()->window(); box->accept(); }
        });
        person.start(20);
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(200, 200));
        EXPECT_TITLE(view, u"false true"_s);
        QCOMPARE(films.count(), 2);
        QVERIFY(stood > 300);
        QCOMPARE(second, &whole);
    }

    void theDesktopMayLeaveFullScreenButNotWhileItStarts()
    {
#if __has_include(<QWebEngineView>)
        QWidget window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const auto start = [&] { return std::make_unique<FullScreenWindow>(*new QWidget, window, u"https://example.com"_s); };
        std::unique_ptr<FullScreenWindow> film = start();
        std::optional<QSignalSpy> leave(std::in_place, film.get(), &FullScreenWindow::leaveRequested);
        film->setWindowState(Qt::WindowNoState);            // MATE's window manager says so of a window it has just met.
        film->setWindowState(Qt::WindowFullScreen);
        QTRY_VERIFY(film->isActiveWindow());
        QTest::qWait(700);
        QCOMPARE(leave->count(), 0);
        film->setWindowState(Qt::WindowNoState);
        QCOMPARE(leave->count(), 1);

        film = start();
        leave.emplace(film.get(), &FullScreenWindow::leaveRequested);
        film->setWindowState(Qt::WindowNoState);
        QCOMPARE(leave->count(), 0);
        QTRY_VERIFY(leave->count() > 0);
#else
        QSKIP("This engine shows full screen in the window it has.");
#endif
    }

    void fullScreenNamesTheFrame()
    {
        m_site->page(u"/video"_s, "<script>onclick = () => document.documentElement.requestFullscreen()</script>");
        m_site->page(u"/full"_s, "<title>0</title><body style='margin:0;height:90vh'><iframe allow=fullscreen src='http://localhost:{port}/video'"
                                 " style='border:0;width:300px;height:200px'></iframe>" + InputProbe);
        const Shown view(makeView());
        LOAD(view, m_site->url(u"/full"_s));
        QVERIFY(acceptsInput(*view.view));
        const auto notice = [&]() -> QString
        {
            for (const QWidget* window : QApplication::topLevelWidgets())
            {
                if (window == &view.window || !window->isVisible() || !window->isFullScreen()) { continue; }
                const auto* label = window->findChild<QLabel*>();
                return label && label->isVisible() ? label->text() : QString();
            }
            return {};
        };
        const QString frame = url(m_site->url(u"/"_s, u"localhost"_s));
        QTest::mouseClick(inputOf(*view.view), Qt::LeftButton, {}, QPoint(100, 100));
        QTRY_VERIFY2(notice().startsWith(frame + u' '), qPrintable(notice()));
        QTest::keyClick(inputOf(*view.view), Qt::Key_Escape);
        QTRY_VERIFY(notice().isEmpty());
    }

    void devToolsGoWithThePage()
    {
        const auto tools = []
        {
            const QWidgetList windows = QApplication::topLevelWidgets();
            return std::ranges::count_if(windows, [](const QWidget* window) { return window->windowTitle().startsWith(u"Developer tools"_s); });
        };
        {
            const Shown view(makeView());
            LOAD(view, m_site->url(u"/hello"_s));
            view->openDevTools();
            view->openDevTools();
            QCOMPARE(tools(), 1);
            const QWidgetList windows = QApplication::topLevelWidgets();
            const auto window = std::ranges::find_if(windows, [](const QWidget* each) { return each->windowTitle().startsWith(u"Developer tools"_s); });
            const auto inspects = [&]
            {
                const QList<QWidget*> parts = (*window)->findChildren<QWidget*>();
                return std::ranges::any_of(parts, [&](const QWidget* part) { return part->property("title").toString().contains(view->url().host()); });
            };
            QTRY_VERIFY_WITH_TIMEOUT(inspects(), LoadMs);
        }
        QCOMPARE(tools(), 0);
    }

    // --- Teardown ----------------------------------------------------------------------------------------------------

    void crashIsReportedAndTheViewCanGoAtOnce()
    {
#ifdef Q_OS_UNIX
        auto view = std::make_unique<Shown>(makeView());
        LOAD(*view, m_site->url(u"/hello"_s));
        QTRY_COMPARE((*view)->processIds().size(), 1);
        int crashes = 0;
        QString reason;
        connect(view->view.get(), &WebView::rendererGone, this, [&](const QString& why) { ++crashes; reason = why; view.reset(); });
        QCOMPARE(::kill(static_cast<pid_t>((*view)->processIds().constFirst()), SIGKILL), 0);
        QTRY_COMPARE_WITH_TIMEOUT(crashes, 1, LoadMs);
        QVERIFY(!reason.isEmpty());
        QVERIFY(!view);
#else
        QSKIP("Ends the page's process with a signal.");
#endif
    }

    void viewCanGoInsideAnyCallback_data()
    {
        QTest::addColumn<int>("when");
        QTest::newRow("title") << 0;
        QTest::newRow("loading") << 1;
        QTest::newRow("commit") << 2;
        QTest::newRow("new window") << 3;
        QTest::newRow("navigation") << 4;
        QTest::newRow("permission") << 5;
        QTest::newRow("download") << 6;
        QTest::newRow("key") << 7;
    }
    void viewCanGoInsideAnyCallback()
    {
        QFETCH(int, when);
        m_site->answer(u"/file"_s, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=a.bin\r\n", "contents");
        const QByteArray actions[] = { "", "", "", "window.open('/second')", "location.href = '/second'", "Notification.requestPermission()", "location.href = '/file'", "" };
        m_site->page(u"/end"_s, "<title>end</title><script>setTimeout(() => { " + actions[when] + "; }, 100)</script>");
        auto view = std::make_unique<Shown>(makeView(u"going"_s));
        WebView* page = view->view.get();
        const auto go = [&] { view.reset(); };
        switch (when)
        {
        case 0: connect(page, &WebView::titleChanged, this, [&](const QString& title) { if (title == u"end"_s) { go(); } }); break;
        case 1: connect(page, &WebView::loadingChanged, this, [&](bool loading) { if (!loading) { go(); } }); break;
        case 2: connect(page, &WebView::navigationCommitted, this, go); break;
        case 3: m_delegate.onNewWindow = [&](WebView&, const std::shared_ptr<NewWindowRequest>&) { go(); }; break;
        case 4: m_delegate.onNavigation = [&](WebView&, const QUrl&) { go(); return true; }; break;
        case 5:
            m_delegate.notificationsCount = true;
            m_delegate.onPermission = [&](WebView&, Permission, const std::function<void(bool)>& answer) { if (view) { go(); } answer(true); };
            break;
        case 6: m_delegate.onDownload = [&](WebView&, const QString& name) { go(); return m_folder->filePath(name); }; break;
        case 7:
        {
            class Leaving : public Delegate
            {
            public:
                std::function<void()> leave;
                bool keyPressed(WebView&, int, Qt::KeyboardModifiers, bool) override { leave(); return true; }
            } leaving;
            leaving.leave = go;
            view = std::make_unique<Shown>(makeView(service(u"going"_s), leaving));
            LOAD(*view, m_site->url(u"/end"_s));
            QTest::keyClick(inputOf(*view->view), Qt::Key_X);
            QVERIFY(!view);
            break;
        }
        default: break;
        }
        if (view) { view->view->load(m_site->url(u"/end"_s)); }
        QTRY_VERIFY_WITH_TIMEOUT(!view, LoadMs);
        QTest::qWait(200); // Anything that still calls back would do it now.
    }

    void openQuestionEndsBeforeItsPage_data()
    {
        QTest::addColumn<QByteArray>("call");
        QTest::addColumn<bool>("withEngine");
        QTest::newRow("screen") << QByteArray("getDisplayMedia({ video: true })") << false;
        QTest::newRow("screen, at the end of the app") << QByteArray("getDisplayMedia({ video: true })") << true;
        QTest::newRow("camera") << QByteArray("getUserMedia({ video: true })") << false;
        QTest::newRow("camera, at the end of the app") << QByteArray("getUserMedia({ video: true })") << true;
    }
    void openQuestionEndsBeforeItsPage()
    {
        QFETCH(QByteArray, call);
        QFETCH(bool, withEngine);
        if (call.contains("Display") && cannotShare()) { QSKIP("This engine cannot share a screen on Wayland."); }
        // Nobody clicks: a page can ask this by itself, and close itself too.
        m_site->page(u"/ask"_s, "<title>0</title><script>navigator.mediaDevices." + call + ".catch(() => {})</script>");
        std::function<void(bool)> kept;
        m_delegate.onPermission = [&](WebView&, Permission, std::function<void(bool)> answer) { kept = std::move(answer); };
        m_delegate.asker = u"Requested by somebody."_s;
        auto view = std::make_unique<Shown>(makeView(u"open-question"_s));
        LOAD(*view, m_site->url(u"/ask"_s));
        QPointer<Box> picker;                               // It holds the engine's own question.
        QTRY_VERIFY(kept || (picker = view->window.findChild<Box*>(u"screenPicker"_s)));
        QCOMPARE(bool(picker), call.contains("Display"));
        view.reset();
        QVERIFY(!picker);
        if (withEngine)
        {
            m_engine->releaseProfile(u"open-question"_s);
            QTRY_COMPARE(liveProfiles(), 0);
            m_engine.reset();
        }
        if (kept) { kept(true); } // The app may answer late,
        kept = nullptr; // and it lets go of the question only now. The engine crashes here when anything of it is still in there.
        QTest::qWait(100);
        if (withEngine) { QVERIFY(startEngine()); }
    }

    void pageCanGoJustAsItsDownloadStarts()
    {
        // The engine announces a download with a queued call that uses the page. Pages can go right before such a call arrives
        // by themselves: they open a window on a file and close it again. So this ends the view before the first queued call
        // that follows the file, in the next round before the second, and so on.
        class Interrupter : public QObject
        {
        public:
            std::function<void()> act;
            int left = 0;
            bool eventFilter(QObject* watched, QEvent* event) override
            {
                if (!act || event->type() != QEvent::MetaCall || left-- > 0) { return false; }
                const QPointer<QObject> receiver(watched);
                std::exchange(act, nullptr)();
                return !receiver; // A call to something that went as well.
            }
        } interrupter;
        m_site->answer(u"/file"_s, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=a.bin\r\n", "contents");
        m_delegate.onDownload = [&](WebView&, const QString& name) { return m_folder->filePath(name); };
        const Shown stays(makeView(u"download-gap"_s)); // The app hears of the download from this one.
        LOAD(stays, m_site->url(u"/hello"_s));
        qApp->installEventFilter(&interrupter);
        std::unique_ptr<Shown> view;
        bool asked = false;
        m_site->onRequest = [&](const QString& path) { if (path == u"/file"_s) { asked = true; interrupter.act = [&] { view.reset(); }; } };
        for (int round = 0; round < 24; ++round)
        {
            asked = false;
            view = std::make_unique<Shown>(makeView(u"download-gap"_s));
            interrupter.left = round % 8;
            view->view->load(m_site->url(u"/file"_s));
            // qWait() would not do: it destroys objects that wait for that ahead of the calls before them.
            for (int wait = 0; !asked && wait < 100; ++wait) { runLoop(20); } // On a busy computer.
            runLoop(150);
            interrupter.act = nullptr;
            view.reset();
        }
        QVERIFY(!m_delegate.downloads.isEmpty());
        QTRY_COMPARE(m_delegate.finished.size(), m_delegate.downloads.size());
    }

    void profileCanGoJustAsItsDownloadStarts()
    {
        m_used.insert(u"leaving"_s);
        for (int round = 0; round < 16; ++round)
        {
            const qint64 stayed = endDuringDownload(*m_site, m_engine, m_folder->path(), round % 8, false);
            QVERIFY2(stayed >= 50, qPrintable(QString::number(stayed)));
        }
    }

    void appCanEndJustAsADownloadStarts()
    {
        // In a program of its own, because the app takes its pages down after its event loop.
        QProcess app;
        app.setProcessChannelMode(QProcess::ForwardedChannels);
        startSelf(app, { EndSwitch });
        QTRY_COMPARE_WITH_TIMEOUT(app.state(), QProcess::NotRunning, 60000);
        QCOMPARE(app.exitStatus(), QProcess::NormalExit);
        QCOMPARE(app.exitCode(), 0);
    }

    void appThatEndsFinishesItsPrint()
    {
#if __has_include(<QWebEngineView>)
        QProcess app;
        app.setProcessChannelMode(QProcess::ForwardedChannels);
        startSelf(app, { EndPrintingSwitch });
        QTRY_COMPARE_WITH_TIMEOUT(app.state(), QProcess::NotRunning, 60000);
        QCOMPARE(app.exitStatus(), QProcess::NormalExit);
        QCOMPARE(app.exitCode(), 0);
#endif
    }

    void nothingOutlivesTheApp_data()
    {
#ifdef Q_OS_LINUX
        QTest::addColumn<int>("signal");
        QTest::newRow("killed") << SIGKILL;
        QTest::newRow("crashed") << SIGABRT;
#endif
    }

    /** Helpers of the engine that stayed would hold memory, and nobody could tell whose they are. */
    void nothingOutlivesTheApp()
    {
#ifdef Q_OS_LINUX
        QFETCH(int, signal);
        QProcess app;
        app.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        startSelf(app, { StaySwitch });
        QTRY_VERIFY_WITH_TIMEOUT(app.canReadLine() || app.state() == QProcess::NotRunning, 60000);
        QList<qint64> pids;
        for (const QByteArray& pid : app.readLine().trimmed().split(' ')) { pids.append(pid.toLongLong()); }
        const auto alive = [&pids] { return std::ranges::count_if(pids, isRunning); };
        QVERIFY(pids.size() >= 3);                          // Two sites and what starts them.
        QCOMPARE(alive(), pids.size());
        QCOMPARE(::kill(pid_t(app.processId()), signal), 0);
        QVERIFY(app.waitForFinished(LoadMs));
        QCOMPARE(app.exitStatus(), QProcess::CrashExit);
        QTRY_COMPARE_WITH_TIMEOUT(alive(), 0, LoadMs);
#else
        QSKIP("Only on Linux a test can end a program like this and count what stays.");
#endif
    }

    void memoryGoesBackAfterTheLastPage()
    {
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
        const Shown first(makeView()); // The engine itself takes some with its first page.
        LOAD(first, m_site->url(u"/hello"_s));
        // Many small blocks, freed again, below one that is still in use: the C library keeps all of that for later.
        constexpr int Blocks = 60000;
        constexpr int BlockSize = 1000;
        QList<void*> blocks;
        for (int i = 0; i < Blocks; ++i) { blocks.append(std::memset(std::malloc(BlockSize), 1, BlockSize)); }
        void* volatile keep = std::malloc(BlockSize);       // Volatile, or the compiler sees that nobody needs it.
        const auto last = qScopeGuard([&keep] { std::free(keep); });
        for (void* block : std::as_const(blocks)) { std::free(block); }
        const auto used = [] { return processLines(getpid(), "RssAnon:").value(1).toInt(); }; // In KB.
        const int before = used();
        { QVERIFY(makeView(u"small"_s)); }
        QTRY_VERIFY2_WITH_TIMEOUT(before - used() > Blocks / 2, qPrintable(u"%1 KB, was %2"_s.arg(used()).arg(before)), 6000);
#else
        QSKIP("Only for glibc's own allocator.");
#endif
    }

    /** See overwriteAllFreed(). In a program of its own, because it happens only once. */
    void overwritesFreedMemoryOnce_data()
    {
        QTest::addColumn<QString>("what");
        QTest::newRow("its first page has loaded") << u"loads"_s;
        QTest::newRow("another has, and the first never does") << u"another"_s;
        QTest::newRow("a page goes") << u"goes"_s;
    }

    void overwritesFreedMemoryOnce()
    {
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
        QFETCH(const QString, what);
        QProcess app;
        app.setProcessChannelMode(QProcess::ForwardedChannels);
        startSelf(app, { FreedSwitch, m_folder->filePath(u"freed"_s), what });
        QTRY_COMPARE_WITH_TIMEOUT(app.state(), QProcess::NotRunning, 60000);
        QCOMPARE(app.exitStatus(), QProcess::NormalExit);
        QCOMPARE(app.exitCode(), 0);
#else
        QSKIP("Only for glibc's own allocator.");
#endif
    }

    void pageCanGoJustAsItsScreenQuestionArrives()
    {
        if (cannotShare()) { QSKIP("This engine cannot share a screen on Wayland."); }
        // This one is a queued call to the page itself, about a site that is gone when the view has ended just before.
        class Interrupter : public QObject
        {
        public:
            std::function<void()> act;
            int hits = 0;
            bool eventFilter(QObject* watched, QEvent* event) override
            {
                if (!act || event->type() != QEvent::MetaCall || !watched->inherits("QWebEnginePage")) { return false; }
                const QPointer<QObject> page(watched);
                ++hits;
                std::exchange(act, nullptr)();
                return !page;
            }
        } interrupter;
        m_site->page(u"/ask"_s, "<title>0</title><script>onload = async () => { await fetch('/asks'); navigator.mediaDevices.getDisplayMedia().catch(() => {}); }</script>");
        qApp->installEventFilter(&interrupter);
        for (int round = 0; round < 3; ++round)
        {
            auto view = std::make_unique<Shown>(makeView(u"question-gap"_s));
            m_site->onRequest = [&](const QString& path) { if (path == u"/asks"_s) { interrupter.act = [&] { view.reset(); }; } };
            view->view->load(m_site->url(u"/ask"_s));
            runLoop(500);
            interrupter.act = nullptr;
        }
        QVERIFY(interrupter.hits > 0);
        QVERIFY(m_delegate.screenOrigins.isEmpty());
    }

    void nothingIsLeftBehind()
    {
        const QString id = u"cycle"_s;
        m_site->page(u"/frames"_s, "<title>frames</title><iframe src='http://localhost:{port}/hello'></iframe>");
        QSet<qint64> renderers;
        for (int round = 0; round < 25; ++round)
        {
            const Shown view(makeView(id));
            LOAD(view, m_site->url(u"/frames"_s));
            QCOMPARE(liveProfiles(), 1);
            for (const qint64 pid : view->processIds()) { renderers.insert(pid); }
            m_engine->releaseProfile(id); // While the page still uses it: it has to wait.
            QCOMPARE(liveProfiles(), 1);
        }
        QVERIFY(renderers.size() >= 25);
        QTRY_COMPARE(liveProfiles(), 0);
        QVERIFY(m_engine->findChildren<QObject*>().size() < 10);
        const auto alive = [&] { return std::ranges::count_if(renderers, isRunning); };
        QTRY_COMPARE_WITH_TIMEOUT(alive(), 0, LoadMs);
        // What stays are the engine's own two helpers, not the frames' renderers. One more comes with the first sound.
        const auto helpers = [this]
        {
            return std::ranges::count_if(m_engine->sharedProcessIds(), [](qint64 pid)
            {
                QFile command(u"/proc/%1/cmdline"_s.arg(pid));
                return !command.open(QIODevice::ReadOnly) || !command.readAll().contains("AudioService");
            });
        };
        QTRY_VERIFY2_WITH_TIMEOUT(helpers() <= 2, qPrintable(QString::number(helpers())), LoadMs);
        QTRY_COMPARE_WITH_TIMEOUT(openFilesIn(folderOf(id)), 0, LoadMs);
    }

private:
    static QString url(const QUrl& address) { return address.toString(QUrl::RemovePath); }
};

int endWithDownloads()
{
    const QTemporaryDir folder;
    Site site;
    for (int round = 0; round < 10; ++round)
    {
        // Each with a folder of its own, since the engine closes the last one's files on other threads.
        QString error;
        std::unique_ptr<Engine> engine = Engine::create({ folder.filePath(QString::number(round)) }, &error);
        if (!engine) { qWarning("%s", qPrintable(error)); return 1; }
        const qint64 stayed = endDuringDownload(site, engine, folder.path(), round % 8, true);
        if (stayed < 50) { qWarning("The profile stayed %lld ms.", stayed); return 1; }
        runLoop(30);
    }
    return 0;
}

#ifdef Q_OS_UNIX
/** Never returns when all is well. */
int endByAKill(const QString& folder, const QUrl& address)
{
    QString error;
    const ProfileFolder profiles(folder);
    const std::unique_ptr<Engine> engine = Engine::create({ profiles.path() }, &error);
    if (!engine) { qWarning("%s", qPrintable(error)); return 1; }
    Delegate delegate;
    const Shown view(engine->createView(service(u"killed"_s), delegate));
    view.view->load(address);
    if (!QTest::qWaitFor([&] { return view.view->title() == u"in"_s; }, LoadMs)) { qWarning("Not signed in."); return 1; }
    engine->writeSignIns([] { ::kill(::getpid(), SIGKILL); });
    runLoop(5000);
    qWarning("Nobody said that it is written.");
    return 1;
}
#endif

/** Prints the processes of a page with a frame of another site, and stays. */
int stayWithAPage()
{
    const QTemporaryDir folder;
    Site site;
    site.page(u"/hello"_s, "<title>hello</title>hello");
    site.page(u"/frames"_s, "<title>0</title><iframe src='http://localhost:{port}/hello' onload=\"document.title = 'whole'\"></iframe>");
    QString error;
    std::unique_ptr<Engine> engine = Engine::create({ folder.path() }, &error);
    if (!engine) { qWarning("%s", qPrintable(error)); return 1; }
    Delegate delegate;
    const Shown view(engine->createView(service(u"staying"_s), delegate));
    view->load(site.url(u"/frames"_s));
    if (!QTest::qWaitFor([&] { return view->title() == u"whole"_s; }, LoadMs)) { qWarning("No page."); return 1; }
    QStringList pids;
    for (const qint64 pid : view->processIds() + engine->sharedProcessIds()) { pids.append(QString::number(pid)); }
    std::printf("%s\n", qPrintable(pids.join(u' ')));
    std::fflush(stdout);
    return QApplication::exec();
}

#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
int lookAtFreedMemoryAfter(const QString& folder, const QString& what)
{
    // The C library then also fills what it hands out, and that can be looked at.
    const auto isFilled = []
    {
        void* const volatile piece = std::malloc(50000);    // Volatile, or the compiler warns: nobody has written there.
        const auto* const bytes = static_cast<const volatile unsigned char*>(piece);
        const bool filled = bytes[20000] != 0 && bytes[20000] == bytes[30000] && bytes[20000] == bytes[30001];
        std::free(piece);
        return filled;
    };
    const ProfileFolder profiles(folder);
    Site site;
    site.page(u"/hello"_s, "<title>hello</title>hello");
    site.delay(u"/never"_s, 600000);
    QString error;
    std::unique_ptr<Engine> engine = Engine::create({ profiles.path() }, &error);
    if (!engine) { qWarning("%s", qPrintable(error)); return 1; }
    Delegate delegate;
    auto first = std::make_unique<Shown>(engine->createView(service(u"first"_s), delegate));
    if (isFilled()) { qWarning("Before there is a page."); return 1; }
    const QString path = what == "loads"_L1 ? u"/hello"_s : u"/never"_s;
    (*first)->load(site.url(path));
    if (!QTest::qWaitFor([&] { return !site.request(path).isEmpty(); }, LoadMs)) { qWarning("Nobody asks for the page."); return 1; }
    if (what == "goes"_L1)
    {
        first.reset();
        return QTest::qWaitFor(isFilled, 1000) ? 0 : 1;
    }
    std::unique_ptr<Shown> second;
    if (what == "another"_L1)
    {
        second = std::make_unique<Shown>(engine->createView(service(u"second"_s), delegate));
        (*second)->load(site.url(u"/hello"_s));
    }
    const Shown& loading = second ? *second : *first;
    if (!QTest::qWaitFor([&] { return loading->title() == u"hello"_s; }, LoadMs)) { qWarning("It does not load."); return 1; }
    return QTest::qWaitFor(isFilled, 8000) ? 0 : 1;         // In any case it comes 15 seconds after the first page was asked for.
}
#endif

int endWhilePrinting()
{
#if __has_include(<QWebEngineView>)
    const QTemporaryDir folder;
    const QString target = folder.filePath(u"long.pdf"_s);
    Site site;
    site.page(u"/long"_s, "<title>long</title><script>for (let i = 0; i < 3000; ++i) { document.write('<p>Line ' + i); } onload = () => { print(); }</script>");
    QString error;
    std::unique_ptr<Engine> engine = Engine::create({ folder.filePath(u"profiles"_s) }, &error);
    if (!engine) { qWarning("%s", qPrintable(error)); return 1; }
    Delegate delegate;
    auto view = std::make_unique<Shown>(engine->createView(service(u"leaving"_s), delegate));
    view->view->load(site.url(u"/long"_s));
    if (!QTest::qWaitFor([] { return !printBoxes().isEmpty(); }, LoadMs)) { qWarning("No print box."); return 1; }
    printTo(target);
    view.reset();
    engine.reset();
    QFile file(target);
    if (!file.open(QIODevice::ReadOnly) || !file.readAll().trimmed().endsWith("%%EOF")) { qWarning("The file is not whole."); return 1; }
#endif
    return 0;
}

/** Read by AddressSanitizer. The engine is built without it: only overwritten memory shows that the engine still uses some that is freed. */
extern "C" const char* __asan_default_options() { return "max_free_fill_size=65536:free_fill_byte=221"; }

int main(int argc, char** argv)
{
    // As in the app: without a theme that can, Qt does not change between light and dark.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME")) { qputenv("QT_QPA_PLATFORMTHEME", "gnome"); }
    Engine::prepareProcess(argc, argv);
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", qgetenv("QTWEBENGINE_CHROMIUM_FLAGS") + FakeDevices);
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    if (QCoreApplication::arguments().contains(EndSwitch)) { return endWithDownloads(); }
    if (QCoreApplication::arguments().contains(EndPrintingSwitch)) { return endWhilePrinting(); }
#ifdef Q_OS_UNIX
    if (const qsizetype at = QCoreApplication::arguments().indexOf(KilledSwitch); at > 0)
    {
        return endByAKill(QCoreApplication::arguments().value(at + 1), QUrl(QCoreApplication::arguments().value(at + 2)));
    }
#endif
    if (QCoreApplication::arguments().contains(StaySwitch)) { return stayWithAPage(); }
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
    if (const qsizetype at = QCoreApplication::arguments().indexOf(FreedSwitch); at > 0)
    {
        return lookAtFreedMemoryAfter(QCoreApplication::arguments().value(at + 1), QCoreApplication::arguments().value(at + 2));
    }
#endif
    EngineViews tests;
    // Inside the event loop, as in the app: a page is taken down in another way once there is none.
    int result = 1;
    QTimer::singleShot(0, &app, [&]
    {
        result = QTest::qExec(&tests, argc, argv);
        QCoreApplication::quit();
    });
    QApplication::exec();
    return result;
}
#include "tst_engine_views.moc"
