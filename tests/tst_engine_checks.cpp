/**
 * @file tst_engine_checks.cpp
 * @brief Whether the short checks lose a sign-in: the program's own manager, rules and engine, and a mail service that refuses an old one.
 *
 * THE SERVICE gives a new sign-in at every visit, and from that moment on the one before is worth nothing. It gives it in all four places at
 * once in which sites keep one: a cookie, a session cookie, localStorage and IndexedDB. Like a real page, the model page shows its unread number
 * first and has its new sign-in a while later. Whoever comes back with an old one in any of the four places is signed out. So a page that is
 * closed between the two has lost its sign-in, and closesTooEarly() shows that this service notices.
 *
 * It runs on this machine under the providers' names. The engine is told so by its resolver, which knows no other name: nothing leaves the
 * machine. Needs the real engine with its sandbox, so not root. On Windows that is the Edge of this PC, and it is started by hand only: see
 * "checks" in .github/workflows/windows-lab.yml.
 *
 * HOW LONG. By itself a tenth of the program's own times, and few of everything. COMMSHUB_TEST_CHECKS=300: that many, in the program's own
 * times. COMMSHUB_TEST_KILLS=40: that many ends by force.
 */
#include "Helper.h"
#include "TestCertificate.h"
#include "core/Badges.h"
#include "core/Catalog.h"
#include "core/Looks.h"
#include "core/ServiceManager.h"
#include "core/UrlPolicy.h"
#include "engine/Engine.h"
#include "engine/WebView.h"
#include "engine/common/BrowserLife.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSslConfiguration>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <utility>

#ifdef Q_OS_WIN
#include <QDir>
#include <QDirIterator>
#include <qt_windows.h>
#else
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#endif

using namespace Qt::StringLiterals;
using namespace hub;

#ifdef Q_OS_LINUX
/** What the disk needs to write something out for good. */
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

/** From one check to the next. The page has gone by then, and its profile is going or has just gone: on Linux it stays for 100 ms. In the
 *  program it has been gone for minutes. */
int pauseMs() { return 150 + QRandomGenerator::global()->bounded(450); }

/** With a folder, a port and a time in which a check is settled: checks the mail again and again until it is ended by force. */
const QString ChecksSwitch = u"--check-until-killed"_s;
/** The open app. Its page is never closed. */
const QString Other = u"other"_s;
const QString Mail = u"gmail"_s;
constexpr int MailAccount = 1;

// ---- The service ------------------------------------------------------------------------------------------------------

/** Counts also whoever goes again before a word of https. */
class CountingServer final : public QSslServer
{
public:
    int calls = 0;

protected:
    void incomingConnection(qintptr socket) override { ++calls; QSslServer::incomingConnection(socket); }
};

/** What it has kept it shows first. Then the number, and only then it gets its new sign-in. */
constexpr char MailPage[] = R"html(<!doctype html><title>Gmail</title><script>
const at = location.pathname;
const done = (request) => new Promise((yes, no) => { request.onsuccess = () => yes(request.result); request.onerror = () => no(request.error); });
const soon = (work) => Promise.race([work, new Promise((yes, no) => setTimeout(() => no('silent'), 8000))]);
const byFrame = () => new Promise((yes) => {
    addEventListener('message', (said) => yes(said.data));
    const frame = document.createElement('iframe');
    frame.hidden = true;
    frame.src = 'https://accounts.google.com' + at + 'frame';
    document.body.append(frame);
});
(async () => {
    const had = { local: 'unreadable', base: 'unreadable' };
    let base;
    try { had.local = localStorage.getItem('sign-in') ?? 0; } catch {}
    try {
        const opening = indexedDB.open('mail', 1);
        opening.onupgradeneeded = () => opening.result.createObjectStore('kept');
        base = await soon(done(opening));
        had.base = await soon(done(base.transaction('kept').objectStore('kept').get('sign-in'))) ?? 0;
    } catch {}
    const list = await (await fetch(at + 'list?' + new URLSearchParams(had))).json();
    if (!list.isSignedIn) { location = 'https://accounts.google.com/ServiceLogin'; return; }
    document.title = 'Inbox (' + list.unread + ') - name@example.com - Gmail';
    const next = list.hasFrame ? await byFrame() : await (await fetch(at + 'renew')).json();
    localStorage.setItem('sign-in', next.given);
    localStorage.setItem('more', next.given + 'x'.repeat(20000));
    const change = base.transaction('kept', 'readwrite');
    change.objectStore('kept').put(next.given, 'sign-in');
    change.objectStore('kept').put(next.given + 'y'.repeat(50000), 'more');
    await new Promise((yes) => { change.oncomplete = yes; });
    await fetch(at + 'stored?given=' + next.given);
})();
</script>)html";

/** Out of sight in the mail's page. */
constexpr char FramePage[] = "<!doctype html><script>(async () => parent.postMessage(await (await fetch('renew')).json(), '*'))();</script>";

/** Open beside it all the time, with the same cookies. */
constexpr char CalendarPage[] = R"html(<!doctype html><title>Calendar</title><script>
setInterval(() => fetch(location.pathname + 'ping'), 500);
</script>)html";

enum Place : std::size_t { Lasting, Session, Local, Base, PlaceCount };
constexpr std::array<const char*, PlaceCount> PlaceWords { "the cookie", "the session cookie", "localStorage", "IndexedDB" };

/** What a page has shown: the sign-in in each place, 0 for none, -1 for one that can't be read. */
using Kept = std::array<int, PlaceCount>;

class MailService
{
public:
    /** How many sign-ins an account has before its numbers run into those of the next one. */
    static constexpr int Each = 1'000'000;

    struct Account
    {
        explicit Account(int number) : first(number * Each) {}

        const int first;                                    ///< What `given` is as long as none was.
        int given = first;                                  ///< The newest sign-in. No other one is worth anything.
        int stored = first;                                 ///< The newest of which the page has said that it has all of it.
        int lateMs = 100;                                   ///< From the number to the new sign-in.
        int visits = 0;
        int pings = 0;
        QElapsedTimer since;                                ///< It was given.
        QList<Kept> shown;                                  ///< One for each visit.
        QStringList refused;                                ///< Why, one for each that was sent to the sign-in page.
        bool signsInAnew = false;                           ///< After that: whoever comes next has typed his password.
        bool hasFrame = false;                              ///< A page of the provider's in a frame asks for the new one. That is one answer more.
    };

    MailService()
    {
        QSslConfiguration tls = QSslConfiguration::defaultConfiguration();
        tls.setPrivateKey(test::certificateKey());
        tls.setLocalCertificate(test::certificate());
        m_server.setSslConfiguration(tls);
        m_server.listen(QHostAddress::LocalHost);
        QObject::connect(&m_server, &QSslServer::startedEncryptionHandshake, &m_server, [this] { ++m_handshakes; });
        QObject::connect(&m_server, &QSslServer::errorOccurred, &m_server, [this](QSslSocket* socket) { m_trouble = socket->errorString(); });
        QObject::connect(&m_server, &QTcpServer::pendingConnectionAvailable, &m_server, [this]
        {
            while (QTcpSocket* socket = m_server.nextPendingConnection())
            {
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket]
                {
                    if (!socket->peek(64 * 1024).contains("\r\n\r\n")) { return; }
                    answer(*socket, socket->readAll());
                });
            }
        });
    }

    quint16 port() const { return m_server.serverPort(); }
    /** The address of a mail has the number of its account, but a check goes to the front page: there the sign-in says who it is. */
    Account& of(int number) { return m_accounts.try_emplace(number, number).first->second; }
    void clear() { m_accounts.clear(); }
    /** For an engine that does not come: whether it has called at all. */
    QString heard() const
    {
        return u"it is at port %1 and had %2 callers, %3 of them with https, and %4 requests, %5"_s.arg(m_server.isListening() ? port() : 0).arg(m_server.calls)
            .arg(m_handshakes).arg(m_requests).arg(m_trouble.isEmpty() ? u"no trouble"_s : u"trouble: "_s + m_trouble);
    }

    bool isForgiving = false;                               ///< It lets everybody in, and only writes down who has what.
    int stranger = 0;                                       ///< The account of whoever comes without any sign-in.
    int eachMs = 0;                                         ///< How long the network takes for an answer, whatever was asked.

private:
    void answer(QTcpSocket& socket, const QByteArray& request)
    {
        ++m_requests;
        const QUrl target(QString::fromLatin1(request.split(' ').value(1)));
        QByteArray host;
        QHash<QByteArray, int> cookies;
        for (const QByteArray& line : request.split('\n'))
        {
            const QByteArray name = line.left(line.indexOf(':')).toLower();
            const QByteArray value = line.mid(name.size() + 1).trimmed();
            if (name == "host") { host = value; }
            if (name != "cookie") { continue; }
            for (const QByteArray& one : value.split(';'))
            {
                cookies.insert(one.left(one.indexOf('=')).trimmed(), one.mid(one.indexOf('=') + 1).toInt());
            }
        }
        const QUrlQuery query(target);
        const QString what = target.fileName();
        const auto numberIn = [&query](const QString& place)
        {
            bool isNumber = false;
            const int number = query.queryItemValue(place).toInt(&isNumber);
            return isNumber ? number : -1;
        };
        int number = target.path().section(u'/', 1, 1).toInt();
        for (const int known : { cookies.value("lasting"), cookies.value("session"), numberIn(u"local"_s), numberIn(u"base"_s) })
        {
            if (number <= 0) { number = known / Each; }
        }
        Account& account = of(number > 0 ? number : stranger);

        if (host == "accounts.google.com" && what == "frame"_L1) { reply(socket, "text/html", FramePage); }
        else if (host == "accounts.google.com" && what != "renew"_L1) { reply(socket, "text/html", "<title>Sign in</title>"); }
        else if (host == "calendar.google.com" && what.isEmpty()) { reply(socket, "text/html", CalendarPage); }
        else if (what == "ping"_L1)
        {
            ++account.pings;
            // It may have been on its way when the new one came.
            const bool isOld = cookies.value("lasting") < account.given || cookies.value("session") < account.given;
            if (isOld && account.since.hasExpired(1000)) { account.refused.append(u"the page beside it"_s); }
            reply(socket, "text/plain", "ok");
        }
        else if (host != "mail.google.com" && what != "renew"_L1) { reply(socket, "text/html", "<title>stand-in</title>"); }
        else if (what.isEmpty()) { reply(socket, "text/html", MailPage); }
        else if (what == "list"_L1)
        {
            const Kept kept { cookies.value("lasting"), cookies.value("session"), numberIn(u"local"_s), numberIn(u"base"_s) };
            ++account.visits;
            account.shown.append(kept);
            const int newest = account.given == account.first ? 0 : account.given;
            QStringList old;
            for (std::size_t place = 0; place < kept.size(); ++place)
            {
                if (kept.at(place) != newest) { old.append(u"%1 has %2"_s.arg(QLatin1StringView(PlaceWords.at(place))).arg(kept.at(place) % Each)); }
            }
            const bool isSignedIn = old.isEmpty() || isForgiving || std::exchange(account.signsInAnew, false);
            if (!isSignedIn)
            {
                account.refused.append(u"visit %1, instead of %2 (and it had stored %3): %4"_s.arg(account.visits).arg(account.given % Each)
                                           .arg(account.stored % Each).arg(old.join(u", "_s)));
                account.signsInAnew = true;
            }
            const QJsonObject said { { u"isSignedIn"_s, isSignedIn }, { u"unread"_s, 3 + account.visits % 5 }, { u"hasFrame"_s, account.hasFrame } };
            reply(socket, "application/json", QJsonDocument(said).toJson());
        }
        else if (what == "renew"_L1)
        {
            const QByteArray given = QByteArray::number(++account.given);
            account.since.start();
            const QByteArray headers = "Set-Cookie: lasting=" + given + "; Domain=google.com; Path=/; Max-Age=8640000; Secure; HttpOnly\r\n"
                                       "Set-Cookie: session=" + given + "; Domain=google.com; Path=/; Secure; HttpOnly\r\n";
            reply(socket, "application/json", "{\"given\":" + given + "}", headers, "200 OK", account.lateMs);
        }
        else if (what == "stored"_L1)
        {
            account.stored = numberIn(u"given"_s);
            reply(socket, "text/plain", "ok");
        }
        else { reply(socket, "text/html", "<title>missing</title>", {}, "404 Not Found"); }
    }

    void reply(QTcpSocket& socket, const QByteArray& type, const QByteArray& body, const QByteArray& headers = {}, const QByteArray& status = "200 OK",
               int lateMs = 0) const
    {
        const QByteArray whole = "HTTP/1.1 " + status + "\r\nContent-Type: " + type + "\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: "
            + QByteArray::number(body.size()) + "\r\n" + headers + "\r\n" + body;
        QTimer::singleShot(eachMs + lateMs, &socket, [&socket, whole]
        {
            socket.write(whole);
            socket.disconnectFromHost();
        });
    }

    CountingServer m_server;
    int m_handshakes = 0;
    int m_requests = 0;
    QString m_trouble;                                      ///< The last that has kept a caller from being heard.
    std::map<int, Account> m_accounts;
};

// ---- The program ------------------------------------------------------------------------------------------------------

Service makeService(const QString& id, const QString& address, bool isChecked = false)
{
    Service made;
    made.id = id;
    made.name = id;
    made.url = QUrl(address);
    made.shortChecks = isChecked;
    return made;
}
Service mailOf(const QString& id, int account) { return makeService(id, u"https://mail.google.com/%1/"_s.arg(account), true); }

/** As HubApp puts them together: the engine, the manager, a window for the open app, and the rules for the checks. */
class Hub final : public QObject, public WebViewDelegate
{
public:
    /** What is going on in one app. Each has rules of its own, so that several can be checked at the same time. */
    struct App
    {
        App(const LookTimes& times, qint64 now) : looks(now, times) {}
        Looks looks;
        QPointer<WebView> page;                             ///< The last one, be it that of a check or not.
        int pages = 0;
        std::optional<int> unread;                          ///< What the title of this one has said.
        QList<Looks::Found> found;
        bool goesOn = false;                                ///< A check that is over is followed by the next one,
        qint64 notBefore = 0;                               ///< but not at once.
        std::function<void()> ended;                        ///< A check is over, and its page is told to go.
    };

    Hub(std::unique_ptr<Engine> engine, const LookTimes& times) : m_engine(std::move(engine)), m_times(times)
    {
        m_window.setLayout(new QVBoxLayout);
        m_window.resize(640, 480);
        m_window.show();
        m_clock.start();
        m_manager = std::make_unique<ServiceManager>([this](const Service& service) { return m_engine->createView(service, *this); },
                                                     [this] { return m_clock.elapsed(); });
        connect(m_manager.get(), &ServiceManager::profileIdle, this, [this](const QString& id) { m_engine->releaseProfile(id); });
        connect(m_manager.get(), &ServiceManager::viewCreated, this, &Hub::follow);
        connect(m_manager.get(), &ServiceManager::viewClosing, this, [this](const QString& id, WebView* view)
        {
            view->widget()->setParent(nullptr);
            if (m_manager->isLook(view)) { of(id).looks.drop(id); }
        });
        connect(m_manager.get(), &ServiceManager::activeViewChanged, this, [this](WebView* view)
        {
            if (view) { m_window.layout()->addWidget(view->widget()); }
        });
        connect(m_manager.get(), &ServiceManager::lookBroke, this, [this](const QString& id)
        {
            if (const auto found = of(id).looks.broke(id)) { of(id).found.append(*found); }
        });
        connect(&m_beat, &QTimer::timeout, this, &Hub::beat);
        m_beat.start(10);                                   // Oftener than in the program: no check lasts any longer than it has to.
        m_config.settings.activeServiceId = Other;
        add(makeService(Other, u"https://other.invalid/"_s));
    }
    ~Hub() override { m_manager.reset(); }

    ServiceManager& manager() { return *m_manager; }
    Engine& engine() { return *m_engine; }
    App& of(const QString& id) { return *m_apps.at(id); }

    void add(const Service& service)
    {
        m_config.services.append(service);
        App& app = *m_apps.emplace(service.id, std::make_unique<App>(m_times, m_clock.elapsed())).first->second;
        app.looks.setApps({ service }, m_clock.elapsed());
        m_manager->sync(m_config);
    }
    void open(const QString& id) { m_config.settings.activeServiceId = id; m_manager->sync(m_config); }

    /** False: not now, its last page has not gone yet. */
    bool check(const QString& id)
    {
        App& app = of(id);
        app.looks.begin(id, m_clock.elapsed());
        if (m_manager->look(id)) { return true; }
        app.looks.drop(id);
        return false;
    }
    bool isChecked(const QString& id) const { return m_manager->isLooking(id); }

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

private:
    const Service& serviceOf(const QString& id) const
    {
        return *std::ranges::find(m_config.services, id, &Service::id);
    }

    void follow(const QString& id, WebView* view)
    {
        App& app = of(id);
        app.page = view;
        ++app.pages;
        app.unread.reset();
        const auto read = [this, id, view]
        {
            const Service& service = serviceOf(id);
            if (url::isSignInPage(view->url(), service)) { return; }
            const std::optional<int> count = badges::parseTitle(view->title(), service);
            if (!count) { return; }
            of(id).unread = count;
            of(id).looks.counted(id, *count, m_clock.elapsed());
        };
        connect(view, &WebView::loadingChanged, this, [this, id, read](bool isLoading)
        {
            of(id).looks.loading(id, isLoading, m_clock.elapsed());
            if (!isLoading) { read(); }
        });
        connect(view, &WebView::urlChanged, this, [this, id](const QUrl& address) { of(id).looks.wentTo(serviceOf(id), address); });
        connect(view, &WebView::titleChanged, this, read);
    }

    void beat()
    {
        for (const auto& [id, app] : m_apps)
        {
            if (!m_manager->isLooking(id))
            {
                if (app->looks.running() == id) { app->looks.takenOver(id); }
                if (app->goesOn && m_clock.elapsed() >= app->notBefore) { check(id); }
                continue;
            }
            const std::optional<Looks::Found> found = app->looks.tick(m_clock.elapsed());
            if (!found) { continue; }
            app->found.append(*found);
            app->notBefore = m_clock.elapsed() + pauseMs();
            // Never as signed out: then there would be no more checks, and nobody could count how often that happens.
            m_manager->endLook(id, found->isMore ? LookEnd::ToHome : LookEnd::Plain);
            if (app->ended) { std::exchange(app->ended, nullptr)(); }
        }
    }

    QWidget m_window;
    std::unique_ptr<Engine> m_engine;
    std::unique_ptr<ServiceManager> m_manager;
    std::map<QString, std::unique_ptr<App>> m_apps;
    HubConfig m_config;
    const LookTimes m_times;
    QElapsedTimer m_clock;
    QTimer m_beat;
};

/** Short, for a test that is not about how long a check lasts. The new sign-in comes 100 ms after the number. */
constexpr LookTimes Short { .settled = 600, .steady = 200, .limit = 20'000 };

std::unique_ptr<Engine> engineIn(const QString& folder)
{
    QString error;
    std::unique_ptr<Engine> engine = Engine::create({ folder }, &error);
    if (!engine) { qWarning("%s", qPrintable(error)); }
    return engine;
}

/** No site can ever have this name. So if it answers, the engine asks the service here, and only then it may be sent to a real address. */
bool asksOnlyUs(Hub& hub)
{
    return QTest::qWaitFor([&] { return hub.of(Other).page && hub.of(Other).page->title() == u"stand-in"_s; }, 2 * LoadMs);
}

/** Without this it would go on with a new Edge, and nobody would know. */
void endWhenEdgeBreaks()
{
    static QtMessageHandler handler = nullptr;
    handler = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& message)
    {
        if (!message.startsWith(QLatin1StringView(BrowserBroke))) { handler(type, context, message); return; }
        std::fprintf(stderr, "%s\n", qPrintable(message));
        std::fflush(stderr);
        std::_Exit(1);
    });
}

int checkUntilKilled(const QString& folder)
{
    endWhenEdgeBreaks();
    Hub hub(engineIn(folder), Short);
    if (!asksOnlyUs(hub)) { return 1; }
    hub.add(mailOf(Mail, MailAccount));
    hub.of(Mail).goesOn = true;
    for (const qint64 pid : hub.engine().sharedProcessIds()) { std::printf("%lld ", static_cast<long long>(pid)); }
    std::printf("\n");
    std::fflush(stdout);
    return QApplication::exec();
}

#ifdef Q_OS_WIN
void endProcess(DWORD pid)
{
    const HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!process) { return; }
    TerminateProcess(process, 1);
    CloseHandle(process);
}
#endif

} // namespace

class EngineChecks : public QObject
{
    Q_OBJECT

public:
    explicit EngineChecks(MailService& service) : m_service(service) {}

private:
    void start(const LookTimes& times)
    {
        std::unique_ptr<Engine> engine = engineIn(m_folder->path() + u"/profiles"_s);
        QVERIFY(engine);
        m_hub = std::make_unique<Hub>(std::move(engine), times);
        const bool isOurs = asksOnlyUs(*m_hub);
        const ServiceState state = m_hub->manager().state(Other);
        const WebView* const page = m_hub->of(Other).page;
        QVERIFY2(isOurs, qPrintable(u"The engine does not ask the service of this test: %1. Its page: \"%2\" at %3, status %4, %5"_s.arg(
            m_service.heard(), page ? page->title() : u"none"_s, page ? page->url().toString() : QString(), QString::number(int(state.status)), state.error)));
    }

    /** Several apps, whose new sign-ins come sooner and later after the number, are checked again and again. */
    void checkMany(const LookTimes& times, const QList<int>& lateMs, int checks)
    {
        m_service.stranger = 0;
        start(times);
        if (QTest::currentTestFailed()) { return; }
        const auto idOf = [](int late) { return u"mail-%1"_s.arg(late); };
        const auto accountOf = [&lateMs](int late) { return 1 + int(lateMs.indexOf(late)); };
        for (const int late : lateMs)
        {
            m_hub->add(mailOf(idOf(late), accountOf(late)));
            openAndSleep(idOf(late), accountOf(late));
            if (QTest::currentTestFailed()) { return; }
            m_service.of(accountOf(late)).lateMs = late;
            m_hub->of(idOf(late)).goesOn = true;
        }
        const int each = (checks + int(lateMs.size()) - 1) / int(lateMs.size());
        for (const int late : lateMs)
        {
            Hub::App& app = m_hub->of(idOf(late));
            QTRY_VERIFY_WITH_TIMEOUT(app.found.size() >= each, int(each * (times.settled + 30'000)));
            app.goesOn = false;
        }
        for (const int late : lateMs) { QTRY_VERIFY_WITH_TIMEOUT(!m_hub->isChecked(idOf(late)), int(times.limit + 10'000)); }
        for (const int late : lateMs)
        {
            const MailService::Account& account = m_service.of(accountOf(late));
            qInfo("New sign-in %d ms after the number: %lld of %d visits found it lost", late, static_cast<long long>(account.refused.size()), account.visits);
            m_checks += account.visits;
            m_refused += account.refused;
        }
        QCOMPARE(m_service.of(0).visits, 0);                // Somebody without any sign-in.
        QCOMPARE(m_hub->of(Other).pages, 1);
        QCOMPARE(m_hub->manager().loadedIds(), QStringList { Other });
    }

    void openAndSleep(const QString& id, int account)
    {
        m_hub->open(id);
        QTRY_COMPARE_WITH_TIMEOUT(m_service.of(account).stored, m_service.of(account).first + 1, LoadMs);
        m_hub->open(Other);
        QVERIFY(m_hub->manager().sleep(id));
        QTRY_VERIFY_WITH_TIMEOUT(!m_hub->manager().view(id), LoadMs);
    }

    /** With its sign-in, and as soon as the click is made. */
    void openMail()
    {
        QElapsedTimer waited;
        waited.start();
        Hub::App& app = m_hub->of(Mail);
        m_hub->open(Mail);
        const bool isThere = QTest::qWaitFor([&] { return m_hub->manager().view(Mail) && app.unread; }, LoadMs);
        QVERIFY2(isThere, qPrintable(u"No unread number. "_s + m_service.of(MailAccount).refused.join(u'|')));
        m_longestMs = std::max(m_longestMs, waited.elapsed());
        QVERIFY(!m_hub->isChecked(Mail));
        QCOMPARE(m_hub->manager().activeView(), app.page.data());
        QVERIFY(!m_hub->manager().state(Mail).signedOut);
    }

    /** As after ten minutes: its page has long had everything. */
    void sleepMail()
    {
        MailService::Account& account = m_service.of(MailAccount);
        QTRY_COMPARE_WITH_TIMEOUT(account.stored, account.first + account.visits, 2 * LoadMs); // Each visit is given one.
        m_hub->open(Other);
        QVERIFY(m_hub->manager().sleep(Mail));
        QTRY_VERIFY_WITH_TIMEOUT(!m_hub->manager().view(Mail), LoadMs);
    }

    bool beginsCheck()
    {
        QTest::qWait(pauseMs());
        return QTest::qWaitFor([this] { return m_hub->check(Mail); }, LoadMs);
    }

    /** One more: whether the sign-in of the last one is still there, only the next one shows. */
    void expectSignedIn()
    {
        const MailService::Account& account = m_service.of(MailAccount);
        const int visits = account.visits;
        QVERIFY(beginsCheck());
        QTRY_VERIFY_WITH_TIMEOUT(!m_hub->isChecked(Mail), 2 * LoadMs + int(LookTimes().limit));
        QCOMPARE(account.visits, visits + 1);
        QCOMPARE(account.refused, QStringList());
    }

    MailService& m_service;
    std::unique_ptr<QTemporaryDir> m_folder;
    std::unique_ptr<Hub> m_hub;
    const int m_wanted = qEnvironmentVariableIntValue("COMMSHUB_TEST_CHECKS"); ///< 0: a few, in short times.
    int m_checks = 0;
    QStringList m_refused;
    qint64 m_longestMs = 0;                                 ///< From a click to the unread number.

private slots:
    void initTestCase()
    {
#ifdef Q_OS_UNIX
        if (geteuid() == 0) { QSKIP("The engine keeps its sandbox, so it does not run as root."); }
#endif
        // First without an engine: whatever fails after this is not the fault of the service.
        QSslSocket caller;
        caller.setPeerVerifyMode(QSslSocket::VerifyNone);
        caller.connectToHostEncrypted(u"127.0.0.1"_s, m_service.port());
        if (!QTest::qWaitFor([&caller] { return caller.isEncrypted(); }, LoadMs))
        {
            QFAIL(qPrintable(u"The service can't be called with https: %1, %2"_s.arg(caller.errorString(), m_service.heard())));
        }
    }
    void init()
    {
        QTest::failOnWarning(QRegularExpression(QLatin1StringView(BrowserBroke))); // Here nobody ends it but outlastsAnEndByForce(), in another program.
        m_service.clear();
        m_service.isForgiving = false;
        m_service.stranger = MailAccount;
        m_service.eachMs = 0;
        m_folder = std::make_unique<QTemporaryDir>();
        m_checks = 0;
        m_refused.clear();
        m_longestMs = 0;
    }
    void cleanup()
    {
        m_hub.reset();
        QTRY_VERIFY_WITH_TIMEOUT(m_folder->remove(), LoadMs); // The engine's threads may still be writing a last file.
    }

    void losesNoSignIn()
    {
        if (m_wanted > 0) { checkMany({}, { 300, 1000, 3000, 5000, 7000, 9000, 11000, 13000, 15000 }, m_wanted); }
        else { checkMany({ .settled = 3000, .steady = 500, .limit = 30'000 }, { 30, 100, 300, 500, 700, 1000 }, 18); }
        QCOMPARE(m_refused, QStringList());
    }

    /** Without the time that a check takes, the same service finds many lost. So it would have noticed in the other tests as well. */
    void closesTooEarly()
    {
        checkMany({ .settled = 0, .steady = 0, .limit = 5000 }, { 300, 1000, 3000, 6000 }, 24);
        for (const QString& one : std::as_const(m_refused)) { qInfo("%s", qPrintable(one)); }
        QVERIFY2(m_refused.size() >= 3, qPrintable(u"%1 of %2"_s.arg(m_refused.size()).arg(m_checks)));
    }

    /** After the usual time this page would just be waiting for its new sign-in: the number, the frame and that are three answers. */
    void waitsLongerOnASlowNetwork()
    {
        start({ .settled = 2500, .steady = 200, .limit = 60'000 });
        if (QTest::currentTestFailed()) { return; }
        m_hub->add(mailOf(Mail, MailAccount));
        m_service.of(MailAccount).hasFrame = true;
        m_service.eachMs = 1000;
        expectSignedIn();
        if (QTest::currentTestFailed()) { return; }
        expectSignedIn();
        QCOMPARE(m_service.of(MailAccount).given, m_service.of(MailAccount).first + 2);
        QCOMPARE(m_service.of(MailAccount).stored, m_service.of(MailAccount).given);
    }

    /** Somebody opens the app while it is checked: at any moment, before and after it has its new sign-in, it is that very page. */
    void goesOnWhenOpened()
    {
        const int seconds = int(LookTimes().settled / 1000);
        const int secondMs = m_wanted > 0 ? 1000 : 100;
        start({ .settled = seconds * secondMs, .steady = 5 * secondMs, .limit = 120'000 });
        if (QTest::currentTestFailed()) { return; }
        m_hub->add(mailOf(Mail, MailAccount));
        Hub::App& app = m_hub->of(Mail);
        MailService::Account& account = m_service.of(MailAccount);
        account.lateMs = seconds / 2 * secondMs;
        for (int second = 0; second < seconds; second += m_wanted > 0 ? 1 : 3)
        {
            const int visits = account.visits;
            QVERIFY(beginsCheck());
            QTest::qWait(second * secondMs);
            QVERIFY(m_hub->isChecked(Mail));
            const QPointer<WebView> page = app.page;
            openMail();
            if (QTest::currentTestFailed()) { qWarning("Opened after %d s", second); return; }
            QVERIFY(page && app.page == page);
            sleepMail();
            if (QTest::currentTestFailed()) { return; }
            QCOMPARE(account.visits, visits + 1);
            QCOMPARE(account.refused, QStringList());
        }
        expectSignedIn();
        qInfo("Opened %d times, in %lld ms at the most", account.visits - 1, static_cast<long long>(m_longestMs));
        QVERIFY(m_longestMs < 5000);
    }

    void opensRightAfterACheck_data()
    {
        QTest::addColumn<bool>("isSlow");
        QTest::newRow("as it is") << false;
#ifdef Q_OS_LINUX
        QTest::newRow("on a slow disk") << true;
#endif
    }

    /** The engine goes on writing when the page of a check has gone, and somebody opens the app in this very moment. */
    void opensRightAfterACheck()
    {
        QFETCH(const bool, isSlow);
#ifdef Q_OS_LINUX
        const auto restore = qScopeGuard([] { flushMs = 0; });
        flushMs = isSlow ? 100 : 0;
#endif
        start(isSlow ? LookTimes { .settled = 2000, .steady = 1000, .limit = 30'000 } : Short);
        if (QTest::currentTestFailed()) { return; }
        m_hub->add(mailOf(Mail, MailAccount));
        Hub::App& app = m_hub->of(Mail);
        const MailService::Account& account = m_service.of(MailAccount);
        for (int round = 0; round < (m_wanted > 0 ? m_wanted : isSlow ? 3 : 5); ++round)
        {
            // Mostly while the page, its profile and the engine's threads are on their way out.
            const int latest = round % 4 == 1 ? 1500 : 300;
            const int delay = round % 4 == 0 && !isSlow ? 0 : QRandomGenerator::global()->bounded(isSlow ? 100 : 0, latest);
            bool isOpen = false;
            QVERIFY(beginsCheck());
            const int pages = app.pages;
            app.ended = [&isOpen, delay, this] { QTimer::singleShot(delay, m_hub.get(), [&isOpen, this] { isOpen = true; m_hub->open(Mail); }); };
            QTRY_VERIFY_WITH_TIMEOUT(isOpen, 4 * LoadMs);
            const int visits = account.visits;
            openMail();
            if (QTest::currentTestFailed()) { qWarning("Opened after %d ms, in round %d", delay, round); return; }
            QCOMPARE(app.pages, pages + 1);
            QCOMPARE(account.visits, visits + 1);
            sleepMail();
            if (QTest::currentTestFailed()) { return; }
            QVERIFY2(account.refused.isEmpty(), qPrintable(u"%1, opened after %2 ms, in round %3"_s.arg(account.refused.join(u'|')).arg(delay).arg(round)));
        }
        expectSignedIn();
        qInfo("In %lld ms at the most", static_cast<long long>(m_longestMs));
        QVERIFY(m_longestMs < 5000);
    }

    /** They share a profile, and so the sign-in: what a check gets is that of the open page as well, whoever comes and goes first. */
    void sharesWithAnOpenCalendar()
    {
        const QString calendar = u"calendar"_s;
        start(Short);
        if (QTest::currentTestFailed()) { return; }
        m_hub->add(mailOf(Mail, MailAccount));
        m_hub->add(makeService(calendar, u"https://calendar.google.com/%1/"_s.arg(MailAccount)));
        const MailService::Account& account = m_service.of(MailAccount);
        expectSignedIn();
        int kept = 0;
        for (int round = 0; round < (m_wanted > 0 ? m_wanted : 6); ++round)
        {
            // It opens, stays as it is or falls asleep, at any moment of the check or right after it.
            QTimer::singleShot(QRandomGenerator::global()->bounded(1500), m_hub.get(), [this, calendar, round]
            {
                m_hub->open(round % 3 == 2 ? Other : calendar);
                if (round % 3 == 2) { m_hub->manager().sleep(calendar); }
            });
            const int pings = account.pings;
            expectSignedIn();
            if (QTest::currentTestFailed()) { qWarning("In round %d", round); return; }
            kept += account.pings > pings ? 1 : 0;
            QTest::qWait(QRandomGenerator::global()->bounded(1000));
        }
        m_hub->open(calendar);
        QTest::qWait(1500);                                 // A few more words from it.
        QCOMPARE(account.refused, QStringList());
        qInfo("The calendar was open in %d checks, and asked %d times", kept, account.pings);
        QVERIFY(kept > 0);
    }

    /** The sign-in of the check that it hits may be gone, as with any page. But nothing that was there before it: what that check has found, the
     *  first one of the next program finds as well. */
    void outlastsAnEndByForce()
    {
        const int rounds = qEnvironmentVariableIntegerValue("COMMSHUB_TEST_KILLS").value_or(3);
        m_service.isForgiving = true;
        MailService::Account& account = m_service.of(MailAccount);
        std::array<int, PlaceCount> older {};
        QStringList bad;
        for (int round = 0; round <= rounds; ++round)
        {
            const int visits = account.visits;
            const int stored = account.stored;
            const Kept before = visits > 0 ? account.shown.constLast() : Kept {};
            QProcess program;
            program.setProcessChannelMode(QProcess::ForwardedErrorChannel);
            startSelf(program, { ChecksSwitch, m_folder->path() + u"/profiles"_s, QString::number(m_service.port()) });
            // The first program leaves a sign-in that is on the disk, as that of any app is which was used before.
            const int wanted = visits + (round == 0 ? 3 : 1);
            QTRY_VERIFY_WITH_TIMEOUT(account.visits >= wanted || program.state() == QProcess::NotRunning, 4 * LoadMs);
            QVERIFY(account.visits >= wanted);
            const Kept kept = account.shown.at(visits);
            for (const std::size_t place : { Lasting, Local, Base })
            {
                const int has = kept.at(place);
                if (has < before.at(place))
                {
                    bad.append(u"round %1: %2 had %3 and has %4"_s.arg(round).arg(QLatin1StringView(PlaceWords.at(place))).arg(before.at(place)).arg(has));
                }
                if (visits > 0 && has < stored) { ++older.at(place); }
            }
            // A check lasts about a second.
            QTest::qWait(QRandomGenerator::global()->bounded(3000));
            QVERIFY2(program.state() == QProcess::Running, qPrintable(u"In round %1 it ended before its time. It may have said why"_s.arg(round)));
#ifdef Q_OS_WIN
            // Every other time its Edge as well. By itself that ends a moment after the program, and in good order.
            const QList<QByteArray> edges = program.readAllStandardOutput().simplified().split(' ');
            for (const QByteArray& pid : round % 2 == 0 ? edges : QList<QByteArray>()) { endProcess(pid.toULong()); }
#endif
            program.kill();
            QVERIFY(program.waitForFinished(LoadMs));
        }
        qInfo("%d checks, ended %d times. An earlier sign-in came back: %d times as a cookie, %d in localStorage, %d in IndexedDB", account.visits, rounds,
              older.at(Lasting), older.at(Local), older.at(Base));
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join(u'|')));
    }

    /** A backup or a virus scanner. Nobody is signed out then: there is just no number this time. */
    void aTakenCookieFileIsNoSignOut()
    {
#ifdef Q_OS_WIN
        start(Short);
        if (QTest::currentTestFailed()) { return; }
        m_hub->add(mailOf(Mail, MailAccount));
        expectSignedIn();
        expectSignedIn();
        if (QTest::currentTestFailed()) { return; }
        HANDLE file = INVALID_HANDLE_VALUE;
        const auto take = [&]
        {
            QDirIterator all(m_folder->path(), { u"Cookies"_s }, QDir::Files, QDirIterator::Subdirectories);
            while (all.hasNext() && file == INVALID_HANDLE_VALUE)
            {
                const QString path = QDir::toNativeSeparators(all.next());
                if (!path.contains(Mail)) { continue; }
                file = CreateFileW(reinterpret_cast<const wchar_t*>(path.utf16()), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            }
            return file != INVALID_HANDLE_VALUE;
        };
        QTRY_VERIFY_WITH_TIMEOUT(take(), LoadMs);
        Hub::App& app = m_hub->of(Mail);
        const MailService::Account& account = m_service.of(MailAccount);
        const int visits = account.visits;
        app.found.clear();
        QVERIFY(beginsCheck());
        QTRY_VERIFY_WITH_TIMEOUT(!app.found.isEmpty(), 4 * LoadMs);
        CloseHandle(file);
        QCOMPARE(int(app.found.constFirst().result), int(Looks::Result::Nothing));
        QCOMPARE(account.visits, visits);
        QVERIFY(!m_hub->manager().state(Mail).signedOut);
        expectSignedIn();
#else
        QSKIP("Only on Windows can a file be kept from everybody else.");
#endif
    }
};

int main(int argc, char** argv)
{
#ifndef Q_OS_WIN                                            // Edge needs a real window.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && !qEnvironmentVariableIsSet("DISPLAY")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
#endif
    Engine::prepareProcess(argc, argv);
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    const QStringList arguments = QCoreApplication::arguments();
    const qsizetype child = arguments.indexOf(ChecksSwitch);
    MailService service;
    const QByteArray port = child > 0 ? arguments.value(child + 2).toLatin1() : QByteArray::number(service.port());
    // Read when the engine starts, which is later than this.
#ifdef Q_OS_WIN
    constexpr const char* Switches = "COMMSHUB_TEST_SWITCHES"; // See CMakeLists.txt.
#else
    constexpr const char* Switches = "QTWEBENGINE_CHROMIUM_FLAGS";
#endif
    qputenv(Switches, qgetenv(Switches) + " --ignore-certificate-errors --host-resolver-rules=\"MAP *:443 127.0.0.1:" + port + ", MAP * ~NOTFOUND\"");
    if (child > 0) { return checkUntilKilled(arguments.value(child + 1)); }
    // Qt Test gives a function five minutes.
    if (qEnvironmentVariableIsSet("COMMSHUB_TEST_CHECKS") || qEnvironmentVariableIsSet("COMMSHUB_TEST_KILLS")) { qputenv("QTEST_FUNCTION_TIMEOUT", "7200000"); }
    EngineChecks tests(service);
    int result = 1;
    QTimer::singleShot(0, &app, [&]                         // Inside the event loop, as in the app.
    {
        result = QTest::qExec(&tests, argc, argv);
        QCoreApplication::quit();
    });
    QApplication::exec();
    return result;
}
#include "tst_engine_checks.moc"
