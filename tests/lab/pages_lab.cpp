/**
 * @file pages_lab.cpp
 * @brief Looks at the public sign-in pages of some services, as somebody sees them who has never signed in. Linux only.
 *
 *  pages_lab <address> [slack | google | teams | discord | messenger]...
 *
 * Nothing in it is a test: the log is the result. Nobody signs in, and nothing is typed or clicked. Each page is opened once, in an empty
 * profile of its own, and left alone for a while. Then the log says where it has led to and what its title is, shows the text that
 * is to be seen, behind "|", and a small picture in the form of tests/windows/Report.h.
 *
 * By Slack's help pages Chrome 140 is too old, and that is what this engine calls itself. So Slack's two pages come a second time, with the
 * number up to which the engine has the security fixes. Only the name changes then: the client hints go on saying 140.
 *
 * The pages run in the program's own engine library and with the package's Qt, so a site should see what it sees of the program. That is
 * not taken for granted: linux_lab.py opens <address> in both and compares.
 */
#include "core/Catalog.h"
#include "engine/Engine.h"
#include "engine/WebView.h"

#include <QApplication>
#include <QBuffer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPixmap>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEngineScript>
#include <QWebEngineView>
#include <QtWebEngineCore/qtwebenginecoreglobal.h>

#include <cstdio>
#include <memory>

using namespace Qt::StringLiterals;
using namespace hub;

namespace
{

constexpr int MostMs = 45000;
constexpr int StillMs = 8000; ///< After the last load. These pages draw themselves only then.
constexpr int AnswerMs = 5000;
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

    /** `userAgent`: empty for the program's own. Returns the one that the page has seen. */
    QString look(const QString& what, const QUrl& address, const QString& userAgent = {})
    {
        print(u"\n======== %1: %2"_s.arg(what, address.toString()));
        Service service;
        service.id = u"lab%1"_s.arg(++m_number);            // Which also names its profile.
        service.name = service.id;
        service.url = address;
        service.userAgent = userAgent;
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

        const auto seen = std::make_shared<QVariantList>(); // It may come when nobody waits for it any more.
        view->widget()->findChild<QWebEngineView*>()->page()->runJavaScript(u"[document.body ? document.body.innerText : '', navigator.userAgent]"_s,
            QWebEngineScript::ApplicationWorld, [seen](const QVariant& answer) { *seen = answer.toList(); });
        for (all.start(); seen->isEmpty() && !all.hasExpired(AnswerMs);) { runLoop(20); }
        const QString agent = seen->value(1).toString();
        print(u"called itself: "_s + agent);
        // What comes behind the path are numbers of this one visit.
        print(u"ended at: "_s + view->url().toString(QUrl::RemoveQuery | QUrl::RemoveFragment) + (isLoading ? u", still loading"_s : QString()));
        print(u"title: "_s + view->title().simplified());
        const QString text = seen->isEmpty() ? u"(no answer)"_s : seen->value(0).toString().left(MostText);
        for (const QString& line : text.split(u'\n', Qt::SkipEmptyParts)) { print(u"| "_s + line); }
        printPicture(m_number, what, window.grab().toImage());

        view->widget()->setParent(nullptr);                 // It belongs to the view, not to the window.
        return agent;
    }

private:
    Engine& m_engine;
    Nobody m_nobody;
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
    const QString own = pages.look(u"Our own page"_s, QUrl(arguments.at(1)));
    if (own.isEmpty()) { return 1; }
    const QString fixes = QString::fromLatin1(qWebEngineChromiumSecurityPatchVersion()).section(u'.', 0, 0);
    const QString newer = QString(own).replace(QRegularExpression(u"Chrome/\\d+"_s), u"Chrome/"_s + fixes);

    const QUrl slackSignIn(u"https://slack.com/signin"_s);
    for (const QString& name : arguments.sliced(2))
    {
        if (name == "google"_L1) { pages.look(u"Google"_s, QUrl(u"https://accounts.google.com/"_s)); continue; }
        const catalog::App* const app = catalog::byKey(name);
        if (!app) { print(u"There is no such page: "_s + name); return 2; }
        if (name != "slack"_L1) { pages.look(app->name, app->address); continue; }
        for (const QString& agent : { QString(), newer })
        {
            const QString as = agent.isEmpty() ? QString() : u" as Chrome %1"_s.arg(fixes);
            pages.look(u"Slack's sign-in"_s + as, slackSignIn, agent);
            pages.look(u"Slack"_s + as, app->address, agent);
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    Engine::prepareProcess(argc, argv);
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    if (argc < 2) { print(u"pages_lab <address> [slack | google | teams | discord | messenger]..."_s); return 2; }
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
