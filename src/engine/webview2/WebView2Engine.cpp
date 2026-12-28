/**
 * @file WebView2Engine.cpp
 * @brief Process preparation, start-up checks and the engine itself.
 *
 * What cannot be closed from here: administrators, and programs that already run as this user, can still pass switches
 * to Edge through the registry (Software\Policies\Microsoft\Edge\WebView2). Edge reads that itself.
 */
#include "engine/webview2/WebView2Engine.h"

#include "core/ConfigStore.h"
#include "engine/webview2/WebView2View.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>

#include <algorithm>
#include <cstdlib>
#include <cstring>

using namespace Qt::StringLiterals;

namespace hub
{

namespace webview2
{

namespace
{

/** Starting the browser process on a cold, busy PC takes seconds, not this long. Longer than Runtime::folderPatienceMs(). */
constexpr int EnvironmentTimeoutMs = 30000;
constexpr qint64 MaxUnfinishedBytes = 64 * 1024;
constexpr int EmptyingTimeoutMs = 10000;

/** Edge reads WEBVIEW2_* variables itself: other binaries, another data folder, any switch, a debugger pipe. */
void removeBrowserVariables()
{
    LPWCH block = GetEnvironmentStringsW();
    if (!block) { return; }
    std::vector<std::wstring> names;
    for (const wchar_t* entry = block; *entry; entry += std::wcslen(entry) + 1)
    {
        const std::wstring_view line(entry);
        const QStringView text(entry, static_cast<qsizetype>(line.size()));
        // From 1: names of the hidden per-drive entries start with '='.
        const std::size_t end = line.find(L'=', 1);
        if (end != std::wstring_view::npos && (text.startsWith("WEBVIEW2_"_L1, Qt::CaseInsensitive) ||
                                               text.startsWith("COREWEBVIEW2_"_L1, Qt::CaseInsensitive)))
        {
            names.emplace_back(line.substr(0, end));
        }
    }
    FreeEnvironmentStringsW(block);
    for (const std::wstring& name : names)
    {
        // The C runtime keeps a copy of its own, which child processes and qgetenv() see.
        _wputenv_s(name.c_str(), L"");
        SetEnvironmentVariableW(name.c_str(), nullptr);
    }
}

bool isBrowserSwitch(const char* argument)
{
    static constexpr const char* prefixes[] = { "--remote-debugging", "--remote-allow-origins", "--no-sandbox",
                                                "--disable-web-security", "--edge-webview-switches", "--load-extension",
                                                "--user-data-dir", "--webview2-" };
    return std::ranges::any_of(prefixes, [argument](const char* prefix)
                               { return qstrnicmp(argument, prefix, std::strlen(prefix)) == 0; });
}

/** Built-in apps cannot be removed, so their profiles are always used again. */
bool staysInUse(const QString& profile)
{
    return std::ranges::any_of(builtInServices(), [&](const Service& service) { return profileNameFor(profileOf(service.id)) == profile; });
}

} // namespace

QString profileNameFor(const QString& serviceId)
{
    // Edge compares names without case and allows few characters, so anything unusual goes through a digest.
    constexpr qsizetype MaxPlainLength = 50;
    const bool plain = !serviceId.isEmpty() && serviceId.size() <= MaxPlainLength &&
                       std::ranges::all_of(serviceId, [](QChar c)
                       { return (c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'-' || c == u'_'; });
    if (plain) { return u"app-"_s + serviceId; }
    const QByteArray digest = QCryptographicHash::hash(serviceId.toUtf8(), QCryptographicHash::Sha256).toHex();
    // 56 bits short of the full digest, to stay under Edge's limit of 64 characters. "id." cannot start a plain name.
    return u"id."_s + QLatin1StringView(digest.first(MaxPlainLength));
}

WebView2Engine::WebView2Engine(std::shared_ptr<Runtime> runtime, const QString& profileRoot)
    : m_runtime(std::move(runtime)), m_unfinishedFile(QDir(profileRoot).filePath(u"profiles-to-delete.txt"_s))
{
    connect(m_runtime.get(), &Runtime::outdated, this, &Engine::outdated);

    QFile file(m_unfinishedFile);
    if (!file.open(QIODevice::ReadOnly)) { return; }
    // Only names profileNameFor() can have made.
    static const QRegularExpression ours(u"^(?:app-[a-z0-9_-]{1,50}|id\\.[0-9a-f]{50})$"_s, QRegularExpression::MultilineOption);
    for (auto it = ours.globalMatch(QString::fromLatin1(file.read(MaxUnfinishedBytes))); it.hasNext();)
    {
        m_unfinished.append(it.next().captured());
    }
    file.close();
    for (const QString& name : QStringList(m_unfinished)) { eraseProfile(name, {}); }
}

QString WebView2Engine::description() const
{
    return u"Microsoft Edge WebView2 %1"_s.arg(m_runtime->version());
}

std::unique_ptr<WebView> WebView2Engine::createView(const Service& service, WebViewDelegate& delegate)
{
    const QString name = profileNameFor(profileOf(service.id));
    // Not everything could be deleted, and now somebody may sign in here anew.
    if (m_unfinished.removeAll(name) > 0) { saveUnfinished(); }
    return std::make_unique<View>(m_runtime, name, service, delegate);
}

void WebView2Engine::releaseProfile(const QString&)
{
    // Nothing to drop: a profile lives in Edge's processes and leaves memory with the last page that uses it.
}

void WebView2Engine::deleteProfileData(const QString& serviceId, std::function<void(bool)> done)
{
    const QString name = profileNameFor(profileOf(serviceId));
    m_runtime->profiles().forget(name);
    if (!m_unfinished.contains(name)) { m_unfinished.append(name); }
    saveUnfinished();
    eraseProfile(name, std::move(done));
}

void WebView2Engine::forgetSession(const QString& serviceId)
{
    m_runtime->profiles().forget(profileNameFor(profileOf(serviceId)));
}

void WebView2Engine::eraseProfile(const QString& name, std::function<void(bool)> done)
{
    std::erase_if(m_erasers, [](const auto& eraser) { return eraser->isFinished(); });
    const bool stays = staysInUse(name);
    if (stays) { ++m_emptying; }
    const auto way = stays ? ProfileEraser::Way::Empty : ProfileEraser::Way::Delete;
    m_erasers.push_back(std::make_unique<ProfileEraser>(m_runtime, name, way, [this, name, stays, done = std::move(done)](bool ok)
    {
        // After a failure the name stays, for the next start.
        if (ok)
        {
            m_unfinished.removeAll(name);
            saveUnfinished();
        }
        if (stays && --m_emptying == 0) { emit emptied(); }
        // Last: it may destroy this engine.
        if (done) { done(ok); }
    }));
}

void WebView2Engine::waitUntilEmptied()
{
    if (m_emptying == 0) { return; }
    QEventLoop wait;
    connect(this, &WebView2Engine::emptied, &wait, &QEventLoop::quit);
    QTimer::singleShot(EmptyingTimeoutMs, &wait, &QEventLoop::quit);
    wait.exec(QEventLoop::ExcludeUserInputEvents);
}

void WebView2Engine::saveUnfinished() const
{
    if (m_unfinished.isEmpty()) { QFile::remove(m_unfinishedFile); return; }
    QSaveFile file(m_unfinishedFile);
    if (!file.open(QIODevice::WriteOnly)) { return; }
    file.write(m_unfinished.join(u'\n').toLatin1() + '\n');
    file.commit();
}

QList<qint64> WebView2Engine::sharedProcessIds() const
{
    return m_runtime->sharedProcesses();
}

} // namespace webview2

void Engine::prepareProcess(int& argc, char** argv)
{
    webview2::removeBrowserVariables();

    int kept = std::min(argc, 1);
    for (int index = kept; index < argc; ++index)
    {
        if (!webview2::isBrowserSwitch(argv[index])) { argv[kept++] = argv[index]; }
    }
    argc = kept;
    if (argv) { argv[argc] = nullptr; }

    // A page needs a native window. Without this, Qt would give one to every widget beside it as well.
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
}

QString Engine::installed()
{
    return {}; // Which one it is, Edge says only once it runs.
}

std::unique_ptr<Engine> Engine::create(const EngineOptions& options, QString* error)
{
    using namespace webview2;

    QString problem;
    const auto refuse = [&](const QString& message) -> std::unique_ptr<Engine>
    {
        if (error) { *error = message; }
        return nullptr;
    };

    const std::optional<LoaderApi> loader = loadLoader(&problem);
    if (!loader) { return refuse(problem); }
    if (!QDir().mkpath(options.profileRoot))
    {
        return refuse(u"The folder for the browser data could not be created: %1"_s.arg(
            QDir::toNativeSeparators(options.profileRoot)));
    }

    auto runtime = std::make_shared<Runtime>(*loader, options.profileRoot, options.isGuest ? Guest::Yes : Guest::No);
    if (FAILED(runtime->apartmentResult()) || !runtime->parkingWindow()) { return refuse(describeError(E_HANDLE)); }

    // Asked first, because creating the environment reports a missing runtime only with a bare error code.
    LPWSTR installed = nullptr;
    const HRESULT found = loader->availableVersion(nullptr, &installed);
    const bool missing = FAILED(found) || !installed || !*installed;
    CoTaskMemFree(installed);
    if (missing)
    {
        return refuse(u"Comms Hub needs the Microsoft Edge WebView2 Runtime, which is not installed on this PC. Get it "
                       "free from Microsoft at https://developer.microsoft.com/microsoft-edge/webview2/ and start "
                       "Comms Hub again."_s);
    }

    QEventLoop wait;
    QTimer timeout;
    timeout.setSingleShot(true);
    problem = u"The Microsoft Edge WebView2 Runtime did not start in time. Restart the PC and try again."_s;
    QObject::connect(&timeout, &QTimer::timeout, &wait, &QEventLoop::quit);
    QObject::connect(runtime.get(), &Runtime::environmentReady, &wait, &QEventLoop::quit);
    QObject::connect(runtime.get(), &Runtime::environmentFailed, &wait, [&](const QString& message)
    {
        problem = message;
        wait.quit();
    });
    // Asked from inside the loop, because an answer that comes at once would quit a loop that has not started.
    QMetaObject::invokeMethod(runtime.get(), &Runtime::requestEnvironment, Qt::QueuedConnection);
    timeout.start(EnvironmentTimeoutMs);
    wait.exec(QEventLoop::ExcludeUserInputEvents);
    if (!runtime->hasEnvironment()) { return refuse(problem); }

    auto engine = std::make_unique<WebView2Engine>(std::move(runtime), options.profileRoot);
    engine->waitUntilEmptied();
    return engine;
}

} // namespace hub
