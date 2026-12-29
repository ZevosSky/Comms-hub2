/**
 * @file tst_app_mail.cpp
 * @brief The whole app with the real engine and stand-ins for mail providers: signing in, windows, counts and look-alikes.
 *
 * The stand-ins run on this machine under the providers' names. The engine is told so by its resolver, which knows no other
 * name at all: nothing leaves the machine. They prove the program's rules, not how the real sites behave.
 * Needs the real engine with its sandbox, so not root, and a display with a window manager.
 */
#include "app/HubApp.h"
#include "core/ConfigStore.h"
#include "engine/Engine.h"
#include "engine/WebView.h"
#include "ui/ThemeHost.h"

#include <QApplication>
#include <QDir>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;
using namespace hub;

namespace
{

constexpr int LoadMs = 15000;

/** Made for this test only: a certificate that nobody vouches for. */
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

/** Answers for every host the engine's resolver sends here, by host and path. */
class Stand
{
public:
    Stand()
    {
        QSslConfiguration tls = QSslConfiguration::defaultConfiguration();
        tls.setPrivateKey(QSslKey(TestKey, QSsl::Ec));
        tls.setLocalCertificate(QSslCertificate(TestCertificate));
        m_server.setSslConfiguration(tls);
        m_server.listen(QHostAddress::LocalHost);
        QObject::connect(&m_server, &QTcpServer::pendingConnectionAvailable, &m_server, [this]
        {
            while (QTcpSocket* socket = m_server.nextPendingConnection())
            {
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { reply(*socket); });
            }
        });
    }

    quint16 port() const { return m_server.serverPort(); }
    /** `press` runs at the first click anywhere in the page. Not at each: another one would begin a slow navigation anew. */
    void page(const QString& address, const QByteArray& title, const QByteArray& press = {})
    {
        m_answers.insert(address, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n\r\n<title>" + title
            + "</title><body style='height:90vh'><script>addEventListener('click', () => { " + press + " }, { once: true })</script>");
    }
    void redirect(const QString& address, const QByteArray& to) { m_answers.insert(address, "HTTP/1.1 302 Found\r\nLocation: " + to + "\r\n\r\n"); }
    void clear() { m_answers.clear(); }

private:
    void reply(QTcpSocket& socket)
    {
        const QList<QByteArray> lines = socket.readAll().split('\n');
        QByteArray host;
        for (const QByteArray& line : lines) { if (line.toLower().startsWith("host:")) { host = line.sliced(5).trimmed(); } }
        const QString address = QString::fromLatin1(host + lines.first().split(' ').value(1));
        socket.write(m_answers.value(address, "HTTP/1.1 404 Not Found\r\nContent-Type: text/html\r\n\r\n<title>missing</title>"));
        socket.disconnectFromHost();
    }

    QSslServer m_server;
    QHash<QString, QByteArray> m_answers;
};

} // namespace

class TestAppMail : public QObject
{
    Q_OBJECT

public:
    explicit TestAppMail(Stand& stand) : m_stand(stand) {}

private:
    /** The app with one app of the user's own, at `address`, on the screen, and what that has led to: a page at `host`. */
    void open(const QString& address, const QString& host)
    {
        m_folder = std::make_unique<QTemporaryDir>();
        {
            ConfigStore store(m_folder->path(), {});
            store.load();
            store.update([&](HubConfig& config)
            {
                for (Service& service : config.services) { service.enabled = false; }
                Service mail;
                mail.id = u"app-1"_s;
                mail.name = u"Mail"_s;
                mail.url = QUrl(address);
                mail.icon = u"builtin:globe"_s;
                config.services.append(mail);
                config.settings.activeServiceId = mail.id;
                config.settings.sidebarCollapsed = true;
            });
            store.flush();
        }
        QString error;
        std::unique_ptr<Engine> engine = Engine::create({ m_folder->filePath(u"profiles"_s) }, &error);
        QVERIFY2(engine, qPrintable(error));
        if (!engine->property("liveProfiles").isValid()) { QSKIP("Built without an engine."); }
        HubOptions options;
        options.dataFolder = m_folder->path();
        options.downloadFolder = m_folder->path();
        options.desktopIntegration = false;
        options.launch = [this](const QUrl& url) { m_launched.append(url); return true; };
        options.findProgram = [](const programs::Program&) { return std::optional<FoundProgram>(); };
        m_app = std::make_unique<HubApp>(std::move(options), std::move(engine));
        m_app->start();
        QTRY_VERIFY(page());
        QTRY_COMPARE_WITH_TIMEOUT(page()->url().host(), host, LoadMs);
    }

    WebView* page() const { return m_app->services().view(u"app-1"_s); }
    QString host() const { return page()->url().host(); }
    int unread() const { return m_app->snapshot().find(u"app-1"_s)->badge; }
    bool isSignedOut() const { return m_app->services().state(u"app-1"_s).signedOut; }

    /** Clicks in the page until `done`: the engine throws clicks away until a page has first been drawn. */
    bool clickUntil(const std::function<bool()>& done)
    {
        return QTest::qWaitFor([&]
        {
            QWidget* target = page()->widget();
            while (target->focusProxy()) { target = target->focusProxy(); }
            QTest::mouseClick(target, Qt::LeftButton, {}, target->rect().center());
            QTest::qWait(100);
            return done();
        }, LoadMs);
    }

    Stand& m_stand;
    std::unique_ptr<QTemporaryDir> m_folder;
    std::unique_ptr<HubApp> m_app;
    QList<QUrl> m_launched;

private slots:
    void initTestCase()
    {
#ifdef Q_OS_WIN
        QSKIP("Written for the Qt WebEngine engine: Edge would ask the real sites.");
#else
        if (geteuid() == 0) { QSKIP("The engine keeps its sandbox, so it does not run as root."); }
        if (QGuiApplication::platformName() == u"offscreen"_s) { QSKIP("Clicks need a display."); }
        // No site can ever have this name. So if it answers, the engine asks the stand-ins, and only then the tests may begin.
        // This has to be the first engine at all: the switches for the stand-ins are gone with it.
        m_stand.page(u"mail.invalid/"_s, "stand-in");
        open(u"https://mail.invalid/"_s, u"mail.invalid"_s);
        if (QTest::currentTestResolved()) { return; }
        QTRY_COMPARE_WITH_TIMEOUT(page()->title(), u"stand-in"_s, LoadMs);
        cleanup();
#endif
    }
    void init()
    {
        m_stand.clear();
        m_launched.clear();
    }
    void cleanup()
    {
        m_app.reset();
        if (m_folder) { QTRY_VERIFY(m_folder->remove()); }
    }
    void cleanupTestCase() { cleanup(); }                   // An app that is left would keep the program from ending.

    /** Yahoo's way: the mailbox sends whoever is signed out to another host, and that one sends them back. */
    void signsInByRedirect()
    {
        m_stand.redirect(u"mail.yahoo.com/"_s, "https://login.yahoo.com/config/login?done=mail");
        m_stand.page(u"login.yahoo.com/config/login?done=mail"_s, "(9 unread) - name@example.com - Yahoo Mail", "location = 'https://mail.yahoo.com/d/folders/1'");
        m_stand.page(u"mail.yahoo.com/d/folders/1"_s, "(16 unread) - name@example.com - Yahoo Mail",
                     "document.title = '(2 unread) - name@example.com - Yahoo Mail'; setTimeout(() => { document.title = '(5) Sale today - Yahoo Mail'; }, 1500)");
        open(u"https://mail.yahoo.com/"_s, u"login.yahoo.com"_s);
        QTRY_COMPARE_WITH_TIMEOUT(page()->title(), u"(9 unread) - name@example.com - Yahoo Mail"_s, LoadMs);
        QTRY_VERIFY(isSignedOut());                         // Said when the page has loaded.
        QCOMPARE(unread(), 0);
        QVERIFY(!m_app->snapshot().find(u"app-1"_s)->pageIsForeign);

        QVERIFY(clickUntil([&] { return host() == u"mail.yahoo.com"_s; }));
        QTRY_COMPARE_WITH_TIMEOUT(unread(), 16, LoadMs);
        QVERIFY(!isSignedOut());
        QVERIFY(clickUntil([&] { return unread() == 2; }));
        QTRY_COMPARE_WITH_TIMEOUT(unread(), 0, LoadMs);
        QCOMPARE(m_app->popupCount(u"app-1"_s), 0);
        QCOMPARE(m_launched, QList<QUrl>());
    }

    /** Fastmail signs in on its own host. Its page may write the title before it has the mailbox's address. */
    void countsAfterASignInWithinThePage_data()
    {
        QTest::addColumn<QByteArray>("press");
        QTest::newRow("title first") << QByteArray("document.title = '(3) Inbox - Fastmail'; history.pushState({}, '', '/mail/Inbox/')");
        QTest::newRow("address first") << QByteArray("history.pushState({}, '', '/mail/Inbox/'); document.title = '(3) Inbox - Fastmail'");
        QTest::newRow("a while between") << QByteArray("document.title = '(3) Inbox - Fastmail'; setTimeout(() => history.pushState({}, '', '/mail/Inbox/'), 700)");
    }
    void countsAfterASignInWithinThePage()
    {
        QFETCH(QByteArray, press);
        m_stand.redirect(u"app.fastmail.com/"_s, "https://app.fastmail.com/login/");
        m_stand.page(u"app.fastmail.com/login/"_s, "(8) Inbox - Fastmail", press);
        open(u"https://app.fastmail.com/"_s, u"app.fastmail.com"_s);
        QTRY_VERIFY_WITH_TIMEOUT(isSignedOut(), LoadMs);
        QCOMPARE(unread(), 0);                              // Whatever a sign-in page is called.
        QVERIFY(clickUntil([&] { return page()->url().path() == u"/mail/Inbox/"_s; }));
        QTRY_COMPARE(unread(), 3);
        QVERIFY(!isSignedOut());
    }

    /** The mailbox gives way to a page that is none. What it counted is not known any more, until it is back. */
    void countsNothingAwayFromTheMailbox_data()
    {
        QTest::addColumn<QString>("home");
        QTest::addColumn<QByteArray>("title");
        QTest::addColumn<QByteArray>("next");
        QTest::addColumn<bool>("isSignIn");
        const QByteArray proton("(3) Inbox | name@example.com | Proton Mail");
        const QByteArray yahoo("(3 unread) - name@example.com - Yahoo Mail");
        QTest::newRow("a sign-in page") << u"https://mail.proton.me/"_s << proton << QByteArray("https://account.proton.me/login") << true;
        QTest::newRow("its other address") << u"https://mail.proton.me/"_s << proton << QByteArray("https://account.proton.me/mail") << true;
        QTest::newRow("the settings") << u"https://mail.proton.me/"_s << proton << QByteArray("https://account.proton.me/u/0/mail/dashboard") << false;
        QTest::newRow("a page about cookies") << u"https://mail.yahoo.com/"_s << yahoo << QByteArray("https://consent.yahoo.com/v2/collectConsent") << false;
        QTest::newRow("a stranger's page") << u"https://mail.yahoo.com/"_s << yahoo << QByteArray("https://stranger.example/x") << false;
    }
    void countsNothingAwayFromTheMailbox()
    {
        QFETCH(QString, home);
        QFETCH(QByteArray, title);
        QFETCH(QByteArray, next);
        QFETCH(bool, isSignIn);
        const QUrl away(QString::fromLatin1(next));
        m_stand.page(QUrl(home).host() + u'/', title, "location = '" + next + "'");
        m_stand.page(away.host() + away.path(), "(9 unread) - name@example.com - Yahoo Mail");
        open(home, QUrl(home).host());
        QTRY_COMPARE_WITH_TIMEOUT(unread(), 3, LoadMs);
        QVERIFY(clickUntil([&] { return host() == away.host(); }));
        QTRY_COMPARE(page()->title(), u"(9 unread) - name@example.com - Yahoo Mail"_s);
        QTRY_COMPARE(isSignedOut(), isSignIn);
        QTRY_COMPARE(unread(), 0); // The program hears of the new page a moment after the page itself knows.
        page()->back();
        QTRY_COMPARE_WITH_TIMEOUT(unread(), 3, LoadMs);
        QVERIFY(!isSignedOut());
    }

    /** Proton's hosts open each other's windows; what strangers have stored there goes to the browser. */
    void signsInInItsOwnWindow()
    {
        m_stand.page(u"mail.proton.me/"_s, "Proton Mail", "window.open('https://account.proton.me/switch'); onmessage = (e) => { if (e.origin === 'https://account.proton.me') { document.title = '(3) Inbox | name@example.com | Proton Mail'; } }");
        m_stand.page(u"account.proton.me/switch"_s, "Sign in</title><script>setTimeout(() => { opener.postMessage('done', 'https://mail.proton.me'); close(); }, 700)</script><title>");
        open(u"https://mail.proton.me/"_s, u"mail.proton.me"_s);
        QCOMPARE(unread(), 0);
        QVERIFY(clickUntil([&] { return m_app->popupCount(u"app-1"_s) > 0; }));
        QTRY_COMPARE_WITH_TIMEOUT(unread(), 3, LoadMs);
        QTRY_COMPARE_WITH_TIMEOUT(m_app->popupCount(u"app-1"_s), 0, LoadMs);
        QCOMPARE(m_launched, QList<QUrl>());
    }

    void sendsStrangersPagesToTheBrowser_data()
    {
        QTest::addColumn<QString>("home");
        QTest::addColumn<QString>("link");
        QTest::newRow("a stranger's file") << u"https://mail.proton.me/"_s << u"https://drive.proton.me/urls/1"_s;
        QTest::newRow("a look-alike's sign-in") << u"https://mail.proton.me/"_s << u"https://account.proton.me.evil.example/"_s;
        QTest::newRow("a look-alike gets no windows") << u"https://mail.proton.me.evil.example/"_s << u"https://account.proton.me/switch"_s;
        QTest::newRow("a forwarder") << u"https://www.gmx.net/"_s << u"https://deref-gmx.net/x"_s;
    }
    void sendsStrangersPagesToTheBrowser()
    {
        QFETCH(QString, home);
        QFETCH(QString, link);
        m_stand.page(QUrl(home).host() + u'/', "Mail", "window.open('" + link.toLatin1() + "')");
        open(home, QUrl(home).host());
        QVERIFY(clickUntil([&] { return !m_launched.isEmpty(); }));
        QCOMPARE(m_launched.first(), QUrl(link));
        QCOMPARE(m_app->popupCount(u"app-1"_s), 0);
    }

    /** By way of a company's own sign-in page, whose titles count nothing and which gets nothing for being first. */
    void aCompanysSignInStaysAStranger()
    {
        m_stand.redirect(u"outlook.office.com/mail/"_s, "https://login.company.example/");
        m_stand.page(u"login.company.example/"_s, "(5) Sign in", "location = 'https://outlook.cloud.microsoft/mail/'");
        m_stand.page(u"outlook.cloud.microsoft/mail/"_s, "(7) Mail - Name - Outlook");
        open(u"https://outlook.office.com/mail/"_s, u"login.company.example"_s);
        QTRY_COMPARE_WITH_TIMEOUT(page()->title(), u"(5) Sign in"_s, LoadMs);
        QCOMPARE(unread(), 0);
        QVERIFY(m_app->snapshot().find(u"app-1"_s)->pageIsForeign);
        QCOMPARE(m_app->services().landingUrl(u"app-1"_s), QUrl());
        QVERIFY(clickUntil([&] { return host() == u"outlook.cloud.microsoft"_s; }));
        QTRY_COMPARE_WITH_TIMEOUT(page()->title(), u"(7) Mail - Name - Outlook"_s, LoadMs);
        QVERIFY(!m_app->snapshot().find(u"app-1"_s)->pageIsForeign);
        QCOMPARE(unread(), 0);
    }
};

int main(int argc, char** argv)
{
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && !qEnvironmentVariableIsSet("DISPLAY")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME")) { qputenv("QT_QPA_PLATFORMTHEME", "gnome"); } // As in the app.
    QTemporaryDir settings;                                 // Nothing may touch the user's own.
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(settings.path()));
    Engine::prepareProcess(argc, argv);
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    Stand stand;
    // Read when the engine starts, which is later than this.
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", qgetenv("QTWEBENGINE_CHROMIUM_FLAGS") + " --ignore-certificate-errors --host-resolver-rules=\"MAP *:443 127.0.0.1:"
        + QByteArray::number(stand.port()) + ", MAP * ~NOTFOUND\"");
    const ThemeHost look;
    TestAppMail test(stand);
    int result = 1;
    QTimer::singleShot(0, &app, [&]                         // Inside the event loop, as in the app.
    {
        result = QTest::qExec(&test, argc, argv);
        QCoreApplication::quit();
    });
    QApplication::exec();
    return result;
}
#include "tst_app_mail.moc"
