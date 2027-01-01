/**
 * @file pages_lab.cpp
 * @brief Looks at the public sign-in pages of some services, as somebody sees them who has never signed in. Linux only.
 *
 *  pages_lab <address> [slack | google | teams | discord | messenger | messages]...
 *
 * Nothing in it is a test: the log is the result. Nobody signs in, and nothing is typed or clicked. Each page is opened once, in an empty
 * profile, and left alone for a while. Then the log says where it has led to and what its title is, shows the text that is to be seen,
 * behind "|", and a small picture in the form of tests/windows/Report.h. It also says whether the program would take the app for signed out.
 *
 * Each app is the program's own built-in one, so it is told what the program tells it: see userAgentFor(). Slack's two pages come a second
 * time with the engine's plain name, as an app gets it whose address is not Slack's. As long as Slack refuses that, it needs its exception.
 * "messages" is Google Messages as "+" offers it: the page of somebody whose phone is not paired yet.
 *
 * Where nothing can be typed in, no sign-in has come. Then the page is opened once more under the name that Slack gets, in an empty profile,
 * and in the bare engine, without anything that the program sets ("--bare" and the address: a process of its own). The Google Chrome and the
 * Firefox of the machine open the address once, as they are, on the same screen. If those get no further either, the reason is not our
 * engine, but maybe the network of GitHub's machines. If only the bare engine does, it is a setting of ours. Google Messages may have
 * nothing to type in at all, but a button that leads to Google's sign-in, so there the pictures are to be compared.
 *
 * The pages run in the program's own engine library and with the package's Qt, so a site should see what it sees of the program. That is
 * not taken for granted: linux_lab.py opens a page of its own in both, in an app added by hand, and compares. Its address is <address> with
 * "lab" behind it. With "slack" behind it the page comes here alone, as in Slack.
 */
#include "core/Catalog.h"
#include "core/ConfigStore.h"
#include "core/EngineAge.h"
#include "core/UrlPolicy.h"
#include "engine/Engine.h"
#include "engine/WebView.h"

#include <QApplication>
#include <QBuffer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPixmap>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScreen>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QtWebEngineCoreVersion>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEngineScript>
#include <QWebEngineView>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>

using namespace Qt::StringLiterals;
using namespace hub;

namespace
{

constexpr int MostMs = 45000;
constexpr int StillMs = 8000; ///< After the last load. These pages draw themselves only then.
constexpr int AnswerMs = 5000;
constexpr int BrowserMs = 20000; ///< It does not say when it is done.
constexpr int MostText = 4000;
constexpr int PictureWidth = 960;
constexpr qsizetype MostPictureBytes = 45 * 1024;

void print(const QString& line)
{
    std::fputs(qUtf8Printable(line + u'\n'), stdout);
    std::fflush(stdout);
}

void runLoop(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

/** For addresses that are none of the program's own apps. It has none itself, so it gets the engine's plain name wherever it goes. */
Service addedByHand()
{
    Service service;
    service.id = u"lab"_s;
    service.name = service.id;
    return service;
}

/** What "+" makes of the row in the program's table. */
Service googleMessages()
{
    const catalog::App& app = *catalog::forAddress(QUrl(u"https://messages.google.com/web/"_s));
    Service service = addedByHand();
    service.name = app.name;
    service.url = app.address;
    return service;
}

/** What a page shows and has seen. Empty: no answer. */
QVariantList ask(QWebEnginePage& page)
{
    const auto seen = std::make_shared<QVariantList>();     // It may come when nobody waits for it any more.
    page.runJavaScript(
        u"(() => { const first = performance.getEntriesByType('navigation')[0]; return ["
        "document.body ? document.body.innerText : '', navigator.userAgent, [...document.querySelectorAll('input')].some((one) => "
        "['text', 'email', 'tel', 'password'].includes(one.type) && one.checkVisibility({ visibilityProperty: true })), "
        "`${first?.responseStatus} by ${first?.nextHopProtocol}`]; })()"_s,
        QWebEngineScript::ApplicationWorld, [seen](const QVariant& answer) { *seen = answer.toList(); });
    QElapsedTimer waiting;
    for (waiting.start(); seen->isEmpty() && !waiting.hasExpired(AnswerMs);) { runLoop(20); }
    return *seen;
}

void tell(const QVariantList& seen, const QUrl& url, const QString& title)
{
    print(u"called itself: "_s + seen.value(1).toString());
    // What comes behind the path are numbers of this one visit.
    print(u"ended at: "_s + url.toString(QUrl::RemoveQuery | QUrl::RemoveFragment));
    print(u"the server said: "_s + seen.value(3).toString());
    print(u"title: "_s + title.simplified());
    print(u"something to type in: "_s + (seen.value(2).toBool() ? u"yes"_s : u"no"_s));
    const QString text = seen.isEmpty() ? u"(no answer)"_s : seen.value(0).toString().left(MostText);
    for (const QString& line : text.split(u'\n', Qt::SkipEmptyParts)) { print(u"| "_s + line); }
}

/** Whatever a page asks for, nobody is there to say yes. */
class Nobody final : public WebViewDelegate
{
public:
    void newWindow(WebView&, std::shared_ptr<NewWindowRequest>) override {}
    void permission(WebView&, const QUrl&, Permission, std::function<void(bool)>) override {}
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

void printPicture(int number, const QString& what, const QImage& picture)
{
    constexpr qsizetype LineLength = 1000;
    const QImage less = picture.scaledToWidth(PictureWidth, Qt::SmoothTransformation);
    for (int quality = 65; quality >= 20; quality -= 15)
    {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (!less.save(&buffer, "jpg", quality) || bytes.size() > MostPictureBytes) { continue; }
        print(u"BEGIN PICTURE %1 (JPEG, base64, %2 bytes) %3"_s.arg(number).arg(bytes.size()).arg(what));
        const QByteArray text = bytes.toBase64();
        for (qsizetype at = 0; at < text.size(); at += LineLength) { print(QString::fromLatin1(text.mid(at, LineLength))); }
        print(u"END PICTURE %1"_s.arg(number));
        return;
    }
    print(u"No picture"_s);
}

class Pages
{
public:
    explicit Pages(Engine& engine) : m_engine(engine) {}

    /** Opens it as a page of that app. Returns whether there is something to type in, and nothing when the page has not answered. */
    std::optional<bool> look(const QString& what, const Service& service, const QUrl& address)
    {
        print(u"\n======== %1: %2"_s.arg(what, address.toString()));
        const std::optional<bool> hasFields = open(what, service, address);
        clear(service.id);
        return hasFields;
    }

    void lookForSignIn(const QString& what, const Service& service, const QUrl& address)
    {
        if (look(what, service, address).value_or(false)) { return; }
        Service renamed = addedByHand();
        renamed.id += u"-renamed"_s;                        // A profile of its own: that of before may have been marked by the site.
        const auto slack = std::ranges::find(builtInServices(), u"slack"_s, &Service::id);
        renamed.userAgent = userAgentFor(*slack, m_agent, QString::fromLatin1(qWebEngineChromiumSecurityPatchVersion()));
        if (renamed.userAgent != m_agent) { look(what + u" under the name that Slack gets"_s, renamed, address); }
        lookInTheBareEngine(what, address);
        const QTemporaryDir chrome;
        lookIn(u"Google Chrome"_s, u"google-chrome"_s,
            { u"--user-data-dir="_s + chrome.path(), u"--no-first-run"_s, u"--no-default-browser-check"_s, u"--password-store=basic"_s,
              u"--window-position=0,0"_s, u"--window-size=1280,1000"_s }, what, address);
        const QTemporaryDir firefox;
        lookIn(u"Firefox"_s, u"firefox"_s,
            { u"--no-remote"_s, u"--profile"_s, firefox.path(), u"--width"_s, u"1280"_s, u"--height"_s, u"1000"_s }, what, address);
    }

private:
    std::optional<bool> open(const QString& what, const Service& service, const QUrl& address)
    {
        const std::unique_ptr<WebView> view = m_engine.createView(service, m_nobody);
        if (!view) { print(u"The engine gives no page"_s); return {}; }
        QWidget window;
        window.resize(1280, 900);
        auto* layout = new QVBoxLayout(&window);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(view->widget());
        window.show();

        bool isLoading = true;
        QElapsedTimer all;
        QElapsedTimer still;
        QObject::connect(view.get(), &WebView::loadingChanged, &window, [&](bool now) { isLoading = now; still.start(); });
        QObject::connect(view.get(), &WebView::loadFailed, &window, [](LoadFailure, const QString& why) { print(u"It does not load: "_s + why); });
        QObject::connect(view.get(), &WebView::rendererGone, &window, [](const QString& reason) { print(reason); });
        view->load(address);
        all.start();
        still.start();
        while (!all.hasExpired(MostMs) && (isLoading || !still.hasExpired(StillMs))) { runLoop(100); }

        const QVariantList seen = ask(*view->widget()->findChild<QWebEngineView*>()->page());
        m_agent = seen.value(1).toString();
        if (isLoading) { print(u"It is still loading"_s); }
        tell(seen, view->url(), view->title());
        // Only an app with an address has a row in the table.
        if (!service.url.isEmpty()) { print(u"counts as signed out: "_s + (url::isSignInPage(view->url(), service) ? u"yes"_s : u"no"_s)); }
        printPicture(++m_number, what, window.grab().toImage());

        view->widget()->setParent(nullptr);                 // It belongs to the view, not to the window.
        return seen.isEmpty() ? std::optional<bool>() : seen.value(2).toBool();
    }

    /** The next page of the same app gets an empty profile again. */
    void clear(const QString& id)
    {
        const auto isGone = std::make_shared<bool>(false);
        m_engine.deleteProfileData(id, [isGone](bool ok) { *isGone = ok; });
        QElapsedTimer waiting;
        for (waiting.start(); !*isGone && !waiting.hasExpired(AnswerMs);) { runLoop(20); }
        if (!*isGone) { print(u"Its profile is not gone: what comes next may have cookies from here"_s); }
    }

    void lookInTheBareEngine(const QString& what, const QUrl& address)
    {
        print(u"\n======== %1 in the bare engine: %2"_s.arg(what, address.toString()));
        QProcessEnvironment surroundings = QProcessEnvironment::systemEnvironment();
        for (const char* ours : { "QTWEBENGINE_CHROMIUM_FLAGS", "QT_XCB_GL_INTEGRATION" }) { surroundings.remove(QLatin1StringView(ours)); }
        QProcess bare;
        bare.setProcessEnvironment(surroundings);
        bare.setProcessChannelMode(QProcess::ForwardedChannels);
        bare.start(QCoreApplication::applicationFilePath(), { u"--bare"_s, address.toString() });
        if (!bare.waitForFinished(MostMs + 2 * AnswerMs)) { print(u"It does not end"_s); bare.kill(); bare.waitForFinished(AnswerMs); }
        else if (bare.exitCode() != 0) { print(u"It has ended with %1"_s.arg(bare.exitCode())); }
    }

    /** Only a picture comes of it: whoever wants its text has to drive it from outside, and a site can notice that. */
    void lookIn(const QString& name, const QString& program, const QStringList& arguments, const QString& what, const QUrl& address)
    {
        print(u"\n======== %1 in %2: %3"_s.arg(what, name, address.toString()));
        QProcess browser;
        browser.start(QStandardPaths::findExecutable(program), arguments + QStringList(address.toString()));
        if (!browser.waitForStarted()) { print(u"There is none here"_s); return; }
        runLoop(BrowserMs);
        if (browser.state() == QProcess::NotRunning) { print(u"It has ended by itself"_s); return; }
        printPicture(++m_number, what + u" in "_s + name, QGuiApplication::primaryScreen()->grabWindow().toImage());
        browser.terminate();
        if (!browser.waitForFinished(AnswerMs)) { browser.kill(); browser.waitForFinished(AnswerMs); }
    }

    Engine& m_engine;
    Nobody m_nobody;
    QString m_agent;                                        ///< What the last page has seen.
    int m_number = 0;
};

int lookAtAll(const QStringList& arguments)
{
    const QTemporaryDir profiles;
    QString error;
    const std::unique_ptr<Engine> engine = Engine::create({ profiles.path() }, &error);
    if (!engine) { print(error); return 1; }
    print(engine->description());

    Pages pages(*engine);
    const QList<Service>& builtIn = builtInServices();
    const Service added = addedByHand();
    for (const Service& service : { added, *std::ranges::find(builtIn, u"slack"_s, &Service::id) })
    {
        if (!pages.look(u"Our own page, as "_s + service.id, service, QUrl(arguments.at(1) + service.id)).has_value()) { return 1; }
    }

    const QUrl slackSignIn(u"https://slack.com/signin"_s);
    for (const QString& name : arguments.sliced(2))
    {
        if (name == "google"_L1) { pages.lookForSignIn(u"Google"_s, added, QUrl(u"https://accounts.google.com/"_s)); continue; }
        if (name == "messages"_L1) { const Service texts = googleMessages(); pages.lookForSignIn(texts.name, texts, texts.url); continue; }
        const auto app = std::ranges::find(builtIn, name, &Service::id);
        if (app == builtIn.end()) { print(u"There is no such page: "_s + name); return 2; }
        pages.lookForSignIn(app->name, *app, app->url);
        if (name == "slack"_L1)
        {
            pages.lookForSignIn(u"Slack's sign-in"_s, *app, slackSignIn);
            pages.look(u"Slack with the engine's plain name"_s, added, app->url);
            pages.look(u"Slack's sign-in with the engine's plain name"_s, added, slackSignIn);
        }
    }
    return 0;
}

/** Qt WebEngine as it comes: a view of Qt's own, and nothing that the program sets. */
int lookBare(int argc, char** argv)
{
    QApplication app(argc, argv);
    QWebEngineView view;
    view.resize(1280, 900);
    view.show();
    QElapsedTimer still;
    bool isLoading = true;
    QObject::connect(&view, &QWebEngineView::loadStarted, &view, [&] { isLoading = true; });
    QObject::connect(&view, &QWebEngineView::loadFinished, &view, [&] { isLoading = false; still.start(); });
    view.load(QUrl(QString::fromLocal8Bit(argv[2])));
    QElapsedTimer all;
    for (all.start(); !all.hasExpired(MostMs - AnswerMs) && (isLoading || !still.hasExpired(StillMs));) { runLoop(100); }
    tell(ask(*view.page()), view.url(), view.title());
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && std::strcmp(argv[1], "--bare") == 0) { return lookBare(argc, argv); }
    Engine::prepareProcess(argc, argv);
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    if (argc < 2) { print(u"pages_lab <address> [slack | google | teams | discord | messenger | messages]..."_s); return 2; }
    int result = 1;
    // Inside the event loop, as in the app: a page is taken down in another way once there is none.
    QTimer::singleShot(0, &app, [&]
    {
        result = lookAtAll(QCoreApplication::arguments());
        QCoreApplication::quit();
    });
    QApplication::exec();
    return result;
}
