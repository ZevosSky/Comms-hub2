/**
 * @file SelfTestGuest.cpp
 * @brief See SelfTestGuest.h.
 */
#include "app/SelfTestGuest.h"

#include "engine/Engine.h"
#include "platform/OwnMemory.h"

#include <QCoreApplication>
#include <QDir>
#include <QTimer>

#include <cstdio>
#include <memory>

#ifdef Q_OS_WIN
#include <qt_windows.h>
// After it, which they need.
#include <oleauto.h>
#include <uiautomation.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Should nobody end it. */
constexpr int LongestMs = 60000;

void say(const QString& line)
{
    std::puts(qUtf8Printable(line));
    std::fflush(stdout);
}

#ifdef Q_OS_WIN

struct Releaser
{
    void operator()(IUnknown* object) const { object->Release(); }
};
template <class Interface>
using Com = std::unique_ptr<Interface, Releaser>;

/** How many things with a name there are in the window for a screen reader. It asks over UI Automation, as Windows' own does. */
int namesIn(HWND window)
{
    IUIAutomation* automation = nullptr;
    IUIAutomationElement* root = nullptr;
    IUIAutomationCondition* any = nullptr;
    IUIAutomationElementArray* found = nullptr;
    CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation));
    const Com<IUIAutomation> reader(automation);
    if (reader) { reader->ElementFromHandle(window, &root); }
    const Com<IUIAutomationElement> heldRoot(root);
    if (root) { reader->CreateTrueCondition(&any); }
    const Com<IUIAutomationCondition> heldAny(any);
    if (any) { root->FindAll(TreeScope_Descendants, any, &found); }
    const Com<IUIAutomationElementArray> all(found);
    int length = 0;
    int named = 0;
    if (all) { all->get_Length(&length); }
    for (int at = 0; at < length; ++at)
    {
        IUIAutomationElement* one = nullptr;
        if (FAILED(all->GetElement(at, &one)) || !one) { continue; }
        const Com<IUIAutomationElement> held(one);
        BSTR name = nullptr;
        if (SUCCEEDED(one->get_CurrentName(&name)) && SysStringLen(name) > 0) { ++named; }
        SysFreeString(name);
    }
    return named;
}

int look(const QStringList& words)
{
    const quintptr window = words.value(0).toULongLong();
    for (const QString& process : words.sliced(1))
    {
        say(process + (isOpenToOthers(process.toLongLong()) ? u" open "_s : u" closed "_s) + (canBeEndedByOthers(process.toLongLong()) ? u"ends"_s : u"stays"_s));
    }
    say(isOpenByWindow(window) ? u"window open"_s : u"window closed"_s);
    say(u"names %1"_s.arg(namesIn(reinterpret_cast<HWND>(window))));
    return 0;
}

#endif

/** Whatever its page asks for. */
class Refusal final : public WebViewDelegate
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

/** What comes of it the page tells the server that it was sent to, which is that of the self-test. */
int open(const QString& folder, const QString& app, const QString& address, bool shares)
{
    if (!QDir::cleanPath(folder).startsWith(QDir::tempPath() + u"/comms-hub-self-test-"_s, Qt::CaseInsensitive)) { return 2; }
    EngineOptions options;
    options.profileRoot = folder;
    options.isGuest = shares;
    QString error;
    const std::unique_ptr<Engine> engine = Engine::create(options, &error);
    if (!engine)
    {
        say(u"refused: "_s + error);
        return 0;
    }
    Refusal delegate;
    Service service;
    service.id = app;
    service.name = app;
    service.url = QUrl(address);
    const std::unique_ptr<WebView> view = engine->createView(service, delegate);
    QObject::connect(view.get(), &WebView::loadFailed, qApp, [](LoadFailure, const QString& message)
    {
        say(u"refused: "_s + message);
        QCoreApplication::quit();
    });
    view->load(service.url);
    QTimer::singleShot(LongestMs, qApp, &QCoreApplication::quit);
    return QCoreApplication::exec();
}

} // namespace

int runSelfTestGuest(const QStringList& words)
{
#ifdef Q_OS_WIN
    if (words.size() > 2 && words.constFirst() == "look"_L1) { return look(words.sliced(1)); }
#endif
    const bool shares = words.value(0) == "share"_L1;
    if (words.size() == 4 && (shares || words.constFirst() == "open"_L1)) { return open(words.at(1), words.at(2), words.at(3), shares); }
    return 2;
}

} // namespace hub
