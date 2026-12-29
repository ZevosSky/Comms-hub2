/**
 * @file tst_core_url.cpp
 * @brief Address rules: service addresses, sites, new windows, external links and download names.
 */
#include "core/UrlPolicy.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

QUrl web(const QString& text)
{
    return QUrl(text);
}

Service service(const QString& id, const QString& address, bool builtIn = false)
{
    Service result;
    result.id = id;
    result.url = QUrl(address);
    result.builtIn = builtIn;
    return result;
}

QString encoded(const QUrl& url)
{
    return url.toString(QUrl::FullyEncoded);
}

} // namespace

class CoreUrlTest : public QObject
{
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }
    void serviceAddress_data();
    void serviceAddress();
    void refusedServiceAddress_data();
    void refusedServiceAddress();
    void serviceAddressSurvivesSaving();
    void webAndOrigin_data();
    void webAndOrigin();
    void site_data();
    void site();
    void sitesWithoutASuffixList();
    void sameSite_data();
    void sameSite();
    void aliasesBelongToBuiltIns();
    void signInPages();
    void ownership();
    void readyMadeApps();
    void readyMadeSignIn();
    void readyMadeWindows();
    void newWindow_data();
    void newWindow();
    void identityProviders_data();
    void identityProviders();
    void external_data();
    void external();
    void externalResult_data();
    void externalResult();
    void externalResultIsPlainText();
    void externalLengthLimit();
    void officeLinksOpenWebDocumentsOnly_data();
    void officeLinksOpenWebDocumentsOnly();
    void fileName_data();
    void fileName();
    void longFileNames();
};

void CoreUrlTest::serviceAddress_data()
{
    QTest::addColumn<QString>("typed");
    QTest::addColumn<QString>("expected");
    QTest::addColumn<bool>("insecure");

    QTest::newRow("bare host") << u"mail.google.com"_s << u"https://mail.google.com/"_s << false;
    QTest::newRow("padded") << u"  https://app.slack.com/client  "_s << u"https://app.slack.com/client"_s << false;
    QTest::newRow("host and port") << u"localhost:3000"_s << u"https://localhost:3000/"_s << false;
    QTest::newRow("dotted host and port") << u"chat.example.com:8443/x"_s << u"https://chat.example.com:8443/x"_s << false;
    QTest::newRow("http address") << u"http://127.0.0.1:5173"_s << u"http://127.0.0.1:5173/"_s << true;
    QTest::newRow("http") << u"http://example.com"_s << u"http://example.com/"_s << true;
    QTest::newRow("mixed case") << u"HTTPS://Mail.Example.COM/Path"_s << u"https://mail.example.com/Path"_s << false;
    QTest::newRow("default port") << u"https://example.com:443"_s << u"https://example.com/"_s << false;
    QTest::newRow("default http port") << u"http://example.com:80/a"_s << u"http://example.com/a"_s << true;
    QTest::newRow("fragment") << u"mail.google.com/mail/u/0/#inbox"_s << u"https://mail.google.com/mail/u/0/#inbox"_s << false;
    QTest::newRow("query") << u"https://example.com?a=1&b=2"_s << u"https://example.com/?a=1&b=2"_s << false;
    QTest::newRow("space in path") << u"example.com/my page"_s << u"https://example.com/my%20page"_s << false;
    QTest::newRow("international") << u"münchen.example/ä"_s << u"https://xn--mnchen-3ya.example/%C3%A4"_s << false;
    QTest::newRow("IPv6") << u"http://[::1]:8080"_s << u"http://[::1]:8080/"_s << true;
    QTest::newRow("at sign in path") << u"https://chat.example.com/@me"_s << u"https://chat.example.com/@me"_s << false;
}

void CoreUrlTest::serviceAddress()
{
    QFETCH(QString, typed);
    QFETCH(QString, expected);
    QFETCH(bool, insecure);

    const url::NormalizedAddress result = url::normalizeServiceAddress(typed);
    QCOMPARE(result.error, QString());
    QCOMPARE(encoded(result.url), expected);
    QCOMPARE(result.insecure, insecure);
}

void CoreUrlTest::refusedServiceAddress_data()
{
    QTest::addColumn<QString>("typed");
    QTest::addColumn<QString>("reason");

    const QString empty = u"Enter the app's"_s;
    const QString scheme = u"must start with https://"_s;
    const QString shape = u"doesn't look like"_s;
    const QString length = u"too long"_s;
    const QString login = u"user name and password"_s;
    QTest::newRow("empty") << QString() << empty;
    QTest::newRow("spaces") << u"   "_s << empty;
    QTest::newRow("javascript") << u"javascript:alert(1)"_s << scheme;
    QTest::newRow("mixed-case javascript") << u" JavaScript:alert(1)"_s << scheme;
    QTest::newRow("file") << u"file:///C:/x"_s << scheme;
    QTest::newRow("ftp") << u"ftp://example.com/"_s << scheme;
    QTest::newRow("mailto") << u"mailto:a@b.c"_s << scheme;
    QTest::newRow("data") << u"data:text/html,hi"_s << scheme;
    QTest::newRow("drive") << u"C:\\Windows\\x.exe"_s << scheme;
    QTest::newRow("no host") << u"https://"_s << shape;
    QTest::newRow("only a path") << u"https:///etc/passwd"_s << shape;
    QTest::newRow("no slashes") << u"https:example.com"_s << shape;
    QTest::newRow("space in host") << u"not a url"_s << shape;
    QTest::newRow("port too big") << u"example.com:99999"_s << shape;
    QTest::newRow("empty label") << u"https://a..example.com/"_s << shape;
    QTest::newRow("UNC path") << u"\\\\server\\share"_s << shape;
    // A browser reads this as evil.example, QUrl as accounts.google.com with a user name.
    QTest::newRow("backslash host") << u"https://evil.example\\@accounts.google.com/"_s << shape;
    QTest::newRow("backslashes") << u"https:\\\\example.com\\"_s << shape;
    // A browser drops the tab and the line break before it reads the address.
    QTest::newRow("line break") << u"https://exam\nple.com/"_s << shape;
    QTest::newRow("tab in path") << u"https://example.com/a\tb"_s << shape;
    QTest::newRow("bidi override in host") << u"https://exam\u202Eple.com/"_s << shape;
    QTest::newRow("IPv6 zone") << u"http://[fe80::1%25eth0]/"_s << shape;
    QTest::newRow("user") << u"https://accounts.google.com@evil.example/"_s << login;
    QTest::newRow("user and password") << u"https://user:secret@example.com/"_s << login;
    QTest::newRow("empty user") << u"https://@example.com/"_s << login;
    QTest::newRow("mail address") << u"someone@example.com"_s << login;
    QTest::newRow("too long") << QString(u"https://example.com/"_s + QString(2100, u'a')) << length;
    QTest::newRow("too long once encoded") << QString(u"https://example.com/"_s + QString(1500, u'ä')) << length;
}

void CoreUrlTest::refusedServiceAddress()
{
    QFETCH(QString, typed);
    QFETCH(QString, reason);

    const url::NormalizedAddress result = url::normalizeServiceAddress(typed);
    QVERIFY(result.url.isEmpty());
    QVERIFY(!result.insecure);
    QVERIFY2(result.error.contains(reason), qPrintable(result.error));
}

void CoreUrlTest::serviceAddressSurvivesSaving()
{
    for (const QString& typed : { u"mail.google.com/a b?c=\"d\"#'e'"_s, u"MÜNCHEN.example:443"_s, u"http://[::1]:80/%zz"_s })
    {
        const url::NormalizedAddress first = url::normalizeServiceAddress(typed);
        QVERIFY(first.error.isEmpty());
        const url::NormalizedAddress again = url::normalizeServiceAddress(encoded(first.url));
        QCOMPARE(encoded(again.url), encoded(first.url));
        QCOMPARE(again.url, first.url);
    }
}

void CoreUrlTest::webAndOrigin_data()
{
    QTest::addColumn<QUrl>("address");
    QTest::addColumn<QString>("origin"); // Empty: not a web address.

    QTest::newRow("port") << web(u"http://127.0.0.1:61136/x?y"_s) << u"http://127.0.0.1:61136"_s;
    QTest::newRow("default https port") << web(u"https://Example.com:443/"_s) << u"https://example.com"_s;
    QTest::newRow("default http port") << web(u"http://example.com:80/"_s) << u"http://example.com"_s;
    QTest::newRow("https on port 80") << web(u"https://example.com:80/"_s) << u"https://example.com:80"_s;
    QTest::newRow("IPv6") << web(u"https://[::1]:3000/"_s) << u"https://[::1]:3000"_s;
    QTest::newRow("international") << web(u"https://münchen.de/"_s) << u"https://xn--mnchen-3ya.de"_s;
    QTest::newRow("look-alike letters stay visible") << web(u"https://\u0430pple.com/"_s) << u"https://xn--pple-43d.com"_s;
    QTest::newRow("user name is not the host") << web(u"https://accounts.google.com@evil.example/"_s) << u"https://evil.example"_s;
    QTest::newRow("trailing dot is another origin") << web(u"https://example.com./"_s) << u"https://example.com."_s;
    QTest::newRow("file") << web(u"file:///C:/x"_s) << QString();
    QTest::newRow("no host") << web(u"https:///x"_s) << QString();
    QTest::newRow("blank") << web(u"about:blank"_s) << QString();
    QTest::newRow("opaque") << web(u"null"_s) << QString();
    QTest::newRow("blob") << web(u"blob:https://example.com/id"_s) << QString();
    QTest::newRow("empty") << QUrl() << QString();
    QTest::newRow("invalid") << web(u"https://exa mple.com/"_s) << QString();
    QTest::newRow("backslash before the host") << web(u"https://evil.example\\@example.com/"_s) << QString();
    QTest::newRow("websocket") << web(u"wss://example.com/"_s) << QString();
}

void CoreUrlTest::webAndOrigin()
{
    QFETCH(QUrl, address);
    QFETCH(QString, origin);
    QCOMPARE(url::originOf(address), origin);
    QCOMPARE(url::isWeb(address), !origin.isEmpty());
}

void CoreUrlTest::site_data()
{
    QTest::addColumn<QString>("host");
    QTest::addColumn<QString>("site");

    const auto row = [](const QString& host, const QString& site) { QTest::newRow(qPrintable(host)) << host << site; };
    row(u"WWW.Example.COM."_s, u"example.com"_s);
    row(u"a.b.c.example.com"_s, u"example.com"_s);
    row(u"chat.acme.com.pk"_s, u"acme.com.pk"_s);
    row(u"a.example.co.uk"_s, u"example.co.uk"_s);
    row(u"teams.cloud.microsoft"_s, u"cloud.microsoft"_s);
    row(u"foo_bar.example.com"_s, u"example.com"_s);
    // Private suffixes: every tenant is a site of its own.
    row(u"www.alice.github.io"_s, u"alice.github.io"_s);
    row(u"x.azurestaticapps.net"_s, u"x.azurestaticapps.net"_s);
    row(u"a.b.web.app"_s, u"b.web.app"_s);
    row(u"team.myshopify.com"_s, u"team.myshopify.com"_s);
    row(u"bucket.s3.amazonaws.com"_s, u"bucket.s3.amazonaws.com"_s);
    // A suffix is its own site.
    row(u"co.uk"_s, u"co.uk"_s);
    row(u"github.io"_s, u"github.io"_s);
    row(u"s3.amazonaws.com"_s, u"s3.amazonaws.com"_s);
    // Wildcard rules and their exceptions (*.ck, !www.ck, *.kawasaki.jp, !city.kawasaki.jp).
    row(u"shop.example.co.ck"_s, u"example.co.ck"_s);
    row(u"example.ck"_s, u"example.ck"_s);
    row(u"a.www.ck"_s, u"www.ck"_s);
    row(u"a.b.other.kawasaki.jp"_s, u"b.other.kawasaki.jp"_s);
    row(u"a.city.kawasaki.jp"_s, u"city.kawasaki.jp"_s);
    row(u"kawasaki.jp"_s, u"kawasaki.jp"_s);
    // An unknown top-level domain counts as a suffix.
    row(u"a.b.invalid"_s, u"b.invalid"_s);
    // Unicode and punycode are the same host, for names and for suffixes, whatever spelling QUrl prefers for them.
    row(u"www.münchen.de"_s, u"xn--mnchen-3ya.de"_s);
    row(u"www.xn--mnchen-3ya.de"_s, u"xn--mnchen-3ya.de"_s);
    row(u"a.b.公司.cn"_s, u"b.xn--55qx5d.cn"_s);
    row(u"a.b.xn--55qx5d.cn"_s, u"b.xn--55qx5d.cn"_s);
    row(u"a.b.個人.香港"_s, u"b.xn--gmqw5a.xn--j6w193g"_s);
    row(u"a.b.рф"_s, u"b.xn--p1ai"_s);
    row(u"a.xn--80ak6aa92e.com"_s, u"xn--80ak6aa92e.com"_s);
    // Not names.
    row(u"127.0.0.1"_s, u"127.0.0.1"_s);
    row(u"10.127.0.1"_s, u"10.127.0.1"_s);
    row(u"1.2.3.4.5"_s, u"1.2.3.4.5"_s);
    row(u"localhost"_s, u"localhost"_s);
    row(u"intranet"_s, u"intranet"_s);
    row(u"[::1]"_s, u"[::1]"_s);
    row(u"::1"_s, u"::1"_s);
    row(u"example.com.."_s, u"example.com."_s);
    row(u"a b.example.com"_s, u"a b.example.com"_s);
    QTest::newRow("empty") << QString() << QString();
    const QString endless = QString(u"a."_s).repeated(5000) + u"example.com"_s;
    QTest::newRow("far too long") << endless << endless;
}

void CoreUrlTest::site()
{
    QFETCH(QString, host);
    QFETCH(QString, site);
    QCOMPARE(url::siteOf(host), site);
}

void CoreUrlTest::sitesWithoutASuffixList()
{
    // A Linux Qt can read the list from a system file. With a useless one, "co.uk" must not become a site that every
    // British company shares. The list is read once per process, so a second process does the checking.
    static constexpr const char* marker = "COMMSHUB_TEST_USELESS_SUFFIX_LIST";
    if (!qEnvironmentVariableIsSet(marker))
    {
        const QTemporaryDir data;
        QVERIFY(QDir(data.path()).mkdir(u"publicsuffix"_s));
        QFile list(data.filePath(u"publicsuffix/public_suffix_list.dafsa"_s));
        QVERIFY(list.open(QIODevice::WriteOnly));
        // A valid list that holds only "a" and "aa".
        list.write(QByteArrayLiteral(".DAFSA@PSL_0   \n\x81\xE1\x02\x81\x82\x61\x81\x01"));
        list.close();

        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QString::fromLatin1(marker), u"1"_s);
        environment.insert(u"XDG_DATA_HOME"_s, data.path());
        QProcess child;
        child.setProcessEnvironment(environment);
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(), { u"sitesWithoutASuffixList"_s });
        QVERIFY(child.waitForFinished());
        const QByteArray output = child.readAll();
        QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, output.constData());
        if (output.contains("SKIP")) { QSKIP("This Qt only uses its built-in list."); }
        return;
    }

    if (url::siteOf(u"a.b.co.uk"_s) == "b.co.uk"_L1) { QSKIP("This Qt only uses its built-in list."); }
    QCOMPARE(url::siteOf(u"a.b.co.uk"_s), u"a.b.co.uk"_s);
    QVERIFY(!url::sameSite(web(u"https://alice.co.uk/"_s), web(u"https://bob.co.uk/"_s)));
    QVERIFY(!url::sameSite(web(u"https://mail.google.com/"_s), web(u"https://meet.google.com/"_s)));
    QVERIFY(url::sameSite(web(u"https://mail.google.com/a"_s), web(u"https://mail.google.com/b"_s)));
}

void CoreUrlTest::sameSite_data()
{
    QTest::addColumn<QUrl>("a");
    QTest::addColumn<QUrl>("b");
    QTest::addColumn<bool>("same");

    const auto row = [](const QString& a, const QString& b, bool same)
    {
        QTest::newRow(qPrintable(a + u' ' + b)) << web(a) << web(b) << same;
    };
    row(u"https://mail.google.com/mail/u/0/"_s, u"https://meet.google.com"_s, true);
    row(u"https://teams.microsoft.com/v2/"_s, u"https://login.microsoftonline.com"_s, false);
    row(u"https://discord.com/app"_s, u"https://evil.example"_s, false);
    row(u"https://discord.com/app"_s, u"https://discord.com.evil.example"_s, false);
    row(u"https://discord.com/app"_s, u"https://notdiscord.com"_s, false);
    row(u"http://127.0.0.1:5000/"_s, u"http://127.0.0.1:6000/x"_s, true);
    row(u"http://127.0.0.1:5000/"_s, u"http://localhost:5000/"_s, false);
    row(u"http://10.0.0.1/"_s, u"http://11.0.0.1/"_s, false);
    row(u"http://localhost:1/"_s, u"http://localhost:2/"_s, true);
    row(u"https://a.example.co.uk/"_s, u"https://b.example.co.uk/"_s, true);
    row(u"https://alice.co.uk/"_s, u"https://bob.co.uk/"_s, false);
    row(u"https://alice.github.io/"_s, u"https://bob.github.io/"_s, false);
    row(u"https://alice.github.io/"_s, u"https://github.io/"_s, false);
    row(u"https://x.azurestaticapps.net/"_s, u"https://y.azurestaticapps.net/"_s, false);
    row(u"https://x.web.app/"_s, u"https://y.web.app/"_s, false);
    row(u"https://a.com.pk/"_s, u"https://b.com.pk/"_s, false);
    row(u"https://chat.acme.com.pk/"_s, u"https://files.acme.com.pk/"_s, true);
    row(u"https://teams.cloud.microsoft/"_s, u"https://outlook.cloud.microsoft/"_s, true);
    row(u"https://example.com/"_s, u"http://example.com/"_s, false);
    row(u"https://example.com/"_s, u"https://EXAMPLE.com.:8443/"_s, true);
    row(u"https://[::1]:3000/"_s, u"https://[::1]:4000/"_s, true);
    row(u"https://[::1]/"_s, u"https://[::2]/"_s, false);
    row(u"https://google.com/"_s, u"https://google.com@evil.example/"_s, false);
    row(u"https://example.com/"_s, u"null"_s, false);
    row(u"https://example.com/"_s, u"file:///C:/x"_s, false);
    row(u"file:///C:/x"_s, u"file:///C:/x"_s, false);
    row(u"about:blank"_s, u"about:blank"_s, false);
    row(u"null"_s, u"null"_s, false);
    QTest::newRow("empty") << QUrl() << QUrl() << false;
}

void CoreUrlTest::sameSite()
{
    QFETCH(QUrl, a);
    QFETCH(QUrl, b);
    QFETCH(bool, same);
    QCOMPARE(url::sameSite(a, b), same);
    QCOMPARE(url::sameSite(b, a), same);
}

void CoreUrlTest::aliasesBelongToBuiltIns()
{
    const QList<QUrl> teams = url::siteAliases(service(u"teams"_s, u"https://teams.microsoft.com/v2/"_s, true));
    for (const QString& address : { u"https://teams.microsoft.com/"_s, u"https://teams.cloud.microsoft/"_s, u"https://teams.live.com/"_s })
    {
        QVERIFY(teams.contains(QUrl(address)));
    }
    const QList<QUrl> messenger = url::siteAliases(service(u"messenger"_s, u"https://www.facebook.com/messages/"_s, true));
    QVERIFY(messenger.contains(QUrl(u"https://www.messenger.com/"_s)));
    for (const QString& id : { u"gmail"_s, u"calendar"_s, u"tasks"_s, u"discord"_s, u"messenger"_s, u"slack"_s, u"teams"_s })
    {
        const QList<QUrl> aliases = url::siteAliases(service(id, u"https://example.com/"_s, true));
        QVERIFY(!aliases.isEmpty());
        QVERIFY(std::ranges::all_of(aliases, [](const QUrl& alias) { return url::isWeb(alias) && alias.scheme() == "https"_L1; }));
    }
    // A custom app gets a built-in's sites only by its address.
    QVERIFY(url::siteAliases(service(u"teams"_s, u"https://example.com/"_s, false)).isEmpty());
    QCOMPARE(url::siteAliases(service(u"app-1"_s, u"https://teams.live.com/v2/"_s, false)), teams);
    QVERIFY(url::siteAliases(service(u"custom"_s, u"https://example.com/"_s, true)).isEmpty());
}

void CoreUrlTest::signInPages()
{
    const Service gmail = service(u"gmail"_s, u"https://mail.google.com/mail/u/0/#inbox"_s, true);
    const Service calendar = service(u"calendar"_s, u"https://calendar.google.com/calendar/u/0/r"_s, true);
    const Service discord = service(u"discord"_s, u"https://discord.com/app"_s, true);
    const Service messenger = service(u"messenger"_s, u"https://www.facebook.com/messages/"_s, true);
    const Service slack = service(u"slack"_s, u"https://app.slack.com/client"_s, true);
    const Service teams = service(u"teams"_s, u"https://teams.microsoft.com/v2/"_s, true);
    const Service custom = service(u"c1"_s, u"https://chat.acme.example/"_s);
    const Service account = service(u"c2"_s, u"https://accounts.google.com/"_s);

    struct Case { const Service& app; const char* address; bool signedOut; };
    const Case cases[] {
        { gmail, "https://accounts.google.com/v3/signin/identifier?continue=https://mail.google.com/", true },
        { gmail, "https://workspace.google.com/intl/en-US/gmail/", true },
        { gmail, "https://mail.google.com/mail/u/0/#inbox", false },
        { gmail, "https://mail.google.com/login", false },
        { calendar, "https://accounts.google.com/ServiceLogin", true },
        { calendar, "https://calendar.google.com/calendar/u/0/r/week", false },
        { discord, "https://discord.com/login?redirect_to=%2Fapp", true },
        { discord, "https://discord.com/login/", true },
        { discord, "https://discord.com/channels/@me", false },
        { discord, "https://discord.com/login-help", false },
        { messenger, "https://www.facebook.com/login.php?next=x", true },
        { messenger, "https://www.facebook.com/messages/t/login", false },
        { slack, "https://slack.com/signin#/signin", true },
        { slack, "https://slack.com/workspace-signin", true },
        { slack, "https://app.slack.com/client/T1/C1", false },
        { teams, "https://login.microsoftonline.com/common/oauth2/v2.0/authorize", true },
        { teams, "https://teams.microsoft.com/v2/", false },
        { custom, "https://accounts.google.com/o/oauth2", true },
        { custom, "https://chat.acme.example/login", false }, // Not known, so never guessed.
        { account, "https://accounts.google.com/", false },
        // Look-alikes, plain http and things that are not pages.
        { discord, "https://discord.com.evil.example/login", false },
        { discord, "http://discord.com/login", false },
        { gmail, "https://accounts.google.com.evil.example/", false },
        { gmail, "about:blank", false },
        { gmail, "", false },
    };
    for (const Case& entry : cases)
    {
        const QUrl address(QString::fromLatin1(entry.address));
        QVERIFY2(url::isSignInPage(address, entry.app) == entry.signedOut, entry.address);
    }
}

void CoreUrlTest::ownership()
{
    const Service teams = service(u"teams"_s, u"https://teams.microsoft.com/v2/"_s, true);
    QVERIFY(url::isOwned(web(u"https://teams.microsoft.com"_s), teams, QUrl()));
    QVERIFY(url::isOwned(web(u"https://teams.cloud.microsoft/v2/"_s), teams, QUrl()));
    QVERIFY(url::isOwned(web(u"https://teams.live.com/v2/"_s), teams, QUrl()));
    QVERIFY(url::isOwned(web(u"https://emails.microsoft.com/frame"_s), teams, QUrl()));
    QVERIFY(!url::isOwned(web(u"https://statics.teams.cdn.office.net/frame"_s), teams, QUrl()));
    QVERIFY(!url::isOwned(web(u"https://unrelated.example/"_s), teams, web(u"https://teams.cloud.microsoft/v2/"_s)));
    QVERIFY(!url::isOwned(web(u"http://teams.microsoft.com/"_s), teams, QUrl()));
    QVERIFY(!url::isOwned(QUrl(), teams, QUrl()));
    QVERIFY(!url::isOwned(web(u"about:blank"_s), teams, web(u"about:blank"_s)));

    const Service custom = service(u"teams"_s, u"https://chat.acme.com.pk/"_s);
    QVERIFY(!url::isOwned(web(u"https://teams.cloud.microsoft/"_s), custom, QUrl()));
    QVERIFY(!url::isOwned(web(u"https://other-company.com.pk"_s), custom, QUrl()));
    QVERIFY(url::isOwned(web(u"https://sso.landing.example/"_s), custom, web(u"https://landing.example/home"_s)));
    // The user pointed a built-in at another address: both count.
    const Service moved = service(u"gmail"_s, u"https://mail.acme.example/"_s, true);
    QVERIFY(url::isOwned(web(u"https://mail.google.com/"_s), moved, QUrl()));
    QVERIFY(url::isOwned(web(u"https://mail.acme.example/"_s), moved, QUrl()));
}

/** What a ready-made app counts as its own, and what a page it was led to does not become. */
void CoreUrlTest::readyMadeApps()
{
    const Service work = service(u"app-1"_s, u"https://outlook.office.com/mail/"_s);
    const Service proton = service(u"app-2"_s, u"https://mail.proton.me/"_s);
    const Service yahoo = service(u"app-3"_s, u"https://mail.yahoo.com/"_s);
    const Service gmx = service(u"app-4"_s, u"https://www.gmx.net/"_s);
    const Service teams = service(u"app-5"_s, u"https://teams.microsoft.com/v2/"_s);
    const Service custom = service(u"app-6"_s, u"https://example.com/"_s);
    const Service gmail = service(u"app-7"_s, u"https://mail.google.com/mail/u/1/"_s);
    const Service texts = service(u"app-8"_s, u"https://messages.google.com/web/"_s);
    const QUrl moved = web(u"https://outlook.cloud.microsoft/mail/"_s);
    const QUrl company = web(u"https://login.company.example/adfs/ls/"_s);

    struct Case { const Service& app; const char* address; QUrl landing; bool own; };
    const Case cases[] {
        { work, "https://outlook.cloud.microsoft/mail/inbox", {}, true },
        { work, "https://outlook.office365.com/owa/", {}, true },
        { work, "https://outlook.office.com/calendar/", {}, true },
        { work, "https://forms.cloud.microsoft/r/1", {}, false },
        { work, "https://teams.cloud.microsoft/v2/", {}, false },
        { work, "https://forms.cloud.microsoft/r/1", moved, false },
        { work, "https://outlook.cloud.microsoft:8443/", {}, false },
        { work, "http://outlook.cloud.microsoft/", {}, false },
        { work, "about:blank", web(u"about:blank"_s), false },
        // Mail alone, and no other thing of the same company: strangers' files, forms and greeting cards among them.
        { work, "https://forms.office.com/r/1", {}, false },
        { work, "https://sway.office.com/x", {}, false },
        { proton, "https://mail.proton.me/u/0/inbox", {}, true },
        { proton, "https://mail.protonmail.com/", {}, true },
        { proton, "https://drive.proton.me/urls/1", {}, false },
        { proton, "https://docs.proton.me/doc", {}, false },
        { proton, "https://mail.proton.me:8443/", {}, false },
        { proton, "http://mail.proton.me/", {}, false },
        { yahoo, "https://mail.yahoo.com/d/folders/1", {}, true },
        { yahoo, "https://groups.yahoo.com/", {}, false },
        { yahoo, "https://mail.yahoo.co.jp/", {}, false },
        { gmx, "https://bap.navigator.gmx.net/mail?sid=1", {}, true },
        { gmx, "https://c.gmx.net/@1/x", {}, false },
        { texts, "https://messages.google.com/web/conversations/1", {}, true },
        { texts, "https://sites.google.com/view/x", {}, false },
        { texts, "https://docs.google.com/forms/d/x", {}, false },
        // Those that were there before keep their whole site, whoever typed them.
        { gmail, "https://meet.google.com/abc", {}, true },
        { teams, "https://teams.live.com/v2/", {}, true },
        { teams, "https://outlook.live.com/", {}, false },
        { custom, "https://teams.live.com/v2/", {}, false },
    };
    for (const Case& one : cases) { QVERIFY2(url::isOwned(web(QString::fromLatin1(one.address)), one.app, one.landing) == one.own, one.address); }

    struct Landing { const Service& app; const char* address; bool taken; };
    const Landing landings[] {
        { work, "https://outlook.cloud.microsoft/mail/", true },
        { work, "https://login.company.example/adfs/ls/", false },
        { work, "https://login.microsoftonline.com/common/", false },
        { work, "https://login.microsoft.com/common/", false },
        { work, "https://forms.cloud.microsoft/", false },
        { proton, "https://mail.proton.me/u/0/inbox", true },
        { proton, "https://account.proton.me/login", false },
        { proton, "https://account.proton.me/mail", false },
        { gmx, "https://navigator.gmx.net/mail", true },
        { yahoo, "https://consent.yahoo.example/", false },
        { texts, "https://messages.google.com/web/conversations", true },
        { texts, "https://messages.google.com/web/authentication", false },
        // Anywhere else as before: nobody knows where a stranger's app lives.
        { custom, "https://app.other.example/", true },
        { custom, "https://mail.proton.me/u/0/inbox", true },
        { custom, "http://example.com/", false },
        { custom, "https://accounts.google.com/", false },
        { custom, "about:blank", false },
    };
    for (const Landing& one : landings) { QVERIFY2(url::isLanding(QUrl(QString::fromLatin1(one.address)), one.app, {}) == one.taken, one.address); }

    // Behind an address that is not encrypted only its own site is taken: anybody on the network could have led on from there.
    const Service open = service(u"app-9"_s, u"http://chat.example.com/"_s);
    const Service router = service(u"app-10"_s, u"http://192.168.1.5:8000/"_s);
    const Service nas = service(u"app-11"_s, u"http://nas/"_s);
    struct OpenLanding { const Service& app; const char* openStep; const char* address; bool taken; };
    const OpenLanding behind[] {
        { open, "", "https://evil.example/", false },
        { open, "", "http://evil.example/", false },
        { open, "", "https://chat.example.com/", true },
        { open, "", "https://www.example.com/chat", true },
        { open, "", "http://chat.example.com/login", true },
        { open, "", "https://example.com.evil.example/", false },
        { router, "", "https://192.168.1.5:8443/", true },
        { router, "", "https://192.168.1.6/", false },
        { nas, "", "https://nas:5001/", true },
        { nas, "", "https://evil.example/", false },
        // The home address is encrypted, but the way from there was not.
        { custom, "http://www.example.com/", "https://evil.example/", false },
        { custom, "http://www.example.com/", "https://www.example.com/", true },
        { custom, "http://app.other.example/", "https://app.other.example/", true },
        { custom, "http://app.other.example/", "https://evil.example/", false },
        { custom, "http://app.other.example/", "http://app.other.example/", false },
    };
    for (const OpenLanding& one : behind)
    {
        QVERIFY2(url::isLanding(QUrl(QString::fromLatin1(one.address)), one.app, QUrl(QString::fromLatin1(one.openStep))) == one.taken, one.address);
    }
    // Even a landing from elsewhere gets nothing at a company's sign-in page.
    QVERIFY(!url::isOwned(company, work, moved));
    QVERIFY(!url::isOwned(company, work, web(u"https://www.company.example/"_s)));
}

void CoreUrlTest::readyMadeSignIn()
{
    const auto at = [](const QString& address) { return service(u"app-1"_s, address); };
    struct Case { const char* app; const char* address; bool signedOut; };
    const Case cases[] {
        { "https://mail.google.com/mail/", "https://workspace.google.com/intl/en-US/gmail/", true },
        { "https://outlook.live.com/mail/0/", "https://www.microsoft.com/en-us/microsoft-365/outlook/email-and-calendar", true },
        { "https://outlook.live.com/mail/0/", "https://www.microsoft.com/en-us/microsoft-365/word", false },
        { "https://outlook.live.com/mail/0/", "https://www.microsoft.com/", false },
        { "https://outlook.live.com/mail/0/", "https://login.microsoft.com/consumers/fido/get", true },
        { "https://outlook.live.com/mail/0/", "https://login.live.com/x", true },
        { "https://outlook.office.com/mail/", "https://login.microsoft.com/common/", true },
        { "https://outlook.office.com/mail/", "https://login.microsoftonline.com/common/", true },
        { "https://outlook.office.com/mail/", "https://www.microsoft.com/en-us/microsoft-365/outlook/", false },
        { "https://teams.microsoft.com/v2/", "https://login.microsoft.com/common/", false },
        { "https://mail.yahoo.com/", "https://login.yahoo.com/", true },
        { "https://mail.yahoo.com/", "https://login.yahoo.com/?done=https://mail.yahoo.com/", true },
        { "https://mail.yahoo.com/", "https://login.yahoo.com/config/login?x=y", true },
        { "https://mail.yahoo.com/", "https://login.yahoo.com/account/challenge/password", true },
        { "https://mail.yahoo.com/", "https://login.yahoo.com/account/security", false },
        { "https://mail.yahoo.com/", "https://login.yahoo.com/config/login-help", false },
        { "https://mail.yahoo.com/", "https://login.yahoo.com.evil.example/", false },
        { "https://mail.yahoo.com/", "http://login.yahoo.com/", false },
        { "https://mail.yahoo.com/", "https://login.aol.com/", false },
        { "https://mail.aol.com/", "https://login.aol.com/account/challenge/x", true },
        { "https://mail.proton.me/", "https://account.proton.me/login", true },
        { "https://mail.proton.me/", "https://account.proton.me/login/x", true },
        { "https://mail.proton.me/", "https://account.proton.me/login-help", false },
        { "https://mail.proton.me/", "https://account.proton.me/mail", true },
        { "https://mail.proton.me/", "https://account.proton.me/mail/", true },
        { "https://mail.proton.me/", "https://account.proton.me/mail?x=1#y", true },
        { "https://mail.proton.me/", "https://account.proton.me/mail/appearance", false }, // The settings.
        { "https://mail.proton.me/", "https://account.proton.me/", false },
        { "https://mail.proton.me/", "https://account.proton.me/u/0/mail/security", false },
        { "https://app.fastmail.com/", "https://app.fastmail.com/login/", true },
        { "https://app.fastmail.com/", "https://app.fastmail.com/mail/Inbox/", false },
        { "https://www.icloud.com/mail/", "https://www.icloud.com/", false },
        { "https://messages.google.com/web/", "https://messages.google.com/web/welcome?x=1", true },
        { "https://messages.google.com/web/", "https://messages.google.com/web/authentication", true },
        { "https://messages.google.com/web/", "https://accounts.google.com/v3/signin/identifier", true },
        { "https://messages.google.com/web/", "https://messages.google.com/web/", false },
        { "https://messages.google.com/web/", "https://messages.google.com/web/conversations", false },
        { "https://messages.google.com/web/", "https://messages.google.com/web/conversations/welcome", false },
        { "https://messages.google.com/web/", "https://messages.google.com/web/settings", false },
        { "https://mail.google.com/mail/", "https://messages.google.com/web/authentication", false },
        { "https://www.gmx.net/", "https://www.gmx.net/", false },
        { "https://example.com/", "https://account.proton.me/login", false },
    };
    for (const Case& one : cases)
    {
        const bool signedOut = url::isSignInPage(QUrl(QString::fromLatin1(one.address)), at(QString::fromLatin1(one.app)));
        QVERIFY2(signedOut == one.signedOut, one.address);
    }
}

void CoreUrlTest::readyMadeWindows()
{
    struct Case { const char* app; const char* target; bool stays; };
    const Case cases[] {
        { "https://mail.proton.me/", "https://account.proton.me/u/0/mail", true },
        { "https://mail.proton.me/", "https://calendar.proton.me/", true },
        { "https://mail.proton.me/", "https://mail.proton.me/u/0/eo/1", true },
        { "https://mail.proton.me/", "https://drive.proton.me/urls/1", false },
        { "https://mail.proton.me/", "https://account.proton.me.evil.example/", false },
        { "https://mail.proton.me/", "https://account.proton.me:8443/", false },
        { "https://mail.proton.me/", "http://account.proton.me/", false },
        { "https://outlook.live.com/mail/0/", "https://login.microsoft.com/x", true },
        { "https://outlook.office.com/mail/", "https://nam01.safelinks.protection.outlook.com/?url=x", false },
        { "https://outlook.office.com/mail/", "https://forms.cloud.microsoft/r/1", false },
        { "https://teams.microsoft.com/v2/", "https://login.microsoft.com/x", false },
        { "https://www.gmx.net/", "https://deref-gmx.net/mail/client/x", false },
        { "https://web.de/", "https://deref-web.de/mail/client/x", false },
        { "https://app.fastmail.com/", "https://www.fastmailusercontent.com/x", false },
        { "https://messages.google.com/web/", "https://accounts.google.com/v3/signin/identifier", true },
        { "https://messages.google.com/web/", "https://www.google.com/url?q=https://example.com/", false }, // A link in a text.
        { "https://example.com/", "https://account.proton.me/", false },
    };
    for (const Case& one : cases)
    {
        const QUrl home(QString::fromLatin1(one.app));
        const url::WindowDecision decision = url::decideNewWindow(QUrl(QString::fromLatin1(one.target)), home, service(u"app-1"_s, home.toString()));
        QVERIFY2(decision == (one.stays ? url::WindowDecision::Popup : url::WindowDecision::External), one.target);
    }
}

void CoreUrlTest::newWindow_data()
{
    QTest::addColumn<QUrl>("target");
    QTest::addColumn<QUrl>("opener");
    QTest::addColumn<int>("expected");

    const int popup = int(url::WindowDecision::Popup);
    const int external = int(url::WindowDecision::External);
    const int block = int(url::WindowDecision::Block);
    const QString gmail = u"https://mail.google.com/mail/u/0/#inbox"_s;
    const auto row = [](const QString& target, const QString& opener, int expected)
    {
        QTest::newRow(qPrintable(target.left(80) + u" from "_s + opener)) << web(target) << web(opener) << expected;
    };
    row(QString(), gmail, popup);
    row(u"about:blank"_s, gmail, popup);
    row(u"https://mail.google.com/mail/u/0/?view=cm"_s, gmail, popup);
    row(u"https://mail.google.com:443/x"_s, gmail, popup);
    // The opener may have moved within its site; the service's own origin still counts.
    row(u"https://mail.google.com/mail/u/0/?view=cm"_s, u"https://accounts.google.com/x"_s, popup);
    row(u"https://docs.google.com/x"_s, u"https://docs.google.com/y"_s, popup);
    row(u"https://accounts.google.com/o/oauth2"_s, gmail, popup);
    row(u"https://ACCOUNTS.google.com/x"_s, gmail, popup);
    row(u"https://login.microsoftonline.com/o/oauth2"_s, gmail, popup);
    row(u"https://login.live.com/o/oauth2"_s, gmail, popup);

    row(u"https://example.com/"_s, gmail, external);
    row(u"https://teams.microsoft.com/l/meetup-join/x"_s, gmail, external);
    row(u"https://slack.com/help"_s, gmail, external);
    row(u"https://www.google.com/url?q=x"_s, gmail, external);
    row(u"https://mail.google.com:8443/x"_s, gmail, external);
    row(u"http://mail.google.com/x"_s, gmail, external);
    row(u"http://accounts.google.com/x"_s, gmail, external);
    row(u"https://accounts.google.com@evil.example/"_s, gmail, external);
    row(u"https://mail.google.com@evil.example/"_s, gmail, external);
    row(u"https://accounts.google.com.evil.example/"_s, gmail, external);
    row(u"https://facebook.com/x"_s, u"https://www.facebook.com/messages/"_s, external);
    row(u"mailto:a@b.example"_s, gmail, external);

    row(u"javascript:alert(1)"_s, gmail, block);
    row(u"file:///C:/Windows/System32/calc.exe"_s, gmail, block);
    row(u"about:srcdoc"_s, gmail, block);
    row(u"data:text/html,x"_s, gmail, block);
    row(u"blob:https://mail.google.com/id"_s, gmail, block);
    row(u"https:///x"_s, gmail, block);
    row(u"https://exa mple.com/"_s, gmail, block);
    row(u"//evil.example/x"_s, gmail, block);
    row(u"https://evil.example\\@accounts.google.com/"_s, gmail, block);
    row(u"https://evil.example\\@mail.google.com/"_s, gmail, block);
    row(u"about:srcdoc"_s, u"about:srcdoc"_s, block);
}

void CoreUrlTest::newWindow()
{
    QFETCH(QUrl, target);
    QFETCH(QUrl, opener);
    QFETCH(int, expected);
    const Service gmail = service(u"gmail"_s, u"https://mail.google.com/mail/u/0/"_s, true);
    QCOMPARE(int(url::decideNewWindow(target, opener, gmail)), expected);
}

void CoreUrlTest::identityProviders_data()
{
    QTest::addColumn<QUrl>("address");
    QTest::addColumn<bool>("expected");

    const auto row = [](const QString& address, bool expected) { QTest::newRow(qPrintable(address)) << web(address) << expected; };
    row(u"https://accounts.google.com"_s, true);
    row(u"https://accounts.google.com:443/x"_s, true);
    row(u"https://LOGIN.microsoftonline.com/x"_s, true);
    row(u"https://login.live.com/oauth20_authorize.srf"_s, true);
    row(u"http://accounts.google.com"_s, false);
    row(u"https://accounts.google.com:8443"_s, false);
    row(u"https://accounts.google.com.example"_s, false);
    row(u"https://accounts.google.com@evil.example"_s, false);
    row(u"https://evil.example/accounts.google.com"_s, false);
    row(u"https://evil.example/?https://accounts.google.com"_s, false);
    row(u"https://x.accounts.google.com"_s, false);
    row(u"https://\u0430ccounts.google.com"_s, false); // Cyrillic a.
    row(u"null"_s, false);
    QTest::newRow("empty") << QUrl() << false;
}

void CoreUrlTest::identityProviders()
{
    QFETCH(QUrl, address);
    QFETCH(bool, expected);
    QCOMPARE(url::isIdentityProvider(address), expected);
}

void CoreUrlTest::external_data()
{
    QTest::addColumn<QString>("address");
    QTest::addColumn<int>("action");
    QTest::addColumn<QString>("appName");

    const auto open = [](const QString& address)
    {
        QTest::newRow(qPrintable(address)) << address << int(url::ExternalAction::Open) << QString();
    };
    open(u"https://example.org/path?q=1"_s);
    open(u"http://example.org/"_s);
    open(u"HTTPS://EXAMPLE.ORG/"_s);
    open(u"https://example.org/a[1]?b[]=2#c[3]"_s);
    open(u"mailto:someone@example.com"_s);
    open(u"tel:+15551234567"_s);

    const auto confirm = [](const QString& address, const QString& appName)
    {
        QTest::newRow(qPrintable(address)) << address << int(url::ExternalAction::Confirm) << appName;
    };
    confirm(u"msteams:/l/meetup-join/abc"_s, u"Microsoft Teams"_s);
    confirm(u"MSTeams:/l/meetup-join/abc"_s, u"Microsoft Teams"_s);
    confirm(u"slack://open?team=T1"_s, u"Slack"_s);
    confirm(u"discord://discord.com/channels/1"_s, u"Discord"_s);
    confirm(u"zoommtg://zoom.us/join?confno=1"_s, u"Zoom"_s);
    confirm(u"zoomus://zoom.us/join"_s, u"Zoom"_s);
    confirm(u"tg://resolve?domain=x"_s, u"Telegram"_s);
    confirm(u"whatsapp://send?text=hi"_s, u"WhatsApp"_s);
    confirm(u"skype:echo123?call"_s, u"Skype"_s);
    confirm(u"webcal://example.org/cal.ics"_s, u"your calendar app"_s);
    confirm(u"spotify:track:1"_s, u"Spotify"_s);
    confirm(u"ms-word:ofe|u|https://example.sharepoint.com/doc.docx"_s, u"Microsoft Word"_s);
    confirm(u"ms-excel:ofv|u|https://example.sharepoint.com/doc.xlsx"_s, u"Microsoft Excel"_s);
    confirm(u"ms-powerpoint:ofe|u|https://example.sharepoint.com/doc.pptx"_s, u"Microsoft PowerPoint"_s);
    confirm(u"steam://run/1"_s, QString());

    const auto block = [](const QString& address)
    {
        QTest::newRow(qPrintable(u'<' + address + u'>')) << address << int(url::ExternalAction::Block) << QString();
    };
    block(u"file:///C:/Windows/System32/calc.exe"_s);
    block(u"FILE:///C:/x.exe"_s);
    block(u"file://server/share/x.exe"_s);
    block(u"\\\\server\\share\\x.exe"_s);
    block(u"//server/share/x.exe"_s);
    block(u"C:\\Windows\\System32\\calc.exe"_s);
    block(u"javascript:alert(1)"_s);
    block(u" JavaScript:alert(1)"_s);
    block(u"data:text/html,<script>alert(1)</script>"_s);
    block(u"vbscript:msgbox(1)"_s);
    block(u"blob:https://example.org/uuid"_s);
    block(u"about:blank"_s);
    block(u"view-source:https://example.org/"_s);
    block(u"chrome://settings"_s);
    block(u"devtools://devtools/bundled/inspector.html"_s);
    block(u"smb://server/share"_s);
    block(u"search-ms:query=x&crumb=location:\\\\evil\\share"_s);
    block(u"search:query=x"_s);
    block(u"ms-msdt:/id PCWDiagnostic"_s);
    block(u"ms-officecmd:{}"_s);
    block(u"ms-officecmd:https://example.org/"_s);
    block(u"ms-settings:privacy"_s);
    block(u"MS-SETTINGS:"_s);
    block(u"ms-cxh-full://0"_s);
    block(u"ms-cxh://x"_s);
    block(u"ms-appinstaller:?source=https://evil.example/x.msix"_s);
    block(u"shell:startup"_s);
    block(u"admin:///etc/passwd"_s);
    block(u"trash:///"_s);
    block(u"applications:///x.desktop"_s);
    block(u"ssh://-oProxyCommand=x@host/"_s);
    block(u"sftp://server/x"_s);
    block(u"dav://server/x"_s);
    block(u"https://"_s);
    block(u"https:///etc/passwd"_s);
    block(u"https:example.org"_s);
    block(u"https:\\\\example.org"_s);
    block(u"https://example.org:99999/"_s);
    block(u"https://evil.example\\@example.org/"_s); // Browsers and QUrl disagree about the host.
    block(u"https://exa mple.org/"_s);
    block(QString());
    block(u"not a url"_s);
    block(u"-foo:bar"_s);
    block(u"--help"_s);
}

void CoreUrlTest::external()
{
    QFETCH(QString, address);
    QFETCH(int, action);
    QFETCH(QString, appName);

    const url::ExternalVerdict verdict = url::classifyExternal(web(address));
    QCOMPARE(int(verdict.action), action);
    QCOMPARE(verdict.appName, appName);
    // A refused address is not handed back, so it cannot be opened by mistake.
    QCOMPARE(verdict.url.isEmpty(), verdict.action == url::ExternalAction::Block);
}

void CoreUrlTest::externalResult_data()
{
    QTest::addColumn<QString>("address");
    QTest::addColumn<QString>("expected");

    QTest::newRow("canonical") << u"https://Example.org"_s << u"https://example.org/"_s;
    QTest::newRow("default port") << u"http://example.org:80/a"_s << u"http://example.org/a"_s;
    QTest::newRow("international") << u"https://münchen.de/ä"_s << u"https://xn--mnchen-3ya.de/%C3%A4"_s;
    QTest::newRow("misleading user name") << u"https://accounts.google.com@evil.example/x"_s << u"https://evil.example/x"_s;
    QTest::newRow("password") << u"https://user:secret@example.org/"_s << u"https://example.org/"_s;
    QTest::newRow("empty user name") << u"https://@example.org/"_s << u"https://example.org/"_s;
    QTest::newRow("quotes") << u"https://example.org/\"a'b?c='d'#\"e'"_s << u"https://example.org/%22a%27b?c=%27d%27#%22e%27"_s;
    QTest::newRow("control characters") << u"https://example.org/a\r\n\t\u0001b"_s << u"https://example.org/a%0D%0A%09%01b"_s;
    QTest::newRow("shell characters") << u"https://example.org/`x`|<y>\\^{z}"_s << u"https://example.org/%60x%60%7C%3Cy%3E%5C%5E%7Bz%7D"_s;
    QTest::newRow("bidi override") << u"https://example.org/\u202Efdp.exe"_s << u"https://example.org/%E2%80%AEfdp.exe"_s;
    QTest::newRow("already encoded") << u"https://example.org/%27%20%2F?a=%26"_s << u"https://example.org/%27%20%2F?a=%26"_s;
    QTest::newRow("mail") << u"mailto:a@example.org?subject=It's \"on\"&body=x"_s << u"mailto:a@example.org?subject=It%27s%20%22on%22&body=x"_s;
    QTest::newRow("mail attachment") << u"mailto:a@example.org?attach=/etc/passwd&subject=x&ATTACHMENT=y"_s << u"mailto:a@example.org?subject=x"_s;
    QTest::newRow("encoded mail attachment") << u"mailto:?%61ttach=~/.ssh/id_rsa"_s << u"mailto:"_s;
    QTest::newRow("mail attachment behind a second ?") << u"mailto:a@example.org?subject=x?attach=/etc/passwd&body=y?"_s
                                                       << u"mailto:a@example.org?subject=x%3Fattach=/etc/passwd&body=y%3F"_s;
    QTest::newRow("mail attachment behind a #") << u"mailto:a@example.org?subject=hi#?attach=/etc/passwd"_s << u"mailto:a@example.org?subject=hi"_s;
    QTest::newRow("mail attachment without a ?") << u"mailto:a@example.org#&attach=/etc/passwd"_s << u"mailto:a@example.org"_s;
    QTest::newRow("mail attachment in the name") << u"mailto:a@example.org&attach=/etc/passwd"_s << u"mailto:a@example.org%26attach=/etc/passwd"_s;
    QTest::newRow("telephone") << u"tel:+491234#?x=y"_s << u"tel:+491234"_s;
    QTest::newRow("app link") << u"zoommtg://zoom.us/join?a='b'"_s << u"zoommtg://zoom.us/join?a=%27b%27"_s;
}

void CoreUrlTest::externalResult()
{
    QFETCH(QString, address);
    QFETCH(QString, expected);
    const url::ExternalVerdict verdict = url::classifyExternal(web(address));
    QVERIFY(verdict.action != url::ExternalAction::Block);
    QCOMPARE(encoded(verdict.url), expected);
    QCOMPARE(QString::fromLatin1(verdict.url.toEncoded()), expected);
    // Judging the result again must change nothing.
    QCOMPARE(encoded(url::classifyExternal(verdict.url).url), expected);
}

void CoreUrlTest::externalResultIsPlainText()
{
    // Every character, in every part of an address, for a direct and for an asked-about scheme.
    static const QString plain = u"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.!~*();/?:@&=+$,#[]%"_s;
    int accepted = 0;
    for (char16_t c = 0; c < 0x2100; ++c)
    {
        const QString text = u"a"_s + QChar(c) + u"b"_s;
        for (const QString& address : { QString(u"https://"_s + text + u".example/"_s), QString(u"https://"_s + text + u"@h.example/"_s),
                 QString(u"https://h.example/"_s + text), QString(u"https://h.example/?"_s + text),
                 QString(u"https://h.example/#"_s + text), QString(u"mailto:"_s + text + u"?subject="_s + text),
                 QString(u"steam:"_s + text), QString(QChar(c) + u"steam:x"_s), QString(QChar(c) + u"https://h.example/"_s) })
        {
            const url::ExternalVerdict verdict = url::classifyExternal(web(address));
            if (verdict.action == url::ExternalAction::Block) { continue; }
            ++accepted;
            const QString result = encoded(verdict.url);
            const bool clean = std::ranges::all_of(result, [&](QChar r) { return plain.contains(r); });
            QVERIFY2(clean && result.front().isLetter(), qPrintable(result));
        }
    }
    QVERIFY(accepted > 0x2100 * 4); // The loop would prove nothing if everything were refused.
}

void CoreUrlTest::externalLengthLimit()
{
    const QString base = u"https://example.org/"_s;
    const QString longest = base + QString(8192 - base.size(), u'a');
    QCOMPARE(int(url::classifyExternal(web(longest)).action), int(url::ExternalAction::Open));
    QCOMPARE(int(url::classifyExternal(web(longest + u'a')).action), int(url::ExternalAction::Block));
    // What counts is what the operating system gets.
    QCOMPARE(int(url::classifyExternal(web(base + QString(3000, u'ä'))).action), int(url::ExternalAction::Block));
    const Service gmail = service(u"gmail"_s, u"https://mail.google.com/"_s, true);
    QCOMPARE(int(url::decideNewWindow(web(longest + u'a'), QUrl(), gmail)), int(url::WindowDecision::Block));
}

void CoreUrlTest::officeLinksOpenWebDocumentsOnly_data()
{
    QTest::addColumn<QString>("address");
    QTest::addColumn<bool>("allowed");

    const auto row = [](const QString& address, bool allowed) { QTest::newRow(qPrintable(address)) << address << allowed; };
    row(u"ms-word:ofe|u|https://example.sharepoint.com/a.docx"_s, true);
    row(u"ms-word:ofe%7Cu%7Chttps://example.sharepoint.com/a.docx"_s, true);
    row(u"ms-word:https://example.sharepoint.com/a.docx"_s, true);
    row(u"ms-word:ofe|u|file:///C:/a.docx"_s, false);
    row(u"ms-word:ofe|u|\\\\evil.example\\share\\a.docx"_s, false);
    row(u"ms-word:ofe|u|%5C%5Cevil.example%5Cshare%5Ca.docx"_s, false);
    row(u"ms-word:ofe|u|//evil.example/share/a.docx"_s, false);
    row(u"ms-word:nft|u|https://example.org/a.dotx|s|\\\\evil.example\\share"_s, false);
    row(u"ms-word:nft|u|https://example.org/a.dotx|s|//evil.example/share"_s, false);
    row(u"ms-word:nft|u|https://example.org/a.dotx|s|FILE://evil.example/share"_s, false);
    row(u"ms-word:nft|u|https://example.org/a.dotx|s|https://example.org/folder"_s, true);
    row(u"ms-word:"_s, false);
}

void CoreUrlTest::officeLinksOpenWebDocumentsOnly()
{
    QFETCH(QString, address);
    QFETCH(bool, allowed);
    const url::ExternalAction expected = allowed ? url::ExternalAction::Confirm : url::ExternalAction::Block;
    QCOMPARE(int(url::classifyExternal(web(address)).action), int(expected));
}

void CoreUrlTest::fileName_data()
{
    QTest::addColumn<QString>("suggested");
    QTest::addColumn<QString>("expected");

    QTest::newRow("plain") << u"report.pdf"_s << u"report.pdf"_s;
    QTest::newRow("windows path") << u"..\\..\\evil.exe"_s << u"evil.exe"_s;
    QTest::newRow("unix path") << u"../../etc/passwd"_s << u"passwd"_s;
    QTest::newRow("mixed path") << u"a/b\\c.txt"_s << u"c.txt"_s;
    QTest::newRow("only a folder") << u"folder/"_s << u"download"_s;
    QTest::newRow("reserved characters") << u"a:b?\"c*.txt"_s << u"a_b__c_.txt"_s;
    QTest::newRow("alternate data stream") << u"a.txt:evil.exe"_s << u"a.txt_evil.exe"_s;
    QTest::newRow("trailing dots and spaces") << u"name. . "_s << u"name"_s;
    QTest::newRow("trailing no-break space") << u"name.exe.\u00A0"_s << u"name.exe"_s;
    QTest::newRow("leading spaces") << u"  name.txt"_s << u"name.txt"_s;
    QTest::newRow("empty") << QString() << u"download"_s;
    QTest::newRow("parent") << u".."_s << u"download"_s;
    QTest::newRow("dot") << u"."_s << u"download"_s;
    QTest::newRow("spaces") << u"   "_s << u"download"_s;
    QTest::newRow("only bidi") << u"\u202E\u200F"_s << u"download"_s;
    QTest::newRow("device") << u"CON"_s << u"_CON"_s;
    QTest::newRow("device with extension") << u"nul.txt"_s << u"_nul.txt"_s;
    QTest::newRow("device with space") << u"aux .txt"_s << u"_aux .txt"_s;
    QTest::newRow("numbered device") << u"Com1.log"_s << u"_Com1.log"_s;
    QTest::newRow("superscript device") << u"lpt\u00B2.log"_s << u"_lpt\u00B2.log"_s;
    QTest::newRow("device hidden by a bidi mark") << u"C\u200EON"_s << u"_CON"_s;
    QTest::newRow("device after a path") << u"x/prn"_s << u"_prn"_s;
    QTest::newRow("not a device") << u"console.txt"_s << u"console.txt"_s;
    QTest::newRow("reversed extension") << u"invoice\u202Efdp.exe"_s << u"invoicefdp.exe"_s;
    QTest::newRow("isolates") << u"a\u2066b\u2069\u061C.txt"_s << u"ab.txt"_s;
    QTest::newRow("control characters") << u"a\u0001b\nc\u007F\u0085.txt"_s << u"a_b_c__.txt"_s;
    QTest::newRow("null character") << QString(u"a"_s + QChar(0) + u".exe"_s) << u"a_.exe"_s;
    QTest::newRow("line separator") << u"a\u2028b.txt"_s << u"a_b.txt"_s;
    QTest::newRow("other scripts") << u"счёт 請求書 😀.pdf"_s << u"счёт 請求書 😀.pdf"_s;
    QTest::newRow("percent signs are not decoded") << u"%2F..%2Fx"_s << u"%2F..%2Fx"_s;
    QTest::newRow("hidden file") << u".bashrc"_s << u"_bashrc"_s;
    QTest::newRow("hidden file after a path") << u"../../.profile"_s << u"_profile"_s;
    QTest::newRow("hidden behind spaces") << u"  .. .xinitrc"_s << u"_ .xinitrc"_s;
    QTest::newRow("hidden behind a bidi mark") << u"\u200E.zshenv"_s << u"_zshenv"_s;
    QTest::newRow("several leading dots") << u"..%2F..%2Fx"_s << u"_%2F..%2Fx"_s;
    QTest::newRow("folder settings") << u".directory"_s << u"_directory"_s;
}

void CoreUrlTest::fileName()
{
    QFETCH(QString, suggested);
    QFETCH(QString, expected);
    const QString name = url::safeFileName(suggested);
    QCOMPARE(name, expected);
    QCOMPARE(url::safeFileName(name), name);
}

void CoreUrlTest::longFileNames()
{
    const QString ascii = url::safeFileName(QString(300, u'x') + u".zip"_s);
    QCOMPARE(ascii.size(), 200);
    QVERIFY(ascii.endsWith(".zip"_L1));

    const QString noExtension = url::safeFileName(QString(300, u'x'));
    QCOMPARE(noExtension.size(), 200);

    // A dot early in a long sentence does not start an extension.
    const QString sentence = url::safeFileName(u"Version 1.2 "_s + QString(300, u'y'));
    QCOMPARE(sentence.size(), 200);
    QVERIFY(sentence.startsWith("Version 1.2 yyy"_L1));

    // Linux file systems allow 255 bytes per name.
    for (const QString& letter : { u"請"_s, u"😀"_s, u"é"_s })
    {
        for (int shift = 0; shift < 4; ++shift)
        {
            const QString name = url::safeFileName(QString(shift, u'a') + letter.repeated(300) + u".pdf"_s);
            QVERIFY(name.endsWith(letter + u".pdf"_s)); // No character was cut in half.
            QVERIFY(name.size() <= 200);
            QVERIFY(name.toUtf8().size() <= 240);
            QVERIFY(name.toUtf8().size() >= 200);
        }
    }

    const QString spaces = url::safeFileName(QString(199, u'x') + u"  y"_s);
    QCOMPARE(spaces, QString(199, u'x'));
}

QTEST_GUILESS_MAIN(CoreUrlTest)
#include "tst_core_url.moc"
