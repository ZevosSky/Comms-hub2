/**
 * @file QtWebEngineEngine.cpp
 * @brief Profile lifetimes, data removal, and the engine's entry points.
 */
#include "engine/qtwebengine/QtWebEngineEngine.h"

#include "core/ConfigStore.h"
#include "engine/qtwebengine/LivePage.h"
#include "engine/qtwebengine/Processes.h"
#include "engine/qtwebengine/ProfileHost.h"
#include "engine/qtwebengine/QtWebView.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QThread>
#include <QUuid>
#include <QtWebEngineCore/qtwebenginecoreglobal.h>

#include <algorithm>
#include <iterator>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr QLatin1StringView TrashFolder { ".trash" };
constexpr int LateWritesMs = 500;

/** The folder of a service. Its id comes from a file the user can edit, so anything unusual is replaced by a hash. */
QString folderName(const QString& id)
{
    static const QRegularExpression plain(u"\\A[A-Za-z0-9][A-Za-z0-9_-]{0,63}\\z"_s);
    if (plain.match(id).hasMatch()) { return id; }
    return "id-"_L1 + QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex());
}

bool makePrivateFolder(const QString& path)
{
    return QDir().mkpath(path) && QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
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
    if (options.profileRoot.isEmpty() || !makePrivateFolder(root))
    {
        return fail(u"The folder for sign-in data could not be created: %1"_s.arg(root));
    }
    return std::make_unique<QtWebEngineEngine>(root, QString::fromUtf8(script.readAll()));
}

QtWebEngineEngine::QtWebEngineEngine(const QString& profileRoot, const QString& guestScript)
    : m_root(profileRoot), m_guestScript(guestScript)
{
    m_disk.setMaxThreadCount(1);
    emptyTrash(); // Left behind when the app was closed during a removal.
}

QtWebEngineEngine::~QtWebEngineEngine() = default;

QString QtWebEngineEngine::description() const
{
    return u"Qt WebEngine %1 (Chromium %2, security fixes up to %3)"_s.arg(QLatin1StringView(qWebEngineVersion()),
        QLatin1StringView(qWebEngineChromiumVersion()), QLatin1StringView(qWebEngineChromiumSecurityPatchVersion()));
}

int QtWebEngineEngine::liveProfiles() const
{
    int alive = 0;
    for (const auto& [id, slot] : m_slots) { alive += slot.host.expired() ? 0 : 1; }
    return alive;
}

std::shared_ptr<ProfileHost> QtWebEngineEngine::hostFor(const QString& id)
{
    Slot& slot = m_slots[id];
    slot.releaseWanted = false;
    // Two profiles on one folder would destroy each other's files, so one that is still in use is used again.
    slot.kept = slot.host.lock();
    if (slot.kept) { return slot.kept; }

    const QString folder = m_root + u'/' + folderName(id);
    makePrivateFolder(folder);
    slot.kept = ProfileHost::open(folderName(id), folder, m_guestScript, !m_seen.contains(id));
    if (!slot.kept) { m_slots.erase(id); return nullptr; }
    slot.host = slot.kept;
    m_seen.insert(id);
    connect(slot.kept.get(), &QObject::destroyed, this, [this, id] { hostGone(id); }, Qt::QueuedConnection);
    connect(slot.kept.get(), &ProfileHost::downloadsFinished, this, [this, id] { letGo(id); }, Qt::QueuedConnection);
    return slot.kept;
}

std::unique_ptr<WebView> QtWebEngineEngine::createView(const Service& service, WebViewDelegate& delegate)
{
    std::shared_ptr<ProfileHost> host = hostFor(profileOf(service.id));
    if (!host) { return nullptr; }
    host->setUserAgent(service.userAgent);
    return std::make_unique<QtWebView>(std::move(host), service, delegate);
}

void QtWebEngineEngine::releaseProfile(const QString& serviceId)
{
    const QString profile = profileOf(serviceId);
    const auto it = m_slots.find(profile);
    if (it == m_slots.end()) { return; }
    it->second.releaseWanted = true;
    letGo(profile);
}

/** Drops the engine's hold unless a download still runs. Pages have holds of their own; the last one to let go ends it. */
void QtWebEngineEngine::letGo(const QString& id)
{
    const auto it = m_slots.find(id);
    if (it == m_slots.end() || !it->second.releaseWanted || !it->second.kept || it->second.kept->isDownloading()) { return; }
    const std::shared_ptr<ProfileHost> last = std::move(it->second.kept);
}

void QtWebEngineEngine::hostGone(const QString& id)
{
    // Announced through the event loop, so the app may have been opened again in the meantime.
    if (const auto it = m_slots.find(id); it != m_slots.end() && it->second.host.expired()) { m_slots.erase(it); }
    if (!m_slots.contains(id) && m_removals.contains(id)) { removeFolder(id); }
}

void QtWebEngineEngine::deleteProfileData(const QString& serviceId, std::function<void(bool)> done)
{
    const QString profile = profileOf(serviceId);
    m_removals[profile].push_back(std::move(done));
    const auto it = m_slots.find(profile);
    if (it == m_slots.end())
    {
        // Never from inside this call: the caller may not expect its callback yet.
        QMetaObject::invokeMethod(this, [this, profile] { hostGone(profile); }, Qt::QueuedConnection);
        return;
    }
    if (it->second.kept) { it->second.kept->cancelDownloads(); }
    releaseProfile(profile);
}

void QtWebEngineEngine::removeFolder(const QString& id)
{
    // Moved away first, in one step: from then on the data is out of reach even if the app is closed right now, and a new
    // app with the same id starts in a folder of its own.
    const QString folder = m_root + u'/' + folderName(id);
    const QString trash = m_root + u'/' + TrashFolder;
    const QString grave = trash + u'/' + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool nothingThere = !QFileInfo::exists(folder);
    const bool moved = !nothingThere && makePrivateFolder(trash) && QDir().rename(folder, grave);

    m_seen.remove(id);
    auto waiting = m_removals.extract(id);
    waiting.key() = grave;
    m_removing.insert(std::move(waiting));
    m_disk.start([this, id, folder, grave, nothingThere, moved]
    {
        const bool ok = nothingThere || removeCompletely(moved ? grave : folder);
        if (!nothingThere) { QThread::msleep(LateWritesMs); }
        // `this` is alive: its destructor waits for this job, and then drops the queued call.
        QMetaObject::invokeMethod(this, [this, id, grave, ok] { folderRemoved(id, grave, ok); }, Qt::QueuedConnection);
    });
}

void QtWebEngineEngine::folderRemoved(const QString& id, const QString& grave, bool ok)
{
    auto finished = m_removing.extract(grave);
    if (finished.empty()) { return; }
    if (ok && !m_slots.contains(id) && QFileInfo::exists(m_root + u'/' + folderName(id)))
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
    const QString trash = m_root + u'/' + TrashFolder;
    if (QFileInfo::exists(trash)) { m_disk.start([trash] { removeCompletely(trash); }); }
}

QList<qint64> QtWebEngineEngine::sharedProcessIds() const
{
    QSet<qint64> ofPages;
    for (const auto& [id, slot] : m_slots)
    {
        const std::shared_ptr<ProfileHost> host = slot.host.lock();
        if (!host) { continue; }
        for (const LivePage* page : host->pages()) { ofPages.insert(page->page().renderProcessPid()); }
    }
    // The engine names only the renderer of a page's main frame. Those of foreign frames are counted here, so that the
    // total is right. The browser part itself runs inside this process and is not listed.
    QList<qint64> shared = engineProcessIds();
    shared.removeIf([&](qint64 pid) { return ofPages.contains(pid); });
    return shared;
}

} // namespace hub
