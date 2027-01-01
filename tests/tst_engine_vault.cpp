/**
 * @file tst_engine_vault.cpp
 * @brief The real engine on the encrypted folder: nothing is readable on the disk, everything is there again, and nothing is lost when
 *        a part of the program is ended by force, ends at the wrong moment or finds a file that lacks its beginning.
 *
 * Every page runs in a program of its own, this one again or the app itself. Needs fuse3 and the engine's sandbox, so not root.
 *
 * COMMSHUB_TEST_KILLS=40 tst_engine_vault losesNothingToAKill     Before a release. Otherwise it is only two of each kind.
 * COMMSHUB_TEST_SLEEPS=500 tst_engine_vault sleepsAndWakesWhileItWrites     The same, and otherwise 15.
 */
#include "Helper.h"
#ifdef COMMSHUB_DBUS
#include "PretendKeyring.h"
#endif
#include "ProfileFolder.h"
#include "core/ConfigStore.h"
#include "engine/Engine.h"
#include "engine/WebView.h"
#include "vault/TakeOver.h"
#include "vault/VaultFile.h"
#include "vault/VaultKeeper.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QMap>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <functional>
#include <memory>
#include <numeric>
#include <unistd.h>
#include <utility>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

constexpr int LoadMs = 40000;
const QString PageSwitch = u"--page"_s;
const QString SleepSwitch = u"--sleeps"_s;
const QString EncryptSwitch = u"--encrypt"_s;

// ---------------------------------------------------------------------------------------------------------------- pages

/** Whatever a page keeps, somewhere it says MARK-<kind>-7f3a91. */
constexpr auto StorePage = R"(<title>s</title><script>
(async () =>
{
    const mark = kind => 'MARK-' + kind + '-7f3a91';
    localStorage.setItem('token', mark('localstorage'));
    sessionStorage.setItem('tab', mark('sessionstorage'));
    document.cookie = 'js=' + mark('jscookie') + '; max-age=864000';
    await new Promise(done =>
    {
        const r = indexedDB.open('db', 1);
        r.onupgradeneeded = () => r.result.createObjectStore('s');
        r.onsuccess = () =>
        {
            const t = r.result.transaction('s', 'readwrite', { durability: 'strict' });
            t.objectStore('s').put(mark('indexeddb'), 'k');
            t.objectStore('s').put(new Blob([mark('blob')]), 'b');
            t.oncomplete = done;
        };
    });
    await (await caches.open('c')).put('/x', new Response(mark('cacheapi')));
    const file = await (await navigator.storage.getDirectory()).getFileHandle('f', { create: true });
    const out = await file.createWritable();
    await out.write(mark('opfs'));
    await out.close();
    await (await fetch('/api')).text();
    await navigator.serviceWorker.register('/sw.js');
    await navigator.serviceWorker.ready;
    // A database in a file of its own, as web apps with SQLite have it: by a worker, through a handle that writes at once.
    const worker = new Worker('/worker.js');
    await new Promise(done => { worker.onmessage = done; });
    document.title = 'done stored';
})().catch(e => { document.title = 'done with ' + e; });
</script>)";

constexpr auto WorkerScript = R"((async () =>
{
    const file = await (await navigator.storage.getDirectory()).getFileHandle('g', { create: true });
    const handle = await file.createSyncAccessHandle();
    handle.write(new TextEncoder().encode('MARK-opfsworker-7f3a91'), { at: 5000 });
    handle.flush();
    handle.close();
    postMessage('');
})();)";

constexpr auto ServiceWorkerScript = "oninstall = e => e.waitUntil(caches.open('sw').then(c => c.put('/y', new Response('MARK-workercache-7f3a91'))));";

/** What comes back of it, in the title. `{jar}`: the cookies that came with the request. */
constexpr auto CheckPage = R"(<title>c</title><script>
(async () =>
{
    let there = '{jar} ' + localStorage.getItem('token') + ' ';
    const read = key => new Promise(done =>
    {
        const r = indexedDB.open('db', 1);
        r.onupgradeneeded = () => r.result.createObjectStore('s');
        r.onerror = () => done('no database');
        r.onsuccess = () => { const g = r.result.transaction('s').objectStore('s').get(key); g.onsuccess = () => done(g.result); g.onerror = () => done('nothing'); };
    });
    there += await read('k') + ' ';
    const blob = await read('b');
    there += (blob && blob.text ? await blob.text().catch(e => 'no blob') : 'no blob') + ' ';
    there += await caches.match('/x').then(r => r && r.text()) + ' ';
    there += await caches.match('/y').then(r => r && r.text()) + ' ';
    const text = async (name, from) => (await (await (await navigator.storage.getDirectory()).getFileHandle(name)).getFile()).slice(from).text();
    there += await text('f', 0).catch(e => 'no file') + ' ' + await text('g', 5000).catch(e => 'no file');
    document.title = 'done ' + [...new Set([...there.matchAll(/MARK-([a-z]+)-7f3a91/g)].map(m => m[1]))].sort().join(' ');
})().catch(e => { document.title = 'done with ' + e; });
</script>)";

const QString Everything = u"done blob cacheapi cookie indexeddb jscookie localstorage opfs opfsworker workercache"_s;

/** Writes everywhere at once until it is ended. */
constexpr auto HeavyPage = R"(<title>h</title><script>
(async () =>
{
    await fetch('/begun');
    const db = await new Promise(done =>
    {
        const r = indexedDB.open('heavy', 1);
        r.onupgradeneeded = () => r.result.createObjectStore('s');
        r.onsuccess = () => done(r.result);
    });
    const cache = await caches.open('heavy');
    for (let round = 0; ; ++round)
    {
        for (let i = 0; i < 100; ++i) { localStorage.setItem('k' + (round * 100 + i) % 3000, 'v'.repeat(200) + i); }
        await new Promise(done =>
        {
            const t = db.transaction('s', 'readwrite', { durability: round % 2 ? 'strict' : 'relaxed' });
            for (let i = 0; i < 100; ++i) { t.objectStore('s').put({ a: 'x'.repeat(1000) + i }, (round * 100 + i) % 5000); }
            t.oncomplete = done;
        });
        await cache.put('/h' + round % 50, new Response('y'.repeat(100000)));
        document.cookie = 'round=' + round + '; max-age=864000';
        await fetch('/large?' + round % 40);
    }
})();
</script>)";

/** Counts in each kind of storage, and tells after each step how far it is. When it is opened, first how much of that is still there. */
constexpr auto CountPage = R"(<title>count</title><script>
(async () =>
{
    const db = await new Promise(done =>
    {
        const r = indexedDB.open('count', 1);
        r.onupgradeneeded = () => r.result.createObjectStore('s');
        r.onsuccess = () => done(r.result);
    });
    const stored = await new Promise(done => { const g = db.transaction('s').objectStore('s').get('n'); g.onsuccess = () => done(+(g.result || 0)); });
    const cookie = +(document.cookie.match(/n=([0-9]+)/) || [0, 0])[1];
    const local = +(localStorage.getItem('n') || 0);
    await fetch(`/found?${cookie}&${local}&${stored}`);
    for (let n = Math.max(cookie, local, stored) + 1; ; ++n)
    {
        document.cookie = 'n=' + n + '; max-age=864000';
        localStorage.setItem('n', n);
        for (let i = 0; i < 20; ++i) { localStorage.setItem('k' + (n * 20 + i) % 500, 'v'.repeat(300) + n); }
        await new Promise(done =>
        {
            const t = db.transaction('s', 'readwrite', { durability: 'strict' });
            t.objectStore('s').put(n, 'n');
            t.objectStore('s').put('x'.repeat(20000), n % 100);
            t.oncomplete = done;
        });
        await fetch('/at?' + n);
    }
})();
</script>)";

/** The app itself opens this one again and again, and tells what it has found. */
constexpr auto VisitPage = R"(<title>visit</title><script>
fetch('/told?' + encodeURIComponent('{jar}; there=' + localStorage.getItem('there'))).then(() => { localStorage.setItem('there', 'yes'); });
</script>signed in)";

class Site
{
public:
    Site()
    {
        m_server.listen(QHostAddress::LocalHost);
        QObject::connect(&m_server, &QTcpServer::pendingConnectionAvailable, &m_server, [this]
        {
            while (QTcpSocket* socket = m_server.nextPendingConnection())
            {
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { reply(*socket, socket->readAll()); });
            }
        });
    }
    quint16 port() const { return m_server.serverPort(); }
    /** As "localhost", because only there may a page over http keep everything. */
    QString url(const QString& path) const { return u"http://localhost:%1%2"_s.arg(m_server.serverPort()).arg(path); }

    bool hasBegun = false;                                  ///< The heavy page.
    int visits = 0;
    QStringList told;                                       ///< One for each visit: the cookies, and "there=yes" out of localStorage.
    QMap<QByteArray, int> at;                               ///< By site: how far its page has said it is, see CountPage.
    QMap<QByteArray, int> openings;
    QStringList missing;                                    ///< What was not there any more.

private:
    void reply(QTcpSocket& socket, const QByteArray& request)
    {
        static const QRegularExpression cookies(u"\r\nCookie: ([^\r]*)"_s);
        const QByteArray path = request.split(' ').value(1);
        const QByteArray jar = cookies.match(QString::fromLatin1(request)).captured(1).toLatin1();
        const QByteArray site = request.mid(request.indexOf("\r\nHost: ") + 8).split(':').first();
        QByteArray head = "Content-Type: text/html\r\nCache-Control: no-store\r\n";
        QByteArray body = "ok";
        if (path == "/store")
        {
            body = StorePage;
            head += "Set-Cookie: sid=MARK-cookie-7f3a91; Max-Age=864000; HttpOnly; Path=/\r\n";
        }
        else if (path == "/check") { body = QByteArray(CheckPage).replace("{jar}", jar); }
        else if (path == "/worker.js") { body = WorkerScript; head.replace("html", "javascript"); }
        else if (path == "/sw.js") { body = ServiceWorkerScript; head.replace("html", "javascript"); }
        else if (path == "/api") { body = "MARK-httpcache-7f3a91"; head = "Content-Type: text/plain\r\nCache-Control: max-age=3600\r\n"; }
        else if (path == "/heavy") { body = HeavyPage; }
        else if (path == "/begun") { hasBegun = true; }
        else if (path == "/count") { body = CountPage; }
        else if (path.startsWith("/at?")) { at[site] = path.mid(4).toInt(); }
        else if (path.startsWith("/found?"))
        {
            ++openings[site];
            const QList<QByteArray> found = path.mid(7).split('&');
            if (std::ranges::any_of(found, [&](const QByteArray& one) { return one.toInt() < at.value(site); }))
            {
                missing.append(QString::fromUtf8(site + " was at " + QByteArray::number(at.value(site)) + ", found " + path.mid(7)));
            }
        }
        else if (path.startsWith("/large")) { body = QByteArray(200000, 'z'); head = "Content-Type: text/plain\r\nCache-Control: max-age=3600\r\n"; }
        else if (path == "/visit")
        {
            body = QByteArray(VisitPage).replace("{jar}", jar);
            // Like a site that renews its sign-in with every visit. The last one is only written when the program ends.
            head += "Set-Cookie: visit=" + QByteArray::number(++visits) + "; Max-Age=864000; Path=/\r\n";
            if (!jar.contains("account=")) { head += "Set-Cookie: account=1; Max-Age=864000; HttpOnly; Path=/\r\n"; }
        }
        else if (path.startsWith("/told?")) { told.append(QString::fromUtf8(QByteArray::fromPercentEncoding(path.mid(6)))); }
        socket.write("HTTP/1.1 200 OK\r\n" + head + "Connection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket.disconnectFromHost();
    }

    QTcpServer m_server;
};

/** No to everything. */
class Delegate final : public WebViewDelegate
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

/** In a process of its own: opens the page, says its title once that is "done …", and ends like the app. `profiles` has to outlive
 *  QApplication, as in the app: the engine writes until then. */
int openPage(std::unique_ptr<ProfileFolder>& profiles, const QString& folder, const QString& address)
{
    profiles = std::make_unique<ProfileFolder>(folder);
    if (!profiles->isValid()) { std::printf("no folder\n"); return 1; }
    std::printf("helper %lld\n", static_cast<long long>(profiles->helper()));
    std::fflush(stdout);
    QString error;
    std::unique_ptr<Engine> engine = Engine::create({ .profileRoot = profiles->path(), .isMounted = profiles->helper() != 0 }, &error);
    if (!engine) { std::printf("no engine: %s\n", qPrintable(error)); return 1; }
    Delegate delegate;
    Service service;
    service.id = u"site"_s;
    service.name = service.id;
    std::unique_ptr<WebView> view = engine->createView(service, delegate);
    QWidget window;
    window.resize(640, 480);
    (new QVBoxLayout(&window))->addWidget(view->widget());
    window.show();
    view->load(QUrl(address));
    const bool isDone = QTest::qWaitFor([&] { return view->title().startsWith(u"done"_s); }, LoadMs);
    std::printf("%s\n", isDone ? qPrintable(view->title()) : "never done");
    std::fflush(stdout);
    bool isWritten = false;
    engine->writeSignIns([&] { isWritten = true; });
    if (!QTest::qWaitFor([&] { return isWritten; }, LoadMs)) { return 1; }
    view->widget()->setParent(nullptr);
    view.reset();
    engine.reset();
    return isDone ? 0 : 1;
}

/** In a process of its own: three apps that write all the time, and are put to sleep and woken at random, `times` in all. */
int sleepAndWake(std::unique_ptr<ProfileFolder>& profiles, const QString& folder, const QString& port, int times)
{
    profiles = std::make_unique<ProfileFolder>(folder);
    QString error;
    std::unique_ptr<Engine> engine = profiles->isValid() ? Engine::create({ profiles->path() }, &error) : nullptr;
    if (!engine) { return 1; }
    Delegate delegate;
    QWidget window;
    window.resize(640, 480);
    auto* const layout = new QVBoxLayout(&window);
    window.show();
    std::array<std::unique_ptr<WebView>, 3> views;
    for (int i = 0; i < times; ++i)
    {
        const int number = QRandomGenerator::global()->bounded(int(views.size()));
        std::unique_ptr<WebView>& view = views.at(std::size_t(number));
        Service service;
        service.id = u"app%1"_s.arg(number);
        service.name = service.id;
        if (view)
        {
            // As ServiceManager does it.
            view->widget()->setParent(nullptr);
            view.reset();
            engine->releaseProfile(service.id);
        }
        else
        {
            view = engine->createView(service, delegate);
            if (!view) { return 1; }
            layout->addWidget(view->widget());
            view->load(QUrl(u"http://%1.localhost:%2/count"_s.arg(service.id, port)));
        }
        QTest::qWait(QRandomGenerator::global()->bounded(4) == 0 ? 10 : QRandomGenerator::global()->bounded(1200));
    }
    for (std::unique_ptr<WebView>& view : views) { if (view) { view->widget()->setParent(nullptr); view.reset(); } }
    engine.reset();
    return 0;
}

// ------------------------------------------------------------------------------------------------------------ processes

struct Process
{
    qint64 pid = 0;
    qint64 parent = 0;
    QString name;

    /** Of the engine, with a page in it. The two that only make others stay as long as the program. */
    bool isPage() const
    {
        QFile line(u"/proc/%1/cmdline"_s.arg(pid));
        return line.open(QIODevice::ReadOnly) && line.readAll().contains("--type=renderer");
    }
};

/** Everything that runs, zombies excepted. */
QList<Process> processes()
{
    QList<Process> all;
    for (const QString& entry : QDir(u"/proc"_s).entryList({ u"[1-9]*"_s }, QDir::Dirs))
    {
        QFile file(u"/proc/%1/stat"_s.arg(entry));
        if (!file.open(QIODevice::ReadOnly)) { continue; }
        const QByteArray line = file.readAll();
        const qsizetype open = line.indexOf('(');
        const qsizetype close = line.lastIndexOf(')');
        const QList<QByteArray> rest = line.mid(close + 2).split(' ');
        if (open < 0 || close < 0 || rest.value(0) == "Z") { continue; }
        all.append({ entry.toLongLong(), rest.value(1).toLongLong(), QString::fromUtf8(line.mid(open + 1, close - open - 1)) });
    }
    return all;
}

/** Of `root`, the children's children included, `root` itself last. */
QList<Process> family(qint64 root)
{
    const QList<Process> all = processes();
    QList<Process> found;
    const std::function<void(qint64)> collect = [&](qint64 parent)
    {
        for (const Process& one : all) { if (one.parent == parent) { collect(one.pid); found.append(one); } }
    };
    collect(root);
    for (const Process& one : all) { if (one.pid == root) { found.append(one); } }
    return found;
}

bool isRunning(qint64 pid)
{
    for (const Process& one : processes()) { if (one.pid == pid) { return true; } }
    return false;
}

void end(qint64 pid, int signal)
{
    if (pid > 0) { ::kill(pid_t(pid), signal); }
}

// ----------------------------------------------------------------------------------------------------------- the disk

QStringList filesBelow(const QString& folder, const QRegularExpression& name)
{
    QStringList found;
    QDirIterator files(folder, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (files.hasNext())
    {
        const QString path = files.next();
        if (name.match(path).hasMatch()) { found.append(path); }
    }
    return found;
}

/** The kinds of storage whose mark can be read in some file, as bytes or as UTF-16. */
QStringList readableBelow(const QString& folder)
{
    QSet<QString> kinds;
    static const QRegularExpression mark(u"MARK-([a-z]+)-7f3a91"_s);
    for (const QString& path : filesBelow(folder, QRegularExpression(u"."_s)))
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) { continue; }
        const QByteArray bytes = file.readAll();
        for (int form = 0; form < 3; ++form)
        {
            QByteArray text = bytes;
            if (form > 0)
            {
                text.clear();
                for (qsizetype at = form - 1; at < bytes.size(); at += 2) { text.append(bytes.at(at)); }
            }
            for (const QRegularExpressionMatch& match : mark.globalMatch(QString::fromLatin1(text))) { kinds.insert(match.captured(1)); }
        }
    }
    QStringList list = kinds.values();
    list.sort();
    return list;
}

} // namespace

class TestEngineVault final : public QObject
{
    Q_OBJECT

private:
    /** Another program with a page. Its home is in the folder, so that nothing escapes the search. */
    struct Started
    {
        QProcess process;
        QByteArray output;

        qint64 helper()
        {
            output += process.readAllStandardOutput();
            static const QRegularExpression line(u"helper ([0-9]+)"_s);
            return line.match(QString::fromUtf8(output)).captured(1).toLongLong();
        }
    };

    QProcessEnvironment homeIn(const QString& folder) const
    {
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        for (const auto& [name, place] : { std::pair("HOME", "home"), std::pair("XDG_CONFIG_HOME", "home/config"), std::pair("XDG_DATA_HOME", "home/data"),
                                           std::pair("XDG_CACHE_HOME", "home/cache"), std::pair("XDG_STATE_HOME", "home/state"), std::pair("XDG_RUNTIME_DIR", "run"),
                                           std::pair("TMPDIR", "tmp") })
        {
            const QString path = folder + u'/' + QLatin1StringView(place);
            QDir().mkpath(path);
            QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            environment.insert(QLatin1StringView(name), path);
        }
        // No keyring, unless a test has one: the key goes to a file.
        environment.insert(u"DBUS_SESSION_BUS_ADDRESS"_s, m_hasKeyring ? qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS") : u"unix:path=/nowhere"_s);
        return environment;
    }

    /** `below`: the data folder of the page program, inside of ours. */
    void start(Started& page, const QString& path, bool isMounted = true, const QString& below = {})
    {
        QProcessEnvironment environment = homeIn(m_folder->path());
        environment.insert(u"COMMSHUB_TEST_MOUNT"_s, isMounted ? u"1"_s : u"0"_s);
        page.process.setProcessEnvironment(environment);
        page.process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        QDir().mkpath(m_folder->filePath(below));
        startSelf(page.process, { PageSwitch, m_folder->filePath(below), m_site->url(path) });
    }

    /** The title it came to. */
    QString visit(const QString& path, bool isMounted = true, const QString& below = {})
    {
        Started page;
        start(page, path, isMounted, below);
        if (!QTest::qWaitFor([&] { return page.process.state() == QProcess::NotRunning; }, 2 * LoadMs)) { return u"does not end"_s; }
        page.helper();
        const QStringList lines = QString::fromUtf8(page.output).trimmed().split(u'\n');
        return page.process.exitStatus() == QProcess::NormalExit ? lines.last() : u"crashed"_s;
    }

    /** As the switch in the settings does it, in the surroundings of the app itself. */
    bool turnOn() const
    {
        QProcess program;
        program.setProcessEnvironment(homeIn(m_folder->path()));
        program.setProcessChannelMode(QProcess::ForwardedChannels);
        startSelf(program, { EncryptSwitch, m_folder->filePath(u"hub"_s) });
        return program.waitForFinished(LoadMs) && program.exitStatus() == QProcess::NormalExit && program.exitCode() == 0;
    }

    /** The app itself, with one app of its own that shows m_page. Encrypted, unless a test wants it as it is for everybody at first. */
    void startHub(QProcess& hub, QProcess::ProcessChannelMode channels = QProcess::ForwardedChannels,
                  const QString& program = QCoreApplication::applicationDirPath() + u"/comms-hub"_s)
    {
        const QString data = m_folder->filePath(u"hub"_s);
        if (!QFile::exists(data + u"/hub-config.json"_s))
        {
            QDir().mkpath(data);
            ConfigStore store(data, {});
            store.load();
            store.update([this](HubConfig& config)
            {
                for (Service& service : config.services) { service.enabled = false; }
                Service own;
                own.id = u"site"_s;
                own.name = u"Site"_s;
                own.url = QUrl(m_site->url(m_page));
                own.icon = u"builtin:globe"_s;
                own.enabled = true;
                config.services.append(own);
                config.settings.activeServiceId = own.id;
                config.settings.closeToTray = false;
            });
            store.flush();
            if (m_isEncrypted) { QVERIFY(turnOn()); }
        }
        QProcessEnvironment environment = homeIn(m_folder->path());
        if (m_canFreeze)
        {
            environment.insert(u"LD_PRELOAD"_s, QCoreApplication::applicationDirPath() + u"/libfreeze_on_signal.so"_s);
            environment.insert(u"ASAN_OPTIONS"_s, environment.value(u"ASAN_OPTIONS"_s) + u":verify_asan_link_order=0"_s);
        }
        hub.setProcessEnvironment(environment);
        hub.setProcessChannelMode(channels);
        hub.setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession); // For Ctrl+C: a group that this test is not in.
        startHelper(hub, program, { u"--profile-dir"_s, data });
    }

    static QFileInfoList shownIn(const QString& folder)
    {
        return QDir(folder + u"/run/comms-hub-native"_s).entryInfoList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
    }
    static bool unmount(const QString& place)
    {
        QProcess program;
        program.start(u"fusermount3"_s, { u"-u"_s, u"-z"_s, place });
        return program.waitForFinished(10000) && program.exitStatus() == QProcess::NormalExit && program.exitCode() == 0;
    }

    static qint64 helperOf(qint64 hub)
    {
        for (const Process& one : family(hub)) { if (one.name == u"comms-hub-vault"_s) { return one.pid; } }
        return 0;
    }

    bool waitForVisit(int number) { return QTest::qWaitFor([&] { return m_site->told.size() >= number; }, LoadMs); }

    /** Ends the app the usual way and starts it again: what the last visit has given it has to be there. */
    void expectLastVisit()
    {
        const int before = m_site->visits;
        QProcess hub;
        startHub(hub);
        QVERIFY(waitForVisit(int(m_site->told.size()) + 1));
        const QString told = m_site->told.last();
        QVERIFY2(told.contains(u"account=1"_s) && told.contains(u"there=yes"_s), qPrintable(told));
        QVERIFY2(told.contains(u"visit=%1"_s.arg(before)), qPrintable(told));
        hub.terminate();
        QVERIFY(QTest::qWaitFor([&] { return hub.state() == QProcess::NotRunning; }, LoadMs));
        QCOMPARE(hub.exitStatus(), QProcess::NormalExit);
    }

    /** Signed in, and the app has ended. */
    void signIn()
    {
        QProcess hub;
        startHub(hub);
        QVERIFY(waitForVisit(int(m_site->told.size()) + 1));
        QTest::qWait(500);                                  // For the localStorage of the page.
        hub.terminate();
        QVERIFY(QTest::qWaitFor([&] { return hub.state() == QProcess::NotRunning; }, LoadMs));
        QCOMPARE(hub.exitCode(), 0);
        expectLastVisit();
    }

    /** No page opens, and the program says why. */
    void expectQuestion(const QString& why)
    {
        const qsizetype told = m_site->told.size();
        QProcess hub;
        startHub(hub, QProcess::MergedChannels);
        QByteArray output;
        QTRY_VERIFY2_WITH_TIMEOUT((output += hub.readAll()).contains("Your apps' data can't be opened."), output.constData(), LoadMs);
        QVERIFY2(output.contains(why.toUtf8()), output.constData());
        QTest::qWait(1000);
        QCOMPARE(m_site->told.size(), told);
        QCOMPARE(helperOf(hub.processId()), 0);
        hub.terminate();
        QTRY_COMPARE_WITH_TIMEOUT(hub.state(), QProcess::NotRunning, LoadMs);
    }

    std::unique_ptr<QTemporaryDir> m_folder;
    std::unique_ptr<Site> m_site;
    bool m_hasKeyring = false;
    bool m_isEncrypted = true;
    bool m_canFreeze = false;                               ///< On SIGUSR1, see freeze_on_signal.cpp.
    QString m_page;

private slots:
    void initTestCase()
    {
        if (::geteuid() == 0) { QSKIP("The engine keeps its sandbox, so it does not run as root."); }
        qputenv("COMMSHUB_TEST_MOUNT", "1");
        if (!ProfileFolder::isPossible()) { QSKIP("This system has no fuse3."); }
    }
    void init()
    {
        m_folder = std::make_unique<QTemporaryDir>();
        m_site = std::make_unique<Site>();
        m_hasKeyring = false;
        m_isEncrypted = true;
        m_canFreeze = false;
        m_page = u"/visit"_s;
    }
    void cleanup()
    {
        const QString folder = m_folder->path();
        m_folder->setAutoRemove(false);                     // Not before a mount that was left behind has gone.
        m_folder.reset();
        for (const QFileInfo& left : shownIn(folder)) { unmount(left.filePath()); } // Of a helper that was killed last.
        // Whatever a test has left half done holds the folder for a moment longer.
        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(folder) || QDir(folder).removeRecursively(), 15000);
    }

    void nothingIsReadableAndAllIsThere()
    {
        // First without: a search that finds nothing there proves nothing.
        QCOMPARE(visit(u"/store"_s, false), u"done stored"_s);
        QCOMPARE(visit(u"/check"_s, false), Everything);
        const QStringList readable = readableBelow(m_folder->path());
        qInfo("In the clear: %s", qPrintable(readable.join(u' ')));
        for (const QString& kind : { u"blob"_s, u"cacheapi"_s, u"cookie"_s, u"httpcache"_s, u"indexeddb"_s, u"jscookie"_s, u"localstorage"_s, u"opfs"_s,
                                     u"opfsworker"_s, u"workercache"_s })
        {
            QVERIFY2(readable.contains(kind), qPrintable(kind));
        }

        m_folder = std::make_unique<QTemporaryDir>();
        QCOMPARE(visit(u"/store"_s), u"done stored"_s);
        QCOMPARE(readableBelow(m_folder->path()), QStringList());
        QCOMPARE(visit(u"/check"_s), Everything);
        QCOMPARE(readableBelow(m_folder->path()), QStringList());
        QVERIFY(!filesBelow(m_folder->path(), QRegularExpression(u"/vault/profiles/site/data/Cookies$"_s)).isEmpty());
    }

    void losesTheBeginningOfAFile_data()
    {
        QTest::addColumn<QString>("name");
        QTest::newRow("cookies") << u"/data/Cookies$"_s;
        QTest::newRow("the database") << u"/IndexedDB/.*/CURRENT$"_s;
        QTest::newRow("the list of the database") << u"/IndexedDB/.*/MANIFEST-[0-9]+$"_s;
        QTest::newRow("localStorage") << u"/Local Storage/leveldb/CURRENT$"_s;
        QTest::newRow("the log of localStorage") << u"/Local Storage/leveldb/[0-9]+[.]log$"_s;
        QTest::newRow("settings of the engine") << u"/data/[^/]*(Preferences|Local State|user_prefs[^/]*)$"_s;
        QTest::newRow("all of them") << u"/data/.*"_s;
    }
    void losesTheBeginningOfAFile()
    {
        // As after a power cut on some file systems: the file has its length, and zeros where it said how it is encrypted.
        QFETCH(const QString, name);
        QCOMPARE(visit(u"/store"_s), u"done stored"_s);
        const QStringList files = filesBelow(m_folder->filePath(u"vault/profiles/site"_s), QRegularExpression(name));
        QVERIFY(!files.isEmpty());
        for (const QString& path : files)
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QCOMPARE(file.write(QByteArray(std::min<qint64>(4096, file.size()), '\0')), std::min<qint64>(4096, file.size()));
        }
        const QString found = visit(u"/check"_s);
        qInfo("Left: %s", qPrintable(found));
        QVERIFY2(found.startsWith(u"done"_s), qPrintable(found));
        QCOMPARE(visit(u"/store"_s), u"done stored"_s);
        QCOMPARE(visit(u"/check"_s), Everything);
    }

    void losesNothingToAKill_data()
    {
        QTest::addColumn<bool>("browser");
        QTest::addColumn<bool>("helper");
        QTest::newRow("the browser") << true << false;
        QTest::newRow("the helper") << false << true;
        QTest::newRow("both") << true << true;
    }
    void losesNothingToAKill()
    {
        QFETCH(const bool, browser);
        QFETCH(const bool, helper);
        const int rounds = qEnvironmentVariableIntegerValue("COMMSHUB_TEST_KILLS").value_or(2);
        int lost = 0;
        for (int round = 0; round < rounds; ++round)
        {
            // A new profile each time. Chromium itself throws a database away now and then if it is killed again and again, without any
            // mount as well: a kill between the two halves of a record in its log, and the next start goes on writing behind the first half.
            cleanup();
            init();
            QCOMPARE(visit(u"/store"_s), u"done stored"_s);
            Started page;
            m_site->hasBegun = false;
            start(page, u"/heavy"_s);
            QTRY_VERIFY_WITH_TIMEOUT(m_site->hasBegun && page.helper() > 0, LoadMs);
            QTest::qWait(QRandomGenerator::global()->bounded(1600));
            if (helper) { end(page.helper(), SIGKILL); }
            if (helper && !browser) { QTest::qWait(500); }
            end(page.process.processId(), SIGKILL);
            QTRY_COMPARE_WITH_TIMEOUT(page.process.state(), QProcess::NotRunning, LoadMs);
            const QString found = visit(u"/check"_s);
            if (found == Everything) { continue; }
            ++lost;
            qWarning("Round %d left only: %s", round, qPrintable(found));
        }
        qInfo("%d of %d kills lost something.", lost, rounds);
        QCOMPARE(lost, 0);
    }

    void sleepsAndWakesWhileItWrites()
    {
        const int times = qEnvironmentVariableIntegerValue("COMMSHUB_TEST_SLEEPS").value_or(15);
        for (int start = 0; start < 2; ++start)
        {
            QProcess program;
            program.setProcessEnvironment(homeIn(m_folder->path()));
            program.setProcessChannelMode(QProcess::ForwardedChannels);
            startSelf(program, { SleepSwitch, m_folder->path(), QString::number(m_site->port()), QString::number(times) });
            QTRY_COMPARE_WITH_TIMEOUT(program.state(), QProcess::NotRunning, LoadMs + times * 3000);
            QCOMPARE(program.exitStatus(), QProcess::NormalExit);
            QCOMPARE(program.exitCode(), 0);
        }
        const QList<int> openings = m_site->openings.values();
        qInfo("Opened %d times, and written %d times.", std::accumulate(openings.begin(), openings.end(), 0),
              std::accumulate(m_site->at.cbegin(), m_site->at.cend(), 0));
        QVERIFY(!openings.isEmpty());
        QVERIFY2(m_site->missing.isEmpty(), qPrintable(m_site->missing.join(u'\n')));
        QCOMPARE(readableBelow(m_folder->path()), QStringList());
    }

    void allEndAtOnce_data()
    {
        QTest::addColumn<bool>("isKeyboard");
        QTest::newRow("the session ends") << false;
        QTest::newRow("Ctrl+C") << true;
    }
    void allEndAtOnce()
    {
        QFETCH(const bool, isKeyboard);
        signIn();
        QProcess hub;
        startHub(hub);
        QVERIFY(waitForVisit(int(m_site->told.size()) + 1));
        const qint64 helper = helperOf(hub.processId());
        QVERIFY(helper > 0);
        if (isKeyboard) { ::kill(-pid_t(hub.processId()), SIGINT); }
        else { for (const Process& one : family(hub.processId())) { end(one.pid, SIGTERM); } }
        QTRY_COMPARE_WITH_TIMEOUT(hub.state(), QProcess::NotRunning, LoadMs);
        QCOMPARE(hub.exitStatus(), QProcess::NormalExit);
        expectLastVisit();
        QVERIFY(!isRunning(helper));
    }

    void startsAgainAtOnceAfterAKill_data()
    {
        QTest::addColumn<bool>("helperToo");
        QTest::newRow("the program") << false;
        QTest::newRow("the helper as well, and the folder is left behind") << true;
    }
    void startsAgainAtOnceAfterAKill()
    {
        QFETCH(const bool, helperToo);
        signIn();
        for (int round = 0; round < 3; ++round)
        {
            QProcess hub;
            startHub(hub);
            QVERIFY(waitForVisit(int(m_site->told.size()) + 1));
            QVERIFY2(m_site->told.last().contains(u"account=1"_s) && m_site->told.last().contains(u"there=yes"_s), qPrintable(m_site->told.last()));
            if (helperToo) { end(helperOf(hub.processId()), SIGKILL); }
            hub.kill();
            QTRY_COMPARE_WITH_TIMEOUT(hub.state(), QProcess::NotRunning, LoadMs);
        }
    }

    void goesOnWhenTheFolderIsLost_data()
    {
        QTest::addColumn<bool>("isTakenAway");
        QTest::newRow("the helper is killed") << false;
        QTest::newRow("somebody unmounts it") << true;
    }
    void goesOnWhenTheFolderIsLost()
    {
        QFETCH(const bool, isTakenAway);
        signIn();
        QProcess hub;
        startHub(hub);
        QVERIFY(waitForVisit(int(m_site->told.size()) + 1));
        const auto lose = [&](qint64 helper)
        {
            if (!isTakenAway) { end(helper, SIGKILL); return; }
            const QFileInfoList shown = shownIn(m_folder->path());
            QCOMPARE(shown.size(), 1);
            QVERIFY(TestEngineVault::unmount(shown.first().filePath()));
        };
        QVERIFY(std::ranges::any_of(family(hub.processId()), &Process::isPage));
        // Once it starts itself again, in the same process, with a new helper and all that it had.
        const qint64 first = helperOf(hub.processId());
        QVERIFY(first > 0);
        const qsizetype told = m_site->told.size();
        lose(first);
        QVERIFY(waitForVisit(int(told) + 1));
        QCOMPARE(hub.state(), QProcess::Running);
        QVERIFY2(m_site->told.last().contains(u"account=1"_s) && m_site->told.last().contains(u"there=yes"_s), qPrintable(m_site->told.last()));
        const qint64 second = helperOf(hub.processId());
        QVERIFY(second > 0 && second != first);
        QVERIFY(!isRunning(first));
        // Twice within a minute is no accident any more. It says so, and no page is left that could lose anything.
        lose(second);
        QTRY_VERIFY_WITH_TIMEOUT(std::ranges::none_of(family(hub.processId()), &Process::isPage), LoadMs);
        QTest::qWait(3000);
        QCOMPARE(helperOf(hub.processId()), 0);
        QCOMPARE(m_site->told.size(), told + 1);
        QCOMPARE(hub.state(), QProcess::Running);
        hub.terminate();
        QTRY_COMPARE_WITH_TIMEOUT(hub.state(), QProcess::NotRunning, LoadMs);
    }

    /** Whoever is about to start itself again hears nothing, and at the end of a session nobody says it twice. */
    void endsWhenToldToWhileItStartsAgain()
    {
        signIn();
        for (const int waitMs : { 0, 40, 80, 120 })
        {
            QProcess hub;
            startHub(hub);
            QVERIFY(waitForVisit(int(m_site->told.size()) + 1));
            end(helperOf(hub.processId()), SIGKILL);
            QTest::qWait(waitMs);
            hub.terminate();
            QTRY_COMPARE_WITH_TIMEOUT(hub.state(), QProcess::NotRunning, LoadMs);
        }
    }

    void goesOnAfterAFreeze_data()
    {
        QTest::addColumn<bool>("isEncrypted");
        QTest::newRow("encrypted") << true;
        QTest::newRow("not encrypted") << false;
    }
    void goesOnAfterAFreeze()
    {
        QFETCH(const bool, isEncrypted);
        constexpr int BackMs = 90000;                       // Up to 28 s until it is sure, 11 for the last writes, and the start: 40 on an idle PC.
        m_isEncrypted = isEncrypted;
        m_canFreeze = true;
        m_page = u"/count"_s;
        QProcess hub;
        QByteArray said;
        connect(&hub, &QProcess::readyRead, &hub, [&] { const QByteArray more = hub.readAll(); said += more; std::fputs(more.constData(), stderr); });
        startHub(hub, QProcess::MergedChannels);
        const auto openings = [this] { return m_site->openings.value("localhost"); };
        const auto isAt = [this](int least) { return m_site->at.value("localhost") >= least; };
        QTRY_VERIFY_WITH_TIMEOUT(isAt(5), LoadMs);
        QTest::qWait(8000);                                 // Until what a page has kept is no longer written at once.
        const QList<Process> before = family(hub.processId());
        QCOMPARE(helperOf(hub.processId()) != 0, isEncrypted);

        end(hub.processId(), SIGUSR1);
        QElapsedTimer time;
        time.start();
        QProcess other;                                     // The user tries it himself. It takes this one for the program once that is back.
        if (isEncrypted) { QTest::qWait(5000); startHub(other); }
        QTRY_COMPARE_WITH_TIMEOUT(openings(), 2, BackMs);
        qInfo("Back after %lld ms.", time.elapsed());
        QVERIFY2(m_site->missing.isEmpty(), qPrintable(m_site->missing.join(u'\n')));
        QCOMPARE(said.count("has frozen"), 1);
        QCOMPARE(hub.state(), QProcess::Running);
        for (const Process& one : before) { QVERIFY2(one.pid == hub.processId() || !isRunning(one.pid), qPrintable(one.name)); }
        QFile lock(m_folder->filePath(u"hub/instance.lock"_s));
        QVERIFY(lock.open(QIODevice::ReadOnly));
        QCOMPARE(lock.readLine().trimmed().toLongLong(), hub.processId());
        if (isEncrypted)
        {
            QTRY_COMPARE_WITH_TIMEOUT(other.state(), QProcess::NotRunning, LoadMs);
            QCOMPARE(other.exitCode(), 0);
            QCOMPARE(readableBelow(m_folder->path()), QStringList());
        }
        else
        {
            // Twice within a minute: no third time, and it says why.
            end(hub.processId(), SIGUSR1);
            QTRY_VERIFY2_WITH_TIMEOUT(said.contains("It has stopped answering twice in a row."), said.constData(), BackMs);
            QTest::qWait(3000);
            QCOMPARE(openings(), 2);
            QVERIFY(std::ranges::none_of(family(hub.processId()), &Process::isPage));
        }
        hub.terminate();
        QTRY_COMPARE_WITH_TIMEOUT(hub.state(), QProcess::NotRunning, LoadMs);
        QCOMPARE(hub.exitStatus(), isEncrypted ? QProcess::NormalExit : QProcess::CrashExit); // The question ends with the signal.
    }

    void twoStartsAtOnce()
    {
        signIn();
        const qsizetype told = m_site->told.size();
        QProcess one;
        QProcess other;
        startHub(one);
        startHub(other);
        QVERIFY(waitForVisit(int(told) + 1));
        QTRY_VERIFY_WITH_TIMEOUT((one.state() == QProcess::NotRunning) != (other.state() == QProcess::NotRunning), LoadMs);
        QProcess& left = one.state() == QProcess::Running ? one : other;
        QCOMPARE((&left == &one ? other : one).exitCode(), 0);
        QTest::qWait(1000);
        QCOMPARE(m_site->told.size(), told + 1);
        QVERIFY(helperOf(left.processId()) > 0);
        left.terminate();
        QTRY_COMPARE_WITH_TIMEOUT(left.state(), QProcess::NotRunning, LoadMs);
        expectLastVisit();
    }

    /** The whole program and the real engine: off, on, off. */
    void onAndOff()
    {
        m_isEncrypted = false;
        const QString cookies = u"/site/data/Cookies"_s;
        const QString plain = m_folder->filePath(u"hub/profiles"_s);
        const QString vault = m_folder->filePath(u"hub/vault"_s);
        signIn();
        {
            QProcess hub;
            startHub(hub);
            QVERIFY(waitForVisit(int(m_site->told.size()) + 1));
            QCOMPARE(helperOf(hub.processId()), 0);
            hub.terminate();
            QTRY_COMPARE_WITH_TIMEOUT(hub.state(), QProcess::NotRunning, LoadMs);
        }
        QVERIFY(QFile::exists(plain + cookies) && !QFile::exists(vault) && !QFile::exists(m_folder->filePath(u"run/comms-hub-native"_s)));
        QCOMPARE(filesBelow(m_folder->path(), QRegularExpression(u"[.]key$"_s)), QStringList());

        QVERIFY(turnOn());
        expectLastVisit();
        QVERIFY(!QFile::exists(plain + cookies) && QFile::exists(vault + u"/profiles"_s + cookies));

        QVERIFY(VaultFiles(vault).setLeaving(VaultFiles::Leaving::Wanted));
        expectLastVisit();
        QVERIFY(QFile::exists(plain + cookies));
        // The vault goes behind the user's back. What there was no time for is done by the next start.
        if (QFile::exists(vault)) { expectLastVisit(); }
        QVERIFY(!QFile::exists(vault));
        QCOMPARE(filesBelow(m_folder->path(), QRegularExpression(u"[.]key$"_s)), QStringList());
        expectLastVisit();
        QVERIFY(QFile::exists(plain + cookies) && !QFile::exists(vault));
    }

    void takesOverWhatTheEngineHasLeft()
    {
        QCOMPARE(visit(u"/store"_s, false), u"done stored"_s);
        const QString plain = m_folder->filePath(u"profiles"_s);
        {
            const ProfileFolder profiles(m_folder->path());
            QVERIFY(profiles.isValid());
            TakeOver takeOver({ plain, profiles.path(), m_folder->filePath(u"vault/profiles"_s) }, [] { return true; });
            QCOMPARE(takeOver.waiting(), QStringList { u"site"_s });
            const TakeOver::Result result = takeOver.take(u"site"_s);
            QVERIFY2(result.outcome == TakeOver::Outcome::Done, qPrintable(result.why));
        }
        QVERIFY(QDir(plain).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
        QCOMPARE(readableBelow(m_folder->path()), QStringList());
        QCOMPARE(visit(u"/check"_s), Everything);
    }

    void keepsTheSignInsFromBefore_data()
    {
        QTest::addColumn<bool>("canBeTaken");
        QTest::newRow("taken over") << true;
        QTest::newRow("one that has to stay where it is") << false;
    }
    /** The whole program, for somebody who had it before there was a vault. */
    void keepsTheSignInsFromBefore()
    {
        QFETCH(const bool, canBeTaken);
        QCOMPARE(visit(u"/store"_s, false, u"hub"_s), u"done stored"_s);
        const QString cookies = m_folder->filePath(u"hub/profiles/site/data/Cookies"_s);
        QVERIFY(QFile::exists(cookies));
        if (!canBeTaken) { QVERIFY(QFile::link(m_folder->path(), m_folder->filePath(u"hub/profiles/site/data/elsewhere"_s))); }
        for (int start = 0; start < 2; ++start)
        {
            QProcess hub;
            startHub(hub);
            QVERIFY(waitForVisit(int(m_site->told.size()) + 1));
            QVERIFY2(m_site->told.last().contains(u"sid=MARK-cookie-7f3a91"_s), qPrintable(m_site->told.last()));
            hub.terminate();
            QTRY_COMPARE_WITH_TIMEOUT(hub.state(), QProcess::NotRunning, LoadMs);
            QCOMPARE(QFile::exists(cookies), !canBeTaken);
            QCOMPARE(QFile::exists(m_folder->filePath(u"hub/vault/profiles/site/data/Cookies"_s)), canBeTaken);
            QVERIFY(QFile::exists(m_folder->filePath(u"hub/vault/vault.json"_s)));
        }
    }

#ifdef COMMSHUB_DBUS
    /** The mount has gone before the engine was there. What is in its place is closed, and stays so: a page would sign in there in the clear. */
    void nobodyWritesWhereTheMountWas()
    {
        const QTemporaryDir folder;
        const QString root = folder.filePath(u"shown"_s);
        const auto owner = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
        QString error;
        QVERIFY(!Engine::create({ .profileRoot = root, .isMounted = true }, &error));
        QVERIFY(!error.isEmpty() && !QFileInfo::exists(root));
        QVERIFY(QDir().mkdir(root) && QFile::setPermissions(root, QFile::ReadOwner));
        QVERIFY(!Engine::create({ .profileRoot = root, .isMounted = true }, &error));
        QCOMPARE(QFileInfo(root).permissions() & owner, QFile::Permissions(QFile::ReadOwner));
    }

    /** Whatever becomes of it, no page opens without what was there, and once the keyring is as it was everything is there again. */
    void theKeyringComesAndGoes()
    {
        if (!QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"look"_s).isConnected()) { QSKIP("This system has no dbus-daemon."); }
        QDBusConnection::disconnectFromBus(u"look"_s);
        m_hasKeyring = true;
        PretendKeyring keyring;
        signIn();
        QCOMPARE(keyring.items.size(), 1);
        keyring.restart();                                  // It has proved itself, and from now on only it has the key.
        expectLastVisit();
        QVERIFY(filesBelow(m_folder->filePath(u"home/state"_s), QRegularExpression(u"[.]key$"_s)).isEmpty());

        qInfo("Locked, and the user opens it.");
        keyring.restart();
        keyring.lock();
        keyring.user = PretendKeyring::User::Opens;
        expectLastVisit();
        qInfo("Locked, and it stays so.");
        keyring.restart();
        keyring.lock();
        keyring.user = PretendKeyring::User::Refuses;
        expectQuestion(u"still locked"_s);
        qInfo("Another desktop.");
        keyring.end();
        expectQuestion(u"does not answer"_s);
        keyring.start();
        keyring.user = PretendKeyring::User::Opens;
        expectLastVisit();
        qInfo("Reset, and from the backup again.");
        const auto items = std::exchange(keyring.items, {});
        expectQuestion(u"does not have it any more"_s);
        QVERIFY(keyring.items.isEmpty());
        keyring.items = items;
        expectLastVisit();
        qInfo("It says nothing.");
        keyring.silentAt = u"*"_s;
        expectQuestion(u"does not answer"_s);
        keyring.silentAt.clear();
        keyring.restart();
        expectLastVisit();
    }
#endif

    /** A copy that has renewed itself may have to go back to a version that knows no vault, and to an engine that reads only older cookies. */
    void aNewVersionOnTrial()
    {
        const auto put = [this](const QString& name, const QByteArray& text)
        {
            QFile file(m_folder->filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
        };
        QVERIFY(QDir().mkpath(m_folder->filePath(u"program/bin"_s)));
        for (const QString& name : { u"comms-hub"_s, u"comms-hub-vault"_s })
        {
            const QByteArray from = QFile::encodeName(QCoreApplication::applicationDirPath() + u'/' + name);
            const QString to = m_folder->filePath(u"program/bin/"_s + name);
            QVERIFY(::link(from.constData(), QFile::encodeName(to).constData()) == 0 || QFile::copy(QFile::decodeName(from), to));
        }
        QVERIFY(put(u"program/bin/package.txt"_s, "archive\n"));
        QCOMPARE(visit(u"/store"_s, false, u"hub"_s), u"done stored"_s);
        const auto start = [&]
        {
            QProcess hub;
            startHub(hub, QProcess::ForwardedChannels, m_folder->filePath(u"program/bin/comms-hub"_s));
            QVERIFY(waitForVisit(int(m_site->told.size()) + 1));
            QVERIFY2(m_site->told.last().contains(u"sid=MARK-cookie-7f3a91"_s), qPrintable(m_site->told.last()));
            hub.terminate();
            QTRY_COMPARE_WITH_TIMEOUT(hub.state(), QProcess::NotRunning, LoadMs);
        };
        const QString plain = m_folder->filePath(u"hub/profiles/site/data/Cookies"_s);
        const QString encrypted = m_folder->filePath(u"hub/vault/profiles/site/data/Cookies"_s);

        QVERIFY(put(u"program/state.txt"_s, "current 9.0.0\nbefore 0.0.1\ntries 0\n"));
        start();
        QVERIFY(QFile::exists(plain) && QFile::exists(plain + u".0.0.1"_s) && !QFile::exists(encrypted));
        // It has shown that it runs.
        QVERIFY(put(u"program/state.txt"_s, "current 9.0.0\nbefore 0.0.1\n"));
        start();
        QVERIFY(!QFile::exists(plain) && QFile::exists(encrypted) && !QFile::exists(encrypted + u".0.0.1"_s));
        // The next one.
        QVERIFY(put(u"program/state.txt"_s, "current 9.0.1\nbefore 9.0.0\ntries 0\n"));
        start();
        QVERIFY(QFile::exists(encrypted + u".9.0.0"_s));
        QCOMPARE(readableBelow(m_folder->path()), QStringList());
    }
};

int main(int argc, char** argv)
{
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && !qEnvironmentVariableIsSet("DISPLAY")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
#ifdef COMMSHUB_DBUS
    QProcess bus;
    if (argc < 2 || (argv[1] != PageSwitch && argv[1] != SleepSwitch && argv[1] != EncryptSwitch))
    {
        // Nobody's real keyring: a bus of our own, or none. Before Qt asks for one.
        startHelper(bus, u"dbus-daemon"_s, { u"--session"_s, u"--nofork"_s, u"--print-address"_s });
        qputenv("DBUS_SESSION_BUS_ADDRESS", bus.waitForReadyRead(5000) ? bus.readLine().trimmed() : "unix:path=/nowhere"_ba);
    }
    const auto endBus = qScopeGuard([&bus] { bus.kill(); bus.waitForFinished(5000); });
#endif
    Engine::prepareProcess(argc, argv);
    std::unique_ptr<ProfileFolder> profiles;
    QApplication application(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    if (const qsizetype at = arguments.indexOf(SleepSwitch); at > 0)
    {
        return sleepAndWake(profiles, arguments.value(at + 1), arguments.value(at + 2), arguments.value(at + 3).toInt());
    }
    if (const qsizetype at = arguments.indexOf(PageSwitch); at > 0) { return openPage(profiles, arguments.value(at + 1), arguments.value(at + 2)); }
    if (const qsizetype at = arguments.indexOf(EncryptSwitch); at > 0)
    {
        const std::atomic<bool> never = false;
        return VaultKeeper(VaultPlaces::standard(arguments.value(at + 1)), never).makeNew().state == VaultAnswer::State::Open ? 0 : 1;
    }
    // Qt Test gives a function five minutes, and 40 kills need nearly that much on a good day.
    if (qEnvironmentVariableIsSet("COMMSHUB_TEST_KILLS") || qEnvironmentVariableIsSet("COMMSHUB_TEST_SLEEPS")) { qputenv("QTEST_FUNCTION_TIMEOUT", "3600000"); }
    TestEngineVault tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_engine_vault.moc"
