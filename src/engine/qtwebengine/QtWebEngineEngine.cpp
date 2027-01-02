/**
 * @file QtWebEngineEngine.cpp
 * @brief Profile lifetimes, data removal, and the engine's entry points.
 */
#include "engine/qtwebengine/QtWebEngineEngine.h"

#include "core/ConfigStore.h"
#include "core/EngineAge.h"
#include "engine/common/StorageLogs.h"
#include "engine/qtwebengine/LivePage.h"
#include "engine/qtwebengine/Processes.h"
#include "engine/qtwebengine/ProfileHost.h"
#include "engine/qtwebengine/QtWebView.h"
#include "platform/OwnMemory.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QQuickWindow>
#include <QThread>
#include <QUuid>
#include <QtWebEngineCore/qtwebenginecoreglobal.h>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <system_error>
#include <utility>

#ifdef __GLIBC__
#include <malloc.h>
#endif
#ifdef Q_OS_UNIX
#include <csignal>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr QLatin1StringView TrashFolder { ".trash" };
/** An empty file in the folder of a profile that is to be deleted, for a start that finds the folder still there. */
constexpr QLatin1StringView DeleteMark { "delete-me" };
constexpr int LateWritesMs = 500;
/**
 * A profile stays this long after its last page. The engine starts a download in several steps on several threads, and it
 * crashes when the profile goes between two of them.
 */
constexpr int LeavingMs = 100;
/** Longer than Chromium writes the cookies of a profile that has gone. That took five flushes of the disk. */
constexpr int LastWritesMs = 5000;
constexpr int TrimMs = 3000;
/** See overwriteAllFreed(): this long after a page has loaded for the first time, and this long after one was asked for if none does. */
constexpr int FillMs = 3000;
constexpr int LongestFillMs = 15000;
/** Nobody says when the cookies are written. It took less than 60 ms. */
constexpr int WriteMs = 250;
/** At the end of the program: how long a print that is under way may take. */
constexpr int LastPrintMs = 10000;

bool isOurs(const QString& path)
{
#ifdef Q_OS_UNIX
    return QFileInfo(path).ownerId() == ::geteuid();
#else
    Q_UNUSED(path)
    return true;
#endif
}

/** False when there is none that is ours. Some disks have no access rights: AppPaths::prepare() has told the user. */
bool makePrivateFolder(const QString& path)
{
    if (!QDir().mkpath(path) || !isOurs(path)) { return false; }
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return true;
}

/** Whether it is still what comms-hub-vault shows, and not the folder below that. */
bool isMounted(const QString& path)
{
#ifdef Q_OS_UNIX
    struct stat now {};
    struct stat above {};
    return ::stat(QFile::encodeName(path).constData(), &now) == 0 && ::stat(QFile::encodeName(QFileInfo(path).path()).constData(), &above) == 0
        && now.st_dev != above.st_dev;
#else
    Q_UNUSED(path)
    return false;
#endif
}

#ifdef Q_OS_LINUX
bool hasOpen(const std::filesystem::path& file)
{
    std::error_code error;
    for (std::filesystem::directory_iterator number("/proc/self/fd", error), end; !error && number != end; number.increment(error))
    {
        std::error_code closed;                             // Meanwhile, by another thread.
        if (std::filesystem::read_symlink(number->path(), closed) == file) { return true; }
    }
    return false;
}
#endif

/**
 * Chromium goes on writing the cookies after a profile has gone. The next one would find them locked and have none, for as long as its page
 * lives: the app looks signed out. Not in an event loop, because whoever wants the page wants it now.
 */
void waitForLastWrites([[maybe_unused]] const QString& folder, [[maybe_unused]] QDeadlineTimer patience)
{
#ifdef Q_OS_LINUX
    const QString real = QFileInfo(folder).canonicalFilePath();
    if (real.isEmpty()) { return; }
    const std::filesystem::path cookies(QFile::encodeName(real + u"/data/Cookies"_s).toStdString());
    while (hasOpen(cookies) && !patience.hasExpired()) { QThread::msleep(2); }
#endif
}

/** What bears the mark is deleted at the next start, if not before. */
void markForDeletion(const QString& path)
{
    const QDir folder(path);
    if (!folder.exists()) { return; }
    QFile mark(folder.filePath(DeleteMark));
    if (!mark.open(QIODevice::WriteOnly)) { qWarning("Comms Hub could not mark a profile for deletion."); }
}

/** For the worker thread. Chromium's own threads may write a last file just then, so once is not always enough. */
bool removeCompletely(const QString& path)
{
    constexpr int Attempts = 20;
    for (int attempt = 0; attempt < Attempts; ++attempt)
    {
        if (!QFileInfo::exists(path) || QDir(path).removeRecursively()) { return true; }
        QThread::msleep(100);
    }
    return false;
}

} // namespace

std::unique_ptr<Engine> Engine::create(const EngineOptions& options, QString* error)
{
    const auto fail = [error](const QString& message) -> std::unique_ptr<Engine>
    {
        if (error) { *error = message; }
        return nullptr;
    };

    if (const QString problem = sandboxProblem(); !problem.isEmpty()) { return fail(problem); }

    QFile script(u":/guest.js"_s);
    if (!script.open(QIODevice::ReadOnly)) { return fail(u"Comms Hub is incomplete: guest.js is missing."_s); }

    const QString root = QDir(options.profileRoot).absolutePath();
    if (options.isMounted && !isMounted(root)) { return fail(u"The encrypted folder has gone: %1"_s.arg(root)); }
    if (options.profileRoot.isEmpty() || (!options.isMounted && !makePrivateFolder(root)))
    {
        return fail(u"The folder for sign-in data could not be created: %1"_s.arg(root));
    }
    EngineOptions used = options;
    used.profileRoot = root;
    return std::make_unique<QtWebEngineEngine>(std::move(used), QString::fromUtf8(script.readAll()));
}

QtWebEngineEngine::QtWebEngineEngine(EngineOptions options, const QString& guestScript) : m_options(std::move(options)), m_guestScript(guestScript)
{
    if (QQuickWindow::sceneGraphBackend() != "software"_L1) { m_openings.emplace(); }
    m_disk.setMaxThreadCount(1);
    emptyTrash(); // Left behind when the app was closed during a removal.
#ifdef __GLIBC__
    // The C library keeps what a page leaves behind for this process alone, and that is most of what a small one used.
    m_trim.setSingleShot(true);
    m_trim.setInterval(TrimMs);
    connect(&m_trim, &QTimer::timeout, this, [] { malloc_trim(0); });
#endif
    m_fill.setSingleShot(true);
    connect(&m_fill, &QTimer::timeout, this, &overwriteAllFreed);
}

QtWebEngineEngine::~QtWebEngineEngine()
{
    clearStartEnvironment(); // When there never was a page: this process may become the next Comms Hub.
    waitForPages();
    // Whoever comes next may be the next start of Comms Hub, and that cannot see what this process still writes.
    QSet<QString> gone = m_seen;
    for (const auto& [id, slot] : m_slots) { if (slot.host.use_count() > 1) { gone.remove(id); } } // A page that is still there keeps the file open.
    m_slots.clear();
    const QDeadlineTimer patience(LastWritesMs);
    for (const QString& id : std::as_const(gone)) { waitForLastWrites(folderOf(id), patience); }
    m_quitting.release();
    m_disk.waitForDone();
    // Now and then Chromium writes the index of a cache long after its profile has gone. The next start takes it away.
    for (const QString& id : std::as_const(m_removed)) { markForDeletion(folderOf(id)); }
}

void QtWebEngineEngine::waitForPages()
{
    const bool inUse = std::ranges::any_of(m_slots, [](const auto& entry) { return entry.second.leaving > 0 || entry.second.host.use_count() > 1; });
    if (!inUse) { return; }
    // The last pages went a moment ago, see LivePage::end(). They end in here, and LeavingMs holds for their profiles too.
    QEventLoop loop;
    QTimer::singleShot(LeavingMs, &loop, &QEventLoop::quit);
    loop.exec(QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers);

    // Who prints and quits still wants the paper.
    const auto isPrinting = [this] { return std::ranges::any_of(m_slots, [](const auto& entry) { return entry.second.host && entry.second.host->isPrinting(); }); };
    if (!isPrinting()) { return; }
    QTimer check;
    connect(&check, &QTimer::timeout, &loop, [&] { if (!isPrinting()) { QTimer::singleShot(LeavingMs, &loop, &QEventLoop::quit); } });
    check.start(LeavingMs);
    QTimer::singleShot(LastPrintMs, &loop, &QEventLoop::quit);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
}

QString Engine::installed()
{
    return u"Qt WebEngine %1 (Chromium %2, security fixes up to %3)"_s.arg(QLatin1StringView(qWebEngineVersion()),
        QLatin1StringView(qWebEngineChromiumVersion()), QLatin1StringView(qWebEngineChromiumSecurityPatchVersion()));
}

bool QtWebEngineEngine::lacksFixes() const
{
    return lacksSecurityFixes(QString::fromLatin1(qWebEngineChromiumSecurityPatchVersion()), QStringLiteral(COMMSHUB_ENGINE_FIXES),
                              QDate::fromString(QStringLiteral(COMMSHUB_ENGINE_BUILT), Qt::ISODate), QDate::currentDate());
}

int QtWebEngineEngine::liveProfiles() const
{
    int alive = 0;
    for (const auto& [id, slot] : m_slots) { alive += slot.host ? 1 : 0; }
    return alive;
}

QString QtWebEngineEngine::drawing() const
{
    return QQuickWindow::sceneGraphBackend() == "software"_L1 ? u"without a graphics card"_s : u"with OpenGL"_s;
}

QString QtWebEngineEngine::folderOf(const QString& id) const
{
    const QString name = profileFolderOf(id);
    return (m_options.rootOf ? m_options.rootOf(name) : m_options.profileRoot) + u'/' + name;
}

std::shared_ptr<ProfileHost> QtWebEngineEngine::hostFor(const QString& id)
{
    Slot& slot = m_slots[id];
    slot.releaseWanted = false;
    // Two profiles on one folder would destroy each other's files, so one that is still there is used again.
    if (slot.host) { return slot.host; }

    const QString folder = folderOf(id);
    // Whoever puts his own folder in the place of ours while the program runs would get every sign-in that follows.
    if (!isOurs(QFileInfo(folder).path()) || !makePrivateFolder(folder))
    {
        qWarning("Comms Hub does not use a folder for sign-in data that is not its own.");
        m_slots.erase(id);
        return nullptr;
    }
    if (m_seen.contains(id)) { waitForLastWrites(folder, QDeadlineTimer(LastWritesMs)); }
    // Not everything could be deleted, and now somebody may sign in here anew.
    QFile::remove(folder + u'/' + DeleteMark);
    if (m_options.beginsNewLogs) { beginNewLogs(folder + u"/data"_s, profileFolderOf(id)); }
    slot.host = ProfileHost::open(profileFolderOf(id), folder, m_guestScript, !m_options.goesOn && !m_seen.contains(id));
    if (!slot.host) { m_slots.erase(id); return nullptr; }
    m_seen.insert(id);
    m_removed.remove(id);
    connect(slot.host.get(), &QObject::destroyed, this, [this, id] { hostGone(id); }, Qt::QueuedConnection);
    connect(slot.host.get(), &ProfileHost::downloadsFinished, this, [this, id] { letGo(id); }, Qt::QueuedConnection);
    connect(slot.host.get(), &ProfileHost::pageGone, this, [this, id] { pageGone(id); });
    return slot.host;
}

std::unique_ptr<WebView> QtWebEngineEngine::createView(const Service& service, WebViewDelegate& delegate)
{
    std::shared_ptr<ProfileHost> host = hostFor(profileOf(service.id));
    if (!host) { return nullptr; }
    host->setUserAgent(service);
    clearStartEnvironment(); // The first profile has started the engine, and that has read all of it by now.
    closeMemory();           // Never before that, see there. Its sandbox stands by now, and the first page brings the first sign-in.
    auto view = std::make_unique<QtWebView>(std::move(host), service, delegate);
    if (!std::exchange(m_hasOpened, true)) { m_fill.start(LongestFillMs); }
    if (m_fill.isActive())                                  // Not only the first one: it may never answer.
    {
        connect(view.get(), &WebView::loadingChanged, &m_fill, [this](bool loading)
        {
            if (!loading && m_fill.remainingTime() > FillMs) { m_fill.start(FillMs); }
        });
    }
    return view;
}

void QtWebEngineEngine::releaseProfile(const QString& serviceId)
{
    const QString profile = profileOf(serviceId);
    const auto it = m_slots.find(profile);
    if (it == m_slots.end()) { return; }
    it->second.releaseWanted = true;
    letGo(profile);
}

/** Ends the profile, unless something still needs it. Whatever that is calls this again when it is done. */
void QtWebEngineEngine::letGo(const QString& id)
{
    const auto it = m_slots.find(id);
    if (it == m_slots.end() || !it->second.releaseWanted || !it->second.host) { return; }
    const Slot& slot = it->second;
    if (slot.host->isDownloading() || slot.host.use_count() > 1 || slot.leaving > 0) { return; }
    const std::shared_ptr<ProfileHost> last = std::move(it->second.host);
}

void QtWebEngineEngine::pageGone(const QString& id)
{
    overwriteAllFreed();                                    // What this page knew is given back from here on.
    ++m_slots[id].leaving;
    QTimer::singleShot(LeavingMs, this, [this, id]
    {
        --m_slots[id].leaving;
        letGo(id);
    });
#ifdef __GLIBC__
    m_trim.start();
#endif
}

void QtWebEngineEngine::hostGone(const QString& id)
{
    // Announced through the event loop, so the app may have been opened again in the meantime.
    if (const auto it = m_slots.find(id); it != m_slots.end() && !it->second.host) { m_slots.erase(it); }
    if (!m_slots.contains(id) && m_removals.contains(id)) { removeFolder(id); }
}

void QtWebEngineEngine::deleteProfileData(const QString& serviceId, std::function<void(bool)> done)
{
    const QString profile = profileOf(serviceId);
    m_removals[profile].push_back(std::move(done));
    // Pages and the profile have to go first, and the program may end before they have.
    markForDeletion(folderOf(profile));
    const auto it = m_slots.find(profile);
    if (it == m_slots.end())
    {
        // Never from inside this call: the caller may not expect its callback yet.
        QMetaObject::invokeMethod(this, [this, profile] { hostGone(profile); }, Qt::QueuedConnection);
        return;
    }
    if (it->second.host) { it->second.host->cancelDownloads(); }
    releaseProfile(profile);
}

void QtWebEngineEngine::writeSignIns(std::function<void()> done)
{
    bool isWriting = false;
    for (const auto& [id, slot] : m_slots)
    {
        if (!slot.host) { continue; }
        slot.host->writeCookies();
        isWriting = true;
    }
    if (isWriting) { QTimer::singleShot(WriteMs, this, std::move(done)); }
    else { done(); }
}

void QtWebEngineEngine::endPages()
{
#ifdef Q_OS_LINUX
    for (const qint64 helper : engineProcessIds()) { ::kill(pid_t(helper), SIGKILL); }
#endif
}

void QtWebEngineEngine::removeFolder(const QString& id)
{
    // Moved away first, in one step: from then on the data is out of reach even if the app is closed right now, and a new
    // app with the same id starts in a folder of its own.
    const QString folder = folderOf(id);
    const QString trash = QFileInfo(folder).path() + u'/' + TrashFolder;
    const QString grave = trash + u'/' + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool nothingThere = !QFileInfo::exists(folder);
    const bool moved = !nothingThere && makePrivateFolder(trash) && QDir().rename(folder, grave);

    m_seen.remove(id);
    m_removed.insert(id);
    auto waiting = m_removals.extract(id);
    waiting.key() = grave;
    m_removing.insert(std::move(waiting));
    m_disk.start([this, id, folder, grave, nothingThere, moved]
    {
        const bool ok = nothingThere || removeCompletely(moved ? grave : folder);
        // `this` is alive: its destructor waits for this job, and then drops the queued call.
        if (!nothingThere && m_quitting.tryAcquire(1, LateWritesMs)) { m_quitting.release(); }
        QMetaObject::invokeMethod(this, [this, id, grave, ok] { folderRemoved(id, grave, ok); }, Qt::QueuedConnection);
    });
}

void QtWebEngineEngine::folderRemoved(const QString& id, const QString& grave, bool ok)
{
    auto finished = m_removing.extract(grave);
    if (finished.empty()) { return; }
    if (ok && !m_slots.contains(id) && QFileInfo::exists(folderOf(id)))
    {
        // Chromium's threads were still closing the cache and made the folder anew for its index.
        std::ranges::move(finished.mapped(), std::back_inserter(m_removals[id]));
        removeFolder(id);
        return;
    }
    for (const Done& done : finished.mapped()) { if (done) { done(ok); } }
}

void QtWebEngineEngine::emptyTrash()
{
    const QDir root(m_options.profileRoot);
    const QString trash = root.filePath(TrashFolder);
    for (const QString& name : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        const QString folder = root.filePath(name);
        if (!QFileInfo::exists(folder + u'/' + DeleteMark) || !makePrivateFolder(trash)) { continue; }
        QDir().rename(folder, trash + u'/' + QUuid::createUuid().toString(QUuid::WithoutBraces));
    }
    if (QFileInfo::exists(trash)) { m_disk.start([trash] { removeCompletely(trash); }); }
}

QList<qint64> QtWebEngineEngine::sharedProcessIds() const
{
    QSet<qint64> ofPages;
    for (const auto& [id, slot] : m_slots)
    {
        if (!slot.host) { continue; }
        for (const LivePage* page : slot.host->pages()) { ofPages.insert(page->page().renderProcessPid()); }
    }
    // The engine names only the renderer of a page's main frame. Those of foreign frames are counted here, so that the
    // total is right. The browser part itself runs inside this process and is not listed.
    QList<qint64> shared = engineProcessIds();
    shared.removeIf([&](qint64 pid) { return ofPages.contains(pid); });
    return shared;
}

} // namespace hub
