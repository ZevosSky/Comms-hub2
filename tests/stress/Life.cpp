/**
 * @file Life.cpp
 * @brief See Life.h.
 *
 * Complaints: "quit-twice", "left-behind", "settings-file".
 */
#include "Life.h"

#include "Checks.h"
#include "pages/Pages.h"

#include "FakeDockStage.h"

#include "app/HubApp.h"
#include "app/ProfileVault.h"
#include "app/UpdateInstall.h"
#include "core/ConfigStore.h"
#include "ui/ThemeHost.h"

#include <QApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QJsonDocument>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

constexpr int Apps = 10;

/** Names as nobody should give them, and everybody does. */
QString nameOfApp(int number)
{
    static const QStringList odd { u"<b>Bold</b> &amp; co"_s, u"Ampers&nd &File"_s, u"a\u202Egnp.exe"_s, u"&lt;u&gt;x"_s, u"Very long name of an app that does not fit anywhere at all"_s };
    return odd.value(number - 1, u"P%1"_s.arg(number));
}

/** What a version on the disk looks like from inside the program. The restart brings the same program again. */
class PreparedWay : public UpdateWay
{
public:
    update::Package package() const override { return update::Package::Archive; }
    qint64 maxBytes() const override { return 0; }
    bool refuses(const QString&) const override { return false; }
    QString prepared() const override { return m_prepared; }
    QString open(const QString&, const QByteArray&) override { return u"Nothing is installed in a test."_s; }
    QIODevice* file() override { return nullptr; }
    QString folder() const override { return {}; }
    QString prepare(const QString&, const QByteArray&, const std::atomic_bool&, bool&) override { return u"Nothing is installed in a test."_s; }
    void close() override {}
    void drop() override { m_prepared.clear(); }

private:
    QString m_prepared = u"99.0.0"_s;
};

} // namespace

Life::Life(QString folder, Pages& pages, bool isEncrypted, std::function<void()> linkOpened)
    : m_folder(std::move(folder)), m_pages(pages), m_isEncrypted(isEncrypted), m_linkOpened(std::move(linkOpened))
{
}

Life::~Life()
{
    m_hub.reset();
    m_vault.reset();
#ifdef Q_OS_LINUX
    if (!m_isEncrypted) { return; }
    m_mount.end();
    m_mount.waitForEnd(10'000);
    VaultMount::removePlaces(dataFolder() + u"/vault"_s);
#endif
}

void Life::writeSettings(const QString& theme, bool dark)
{
    QDir(dataFolder()).removeRecursively();
    QDir().mkpath(dataFolder());
    HubConfig config = defaultConfig();
    for (Service& service : config.services)
    {
        service.enabled = false;
        service.url = m_pages.address(service.id);
    }
    for (int i = 1; i <= Apps; ++i)
    {
        Service service;
        service.id = u"p%1"_s.arg(i);
        service.name = nameOfApp(i);
        service.url = m_pages.address(service.id);
        service.icon = u"builtin:globe"_s;
        service.badgeFromTitle = true;
        config.services.append(service);
    }
    config.settings.activeServiceId = u"p1"_s;
    config.settings.appearance = dark ? Appearance::Dark : Appearance::Light;
    config.settings.theme = theme;
    ConfigStore store(dataFolder(), {});
    store.load();
    store.update([&](HubConfig& all) { all = config; });
    store.flush();
    m_start = store.config();
}

/** As main.cpp opens it, but without a keyring. */
bool Life::isVaultOpen(QString* problem)
{
    VaultPlaces places = VaultPlaces::standard(dataFolder());
    places.hasKeyring = false;
    places.keyFile = m_folder + u"/keys/"_s;
    places.trialKeyFile = places.keyFile;
    m_vault.reset();
#ifdef Q_OS_LINUX
    m_vault = std::make_unique<ProfileVault>(dataFolder() + u"/profiles"_s, places, &m_mount);
#else
    m_vault = std::make_unique<ProfileVault>(dataFolder() + u"/profiles"_s, places, nullptr);
#endif
    if (!m_vault->isThere()) { return true; }
    bool isOpen = false;
    QObject::connect(m_vault.get(), &ProfileVault::opened, m_vault.get(), [&isOpen] { isOpen = true; });
    m_vault->open();
    while (!isOpen) { QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents); }
    const VaultState& now = m_vault->state();
    if (now.stage == VaultState::Stage::Ready && now.mountProblem == VaultMount::Problem::None) { return true; }
    *problem = u"The encrypted profiles can't be opened. "_s + m_vault->problem() + ProfileVault::reason(now.mountProblem, now.mountDetail);
    return false;
}

bool Life::openVault(QString* problem)
{
    if (!isVaultOpen(problem) || m_count > 1) { return problem->isEmpty(); }
    bool isAnswered = false;
    bool isDone = false;
    QObject::connect(m_vault.get(), &ProfileVault::turnedOn, m_vault.get(), [&](bool done) { isDone = done; isAnswered = true; });
    m_vault->turnOn();
    while (!isAnswered) { QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents); }
    if (isDone) { return isVaultOpen(problem); }
    *problem = u"The encryption can't be turned on."_s;
    return false;
}

bool Life::begin(QString* problem)
{
    ++m_count;
    m_quits = 0;
    HubOptions options;
    options.dataFolder = dataFolder();
    options.downloadFolder = m_folder + u"/downloads"_s;
    options.desktopIntegration = false;
    options.quietCheckMs = 5000;
    options.updateEndpoint = QUrl(u"http://127.0.0.1:9/"_s);    // Nobody answers there.
    if (m_offersUpdate)
    {
        options.updateParts = []
        {
            Updater::Parts parts;
            parts.way = std::make_unique<PreparedWay>();
            return parts;
        };
    }
    options.launch = [this](const QUrl&) { m_linkOpened(); return true; };
    // No program of this computer may start here, whichever has a button.
    options.findProgram = [](const programs::Program&) { return std::optional<FoundProgram>(); };
    options.startProgram = [](const FoundProgram&, const QString&) { return false; };
    if (QGuiApplication::platformName() == "offscreen"_L1)
    {
        options.dockStage = [](ScreenWatch& screens, QString*) { return std::make_unique<FakeDockStage>(screens); };
        options.dockPlatform = [] { return QByteArray(); };
    }
    QDir().mkpath(options.downloadFolder);
    EngineOptions wishes { dataFolder() + u"/profiles"_s };
    if (m_isEncrypted)
    {
        if (!openVault(problem)) { return false; }
        options.vault = m_vault.get();
        wishes.profileRoot = m_vault->root();
        wishes.rootOf = [this](const QString& profile) { return m_vault->rootOf(profile); };
        wishes.isMounted = m_vault->isMounted();
    }
    std::unique_ptr<Engine> engine = m_pages.makeEngine(wishes, problem);
    if (!engine) { return false; }
    m_hub = std::make_unique<HubApp>(std::move(options), std::move(engine));
    // As in main.cpp: every loop ends, also one of a menu or of a file dialog, and only then is the program taken down.
    const auto ends = [this] { ++m_quits; QCoreApplication::exit(0); };
    QObject::connect(m_hub.get(), &HubApp::quitRequested, qApp, ends);
    QObject::connect(m_hub.get(), &HubApp::restartRequested, qApp, ends);
    ThemeHost::instance().apply(m_hub->config().config().settings);
    m_hub->start();
    m_hub->reveal();
    return true;
}

QList<Complaint> Life::end()
{
    QList<Complaint> complaints;
    if (m_quits > 1) { complaints.append({ u"quit-twice"_s, u"It asked to end %1 times"_s.arg(m_quits) }); }
    const HubConfig last = m_hub->config().config();
    m_hub.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QStringList left;
    for (const QWidget* window : QApplication::topLevelWidgets()) { left.append(QString::fromLatin1(window->metaObject()->className()) + u' ' + window->windowTitle()); }
    left.removeIf([](const QString& name) { return name.startsWith("QTipLabel"_L1); });
    if (!left.isEmpty()) { complaints.append({ u"left-behind"_s, u"Windows after the end: "_s + left.join(u", "_s) }); }
    if (m_pages.alive() > 0) { complaints.append({ u"left-behind"_s, u"%1 pages after the end"_s.arg(m_pages.alive()) }); }
    return complaints + lookAtSettingsFile(last, dataFolder());
}

} // namespace stress
