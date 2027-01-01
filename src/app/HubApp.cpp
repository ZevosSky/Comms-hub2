/**
 * @file HubApp.cpp
 * @brief Construction and shutdown, windows, and what the widgets ask for. The pages' side is in HubAppPages.cpp, the
 *        questions before something is closed for good are in HubAppLeaving.cpp, the short checks in HubAppChecks.cpp.
 */
#include "app/HubApp.h"

#include "app/Autostart.h"
#include "app/DesktopMotion.h"
#include "app/Downloads.h"
#include "app/LinkOpener.h"
#include "app/MemoryStats.h"
#include "app/MemoryWatch.h"
#include "app/MonotonicClock.h"
#include "app/Notifier.h"
#include "app/PaceKeeper.h"
#include "app/PermissionBroker.h"
#include "app/PortalGreeting.h"
#include "app/ProfileVault.h"
#include "app/Prompts.h"
#include "app/TaskbarBadge.h"
#include "app/Tray.h"
#include "app/WakeWatcher.h"
#include "core/Badges.h"
#include "core/ConfigStore.h"
#include "core/Geometry.h"
#include "core/Programs.h"
#include "core/Shortcuts.h"
#include "core/UrlPolicy.h"
#include "core/Version.h"
#include "platform/ScreenWatch.h"
#include "platform/dock/DockStage.h"
#include "ui/Format.h"
#include "ui/ThemeHost.h"
#include "ui/Words.h"
#include "ui/window/BringForward.h"
#include "ui/window/FilmHome.h"
#include "ui/window/WindowHome.h"

#include <QApplication>
#include <QEventLoop>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QScopedValueRollback>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int TrayWaitVisibleMs = 3000;
constexpr int PopupAnswerMs = 2000;
constexpr int AttemptsBeforeAlert = 3;
constexpr int QuietChecksToRestart = 10;
constexpr int RestartAnswerMs = 3000;
constexpr int MaxNameLength = 80;
constexpr int SignInsBackstopMs = 1000; ///< The engine has promised to be done by then.

QStringList idsOf(const QList<Service>& services)
{
    QStringList ids;
    for (const Service& service : services) { ids.append(service.id); }
    return ids;
}

QStringList enabledIds(const HubConfig& config)
{
    QStringList ids;
    for (const Service& service : config.services) { if (service.enabled) { ids.append(service.id); } }
    return ids;
}

/** What one sees in the rail, in its order. */
QStringList railIds(const HubConfig& config)
{
    QStringList ids = programs::railOrder(idsOf(config.services), config.programs);
    for (const Service& service : config.services) { if (!service.enabled) { ids.removeOne(service.id); } }
    return ids;
}

/** A press, a key, or its release. */
bool isInput(const QEvent& event)
{
    switch (event.type())
    {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease:
    case QEvent::ShortcutOverride:                          // Before the key: a shortcut does not become one.
    case QEvent::KeyPress:
    case QEvent::KeyRelease: return true;
    default: return false;
    }
}

/** Keeps the selection on an app that can be shown. */
void repairSelection(HubConfig& config)
{
    const QStringList ids = enabledIds(config);
    if (!ids.contains(config.settings.activeServiceId)) { config.settings.activeServiceId = ids.value(0); }
}

} // namespace

HubApp::HubApp(HubOptions options, std::unique_ptr<Engine> engine)
    : m_options(std::move(options)), m_screens(std::make_unique<ScreenWatch>()), m_engine(std::move(engine)),
      m_looks(monotonicMs(), m_options.lookTimes)
{
    m_config = std::make_unique<ConfigStore>(m_options.dataFolder, m_options.electronFolder);
    m_prompts = std::make_unique<Prompts>();
    m_links = std::make_unique<LinkOpener>(*m_prompts, m_options.launch);
    m_permissions = std::make_unique<PermissionBroker>(*m_config, *m_prompts);
    m_downloads = std::make_unique<Downloads>();
    m_downloads->setFolder(m_options.downloadFolder);
    m_memory = std::make_unique<MemoryStats>([this]()
    {
        MemoryRequest request;
        for (const QString& id : m_manager->loadedIds())
        {
            if (const WebView* view = m_manager->view(id)) { request.services.insert(id, view->processIds()); }
        }
        // A pop-out can have a process of its own; it belongs to the app that opened it.
        for (const Popup& popup : m_popups) { if (popup.view) { request.services[popup.serviceId] += popup.view->processIds(); } }
        request.shared = m_engine->sharedProcessIds();
        if (const qint64 helper = m_options.vault ? m_options.vault->helperProcess() : 0; helper != 0) { request.shared.append(helper); }
        return request;
    });
    m_manager = std::make_unique<ServiceManager>(
        [this](const Service& service) { return m_engine->createView(service, *this); }, [] { return monotonicMs(); });
    m_pace = std::make_unique<PaceKeeper>([this](const WebView& view) { return m_manager->activeView() == &view || popupFor(view); }, [] { return monotonicMs(); });
    m_memoryWatch = std::make_unique<MemoryWatch>(m_options.systemMemory ? m_options.systemMemory : systemMemory, m_options.memoryCheckMs);
    if (m_options.desktopIntegration)
    {
        m_tray = std::make_unique<Tray>();
        m_notifier = std::make_unique<Notifier>(m_tray.get());
        m_taskbar = std::make_unique<TaskbarBadge>();
        m_wake = std::make_unique<WakeWatcher>();
        m_motion = std::make_unique<DesktopMotion>();
        m_portal = std::make_unique<PortalGreeting>();
        connect(m_tray.get(), &Tray::ready, this, &HubApp::onTrayReady);
        connect(m_tray.get(), &Tray::appeared, this, [this]() { if (m_waitsForTray) { watchTray(); } });
        connect(m_tray.get(), &Tray::openRequested, this, &HubApp::enterFullMode);
        connect(m_tray.get(), &Tray::dockRequested, this, [this]() { if (dockMode()) { reveal(); } else { enterDockMode(); } });
        connect(m_tray.get(), &Tray::restartRequested, this, &HubApp::restartForUpdate);
        connect(m_tray.get(), &Tray::quitRequested, this, &HubApp::quit);
        connect(m_notifier.get(), &Notifier::openRequested, this, &HubApp::reveal);
        connect(m_wake.get(), &WakeWatcher::retryWorthwhile, m_manager.get(), &ServiceManager::retryFailed);
        connect(m_wake.get(), &WakeWatcher::retryWorthwhile, this, &HubApp::checkForUpdatesAgain);
        connect(m_wake.get(), &WakeWatcher::retryWorthwhile, this, [this]()
        {
            m_isGoingToSleep = false;
            m_looks.retry(monotonicMs());
            beatChecks();
        });
        connect(m_wake.get(), &WakeWatcher::goingToSleep, this, [this]()
        {
            m_isGoingToSleep = true;
            m_engine->writeSignIns([wake = QPointer<WakeWatcher>(m_wake.get())]() { if (wake) { wake->letSleep(); } });
        });
    }

    connect(m_config.get(), &ConfigStore::changed, this, &HubApp::onConfigChanged);
    connect(m_config.get(), &ConfigStore::saveFailed, this, [this](const QString& message) { showStatus(message, Tone::Error); });
    connect(m_links.get(), &LinkOpener::refused, this, [this](const QString& message) { showStatus(message, Tone::Error); });
    connect(m_permissions.get(), &PermissionBroker::notAsked, this,
            [this](const PermissionBroker::Request& request) { onQuestionRefused(request.serviceId, request.parent); });
    connect(m_permissions.get(), &PermissionBroker::captureGranted, m_manager.get(), &ServiceManager::protectCapture);
    connect(m_manager.get(), &ServiceManager::stateChanged, this, &HubApp::onServiceState);
    connect(m_manager.get(), &ServiceManager::sleepRefused, this, &HubApp::onSleepRefused);
    connect(m_manager.get(), &ServiceManager::fellAsleep, this, &HubApp::onFellAsleep);
    connect(m_manager.get(), &ServiceManager::lookBroke, this, &HubApp::onCheckBroke);
    connect(m_manager.get(), &ServiceManager::viewCreated, this, &HubApp::onViewCreated);
    connect(m_manager.get(), &ServiceManager::viewClosing, this, &HubApp::onViewClosing);
    connect(m_manager.get(), &ServiceManager::viewCreated, m_memory.get(), &MemoryStats::changed);
    connect(m_manager.get(), &ServiceManager::viewClosing, m_memory.get(), &MemoryStats::changed);
    connect(m_manager.get(), &ServiceManager::activeViewChanged, this, &HubApp::presentPage);
    connect(m_manager.get(), &ServiceManager::activeViewChanged, m_pace.get(), qOverload<>(&PaceKeeper::review));
    connect(m_manager.get(), &ServiceManager::spareAppsChanged, m_memoryWatch.get(), &MemoryWatch::setActive);
    connect(m_memoryWatch.get(), &MemoryWatch::ranShort, m_manager.get(), [this]() { m_manager->sleepOldest(m_options.spareAfterMs); });
    connect(m_manager.get(), &ServiceManager::profileIdle, this, [this](const QString& id) { m_engine->releaseProfile(id); });
    connect(m_memory.get(), &MemoryStats::sampled, this, [this](const MemorySample& sample)
    {
        m_memoryByService = sample.services;
        m_memoryTotal = sample.total;
        m_memoryShell = sample.shell;
        scheduleRender();
    });
    startUpdates();

    // Any number of changes in one pass of the event loop draw once.
    m_renderTimer.setSingleShot(true);
    connect(&m_renderTimer, &QTimer::timeout, this, &HubApp::render);
    m_foldTimer.setSingleShot(true);
    connect(&m_foldTimer, &QTimer::timeout, this, &HubApp::showFoldedToasts);
    m_trayGuard.setInterval(m_options.trayGuardMs);
    connect(&m_trayGuard, &QTimer::timeout, this, &HubApp::watchTray);
    m_silenceTimer.setSingleShot(true);
    connect(&m_silenceTimer, &QTimer::timeout, this, [this]() { for (const QString& id : m_silence.keys()) { watchSilence(id); } });
    connect(&m_lookTimer, &QTimer::timeout, this, &HubApp::beatChecks);
    connect(m_engine.get(), &Engine::outdated, this, &HubApp::onEngineOutdated);
    m_quietTimer.setInterval(m_options.quietCheckMs);
    connect(&m_quietTimer, &QTimer::timeout, this, &HubApp::restartEngineWhenQuiet);
    m_stepAside.setSingleShot(true);
    connect(&m_stepAside, &QTimer::timeout, this, [this]() { if (dockMode() && m_dock) { m_dock->collapse(); } });
}

HubApp::~HubApp()
{
    m_closing = true;
    m_config->flush(); // Now, so that nothing that goes wrong while pages end can cost settings.
    m_renderTimer.stop();
    m_foldTimer.stop();
    m_silenceTimer.stop();
    m_lookTimer.stop();
    m_trayGuard.stop();
    m_quietTimer.stop();
    m_stepAside.stop();
    if (QCoreApplication* app = QCoreApplication::instance()) { app->removeEventFilter(this); }

    // Whoever could still call back goes quiet first.
    m_config->disconnect(this);
    m_manager->disconnect(this);
    m_downloads->cancelDialog();
    m_prompts->discardAll();
    m_wake.reset();
    m_motion.reset();
    m_portal.reset();
    m_updates.reset();
    m_memory.reset();
    m_memoryWatch.reset();
    m_pace.reset();
    m_notifier.reset();
    m_tray.reset();

    // Views: hosts give the page back, pop-outs take theirs with them, then the manager destroys the rest.
    if (m_main) { m_main->showPage(nullptr); }
    if (m_dock) { m_dock->showPage(nullptr); }
    m_popups.clear();
    for (const QPointer<PopupWindow>& window : std::exchange(m_popupWindows, {}))
    {
        if (!window) { continue; }
        window->disconnect(this);
        delete window.data();
    }
    m_manager.reset();

    m_dock.reset();
    m_stage.reset();
    delete m_retired.data();
    m_main.reset();

    m_config->flush();

    // Profiles go with the engine, after the last view and before QApplication. That can take a moment in which events
    // still arrive. What is queued for this object would find most of it gone.
    QCoreApplication::removePostedEvents(this);
    m_engine.reset();
}

// ---------------------------------------------------------------------------------------------------------- lifetime

void HubApp::start()
{
    m_config->load();
    ThemeHost::instance().apply(m_config->config().settings); // Before the first window, and before the first page asks for it.
    qApp->setProperty("iconsFolder", m_config->iconsFolder()); // Where the widgets find uploaded icons.
    findDockWay();
    followLoginItem();
    // "Start minimized" may come from the old app's settings. The start that copies them is by hand and has news to show.
    const bool minimized = m_config->config().settings.startMinimized && !m_config->importedFromElectron() && !m_options.startShown;
    m_startHidden = m_options.startHidden || minimized;
    QCoreApplication::instance()->installEventFilter(this);

    recallUpdates();
    if (m_options.standardProfile)
    {
        QTimer::singleShot(m_options.firstUpdateCheckMs, m_updates.get(), &Updater::check);
        m_updates->tidyLater();
    }
    // The open app's page exists before the window does, see applyWindowMode().
    startPages();
    applyWindowMode(m_startHidden);
    if (m_tray)
    {
        m_tray->setDockItem(!m_dockWay.problem.isEmpty() ? Tray::DockItem::Unavailable
                            : dockMode()                 ? Tray::DockItem::Show
                                                         : Tray::DockItem::Enter);
        // After the window exists: the answer may come at once, and without a tray it decides where a hidden window goes.
        m_tray->start(m_startHidden ? m_options.trayWaitMs : TrayWaitVisibleMs);
    }
    onConfigChanged();
    m_config->removeUnusedIcons();

    if (!m_config->loadProblem().isEmpty()) { showStatus(m_config->loadProblem(), Tone::Error); }
    else if (m_options.hadFrozen) { showStatus(words::hadFrozenBriefly(), Tone::Error); }
    else if (m_options.vaultHadStopped) { showStatus(words::folderHadStoppedBriefly(), Tone::Error); }
    else if (m_config->importedFromElectron()) { welcomeFromElectron(); }
    // Once: whoever keeps the folder on such a disk knows it by then, and it does not get better by itself.
    const bool isOpen = !m_options.folderWarning.isEmpty();
    if (m_config->loadProblem().isEmpty() && isOpen != m_config->config().settings.toldOfOpenFolder)
    {
        if (isOpen) { showStatus(m_options.folderWarning, Tone::Error); }
        m_config->update([&](HubConfig& config) { config.settings.toldOfOpenFolder = isOpen; });
    }
    if (!isOpen && m_config->loadProblem().isEmpty()) { tellWhatRuns(); }
    tellOfVault();
    if (!m_updates->ready().isEmpty()) { onUpdateChanged(); }
}

/** Those whose profile still has to be encrypted open once that is done, the one on screen first. */
void HubApp::startPages()
{
    ProfileVault* const vault = m_options.vault;
    m_manager->syncAtStart(m_config->config(), vault ? appsIn(vault->state().waiting) : QStringList());
    if (!vault) { return; }
    connect(vault, &ProfileVault::ready, this, [this](const QString& folder)
    {
        if (m_closing) { return; }
        QStringList ids = appsIn({ folder });
        ids.removeIf([this](const QString& id) { return m_clearing.contains(profileOf(id)); }); // Until the engine is done as well.
        m_manager->unlock(ids);
        scheduleRender();
    });
    connect(vault, &ProfileVault::changed, this, &HubApp::scheduleRender);
    connect(vault, &ProfileVault::keyChanged, this, &HubApp::onKeyChanged);
    connect(vault, &ProfileVault::turnedOn, this, &HubApp::onEncrypted);
    connect(vault, &ProfileVault::turnedOff, this, &HubApp::onDecrypting);
    connect(vault, &ProfileVault::roomFound, this, &HubApp::onRoomFound);
    QStringList first { ProfileVault::folderOf(m_config->config().settings.activeServiceId) };
    for (const Service& service : m_config->config().services) { if (service.enabled && service.keepAlive) { first.append(ProfileVault::folderOf(service.id)); } }
    vault->takeOver(first);
}

/** The apps whose profile is in one of these folders. */
QStringList HubApp::appsIn(const QStringList& folders) const
{
    QStringList ids;
    for (const Service& service : m_config->config().services) { if (folders.contains(ProfileVault::folderOf(service.id))) { ids.append(service.id); } }
    return ids;
}

/** Wherever it is. `done` as in Engine::deleteProfileData(). */
void HubApp::eraseProfile(const QString& id, std::function<void(bool)> done)
{
    if (!m_options.vault) { m_engine->deleteProfileData(id, std::move(done)); return; }
    m_options.vault->forget(ProfileVault::folderOf(id), [self = QPointer<HubApp>(this), id, done = std::move(done)]
    {
        if (self) { self->m_engine->deleteProfileData(id, done); }
    });
}

void HubApp::followLoginItem()
{
    if (!m_options.standardProfile) { return; }
    const bool wanted = m_config->config().settings.launchAtLogin;
    autostart::Item item = autostart::item();
    if (item == autostart::Item::Foreign)
    {
        // This copy has taken the place of the one the item names.
        if (!wanted || !autostart::setEnabled(true).isEmpty()) { return; }
        item = autostart::Item::On;
    }
    m_config->update([&](HubConfig& config) { config.settings.launchAtLogin = item == autostart::Item::On; });
}

void HubApp::welcomeFromElectron()
{
    const QString copied = u"Your apps and settings were copied from the previous Comms Hub. Sign in to each app once."_s;
    QStringList ids;
    QStringList names;
    for (const QString& id : { u"calendar"_s, u"tasks"_s })
    {
        const Service* added = service(id);
        if (added && !added->enabled) { ids.append(id); names.append(added->name); }
    }
    if (ids.isEmpty()) { showStatus(copied); return; }

    Question question;
    question.title = u"Comms Hub"_s;
    question.text = u"Your apps and settings are here"_s;
    question.detail = u"They were copied from the previous Comms Hub. Sign in to each app once.\n\n"_s
        + (ids.size() == 1 ? u"%1 is new here. Add it now, or later under \"Hidden\" in the settings."_s
                           : u"%1 are new here. Add them now, or later under \"Hidden\" in the settings."_s).arg(names.join(u" and "_s));
    question.buttons = { u"Not now"_s, ids.size() == 1 ? u"Add it"_s : u"Add them"_s };
    m_prompts->ask(hostWindow(), question, this, [this, ids](const Answer& answer)
    {
        if (answer.button != 1) { return; }
        m_config->update([&](HubConfig& config)
        {
            for (Service& service : config.services) { service.enabled = service.enabled || ids.contains(service.id); }
        });
    });
}

void HubApp::reveal()
{
    if (m_closing) { return; }
    m_startHidden = false;
    leaveFullScreen();                                      // It would be in front of what the user has asked for.
    if (dockMode())
    {
        m_dock->setActive(true);
        m_dock->call();
        return;
    }
    ensureMainWindow();
    showMainWindow();
}

void HubApp::saveNow()
{
    if (m_mainHome) { m_mainHome->takeNow(); }
    m_config->flush();

    const QScopedValueRollback leaving(m_isLeaving, true);
    // The browser may be ended together with us, before it has written the latest sign-ins.
    QEventLoop waiting;
    bool isWritten = false;
    m_engine->writeSignIns([&isWritten, loop = QPointer<QEventLoop>(&waiting)]()
    {
        if (!loop) { return; }
        isWritten = true;
        loop->quit();
    });
    if (isWritten) { return; }
    QTimer::singleShot(SignInsBackstopMs, &waiting, &QEventLoop::quit);
    waiting.exec(QEventLoop::ExcludeUserInputEvents);
}

// ---------------------------------------------------------------------------------------------------- a newer engine

bool HubApp::isInUse()
{
    const QWidgetList windows = QApplication::topLevelWidgets();
    return QApplication::activeModalWidget()
        || std::any_of(windows.cbegin(), windows.cend(), [](const QWidget* window) { return window->isVisible() && window->isActiveWindow(); });
}

void HubApp::onEngineOutdated()
{
    if (m_closing || m_quietTimer.isActive()) { return; }
    m_quietChecks = 0;
    m_warnOutdatedAt = QDateTime::currentDateTimeUtc().addMSecs(m_options.outdatedWarningMs);
    m_quietTimer.start();
}

void HubApp::restartEngineWhenQuiet()
{
    // Edge moves on by itself when every page happens to be asleep.
    if (!m_engine->isOutdated()) { m_quietTimer.stop(); return; }
    if (const QDateTime now = QDateTime::currentDateTimeUtc(); now >= m_warnOutdatedAt)
    {
        m_warnOutdatedAt = now.addMSecs(m_options.outdatedWarningMs);
        showStatus(u"A security update of the browser engine is waiting. Quit Comms Hub and start it again to use it."_s, Tone::Error);
    }
    m_quietChecks = isInUse() ? 0 : m_quietChecks + 1;
    // The page of a check may be renewing its sign-in. The next time it is gone.
    if (m_quietChecks < QuietChecksToRestart || !m_looks.running().isEmpty()) { return; }
    m_quietChecks = 0;

    // As before sleep, every page may object, and one that does not answer does. A page in error has nothing to lose.
    QList<WebView*> pages;
    for (const QString& id : m_manager->loadedIds())
    {
        if (m_manager->state(id).status != ServiceStatus::Error) { pages.append(m_manager->view(id)); }
    }
    if (pages.isEmpty()) { restartEngine(); return; }
    struct Answers
    {
        qsizetype missing;
        bool objection = false;
    };
    const auto answers = std::make_shared<Answers>(Answers { pages.size() });
    for (WebView* page : std::as_const(pages))
    {
        page->queryGuestState(true, RestartAnswerMs, [self = QPointer<HubApp>(this), answers](const GuestState& guest)
        {
            if (!guest.answered || guest.holdsSomething()) { answers->objection = true; }
            if (--answers->missing == 0 && !answers->objection && self && !self->m_closing) { self->restartEngine(); }
        });
    }
}

void HubApp::restartEngine()
{
    // The user may have come back while the pages answered.
    if (!isInUse()) { m_manager->reopenPages([this]() { m_engine->restart(); }); }
}

// ----------------------------------------------------------------------------------------------------------- windows

PageHost* HubApp::host() const
{
    if (dockMode()) { return m_dock.get(); }
    return m_main.get();
}

QWidget* HubApp::hostWindow() const
{
    if (dockMode()) { return m_dock && m_dock->isExpanded() ? m_dock->window() : nullptr; }
    return m_main && m_main->isVisible() && !m_main->isMinimized() ? m_main.get() : nullptr;
}

bool HubApp::isViewing(const QString& serviceId) const
{
    const QWidget* window = hostWindow();
    return window && window->isActiveWindow() && m_config->config().settings.activeServiceId == serviceId;
}

void HubApp::ensureMainWindow()
{
    if (m_main) { return; }
    m_main.reset(MainWindow::create(*this));
    connect(m_main.get(), &MainWindow::closeRequested, this, &HubApp::onMainCloseRequested);
    QList<QRect> areas;
    for (const ScreenArea& screen : ScreenWatch::screens()) { areas.append(screen.workArea); }
    const int titleBar = MainWindow::drawsOwnTitleBar(m_config->config().settings) ? 0 : geometry::TitleBar;
    m_mainHome = new WindowHome(*m_main, *m_screens, geometry::mainPlace(m_config->config().mainWindow, areas, titleBar), titleBar);
    connect(m_mainHome, &WindowHome::moved, this, [this](const WindowPlacement& place)
    {
        m_config->update([&](HubConfig& config) { config.mainWindow = place; });
    });
    connect(m_main.get(), &MainWindow::sidebarToggled, this, &HubApp::updateMemorySampling);
    m_main->render(snapshot());
}

void HubApp::showMainWindow()
{
    m_trayGuard.stop();
    m_waitsForTray = false;
    bringForward(*m_main);
}

void HubApp::giveHome(QObject* shown)
{
    // Modal ones too: a question that nobody can see holds up the whole program. The dock places its windows itself.
    auto* const window = qobject_cast<QWidget*>(shown);
    if (!window || !window->isWindow() || window->testAttribute(Qt::WA_DontShowOnScreen)) { return; }
    if (window->windowType() != Qt::Window && window->windowType() != Qt::Dialog) { return; }
    if (window->findChild<WindowHome*>(QString(), Qt::FindDirectChildrenOnly) || window->findChild<FilmHome*>(QString(), Qt::FindDirectChildrenOnly)) { return; }
    // A page in full screen belongs to its screen, not to a place on it.
    if (window->isFullScreen()) { new FilmHome(*window, *m_screens); }
    else { new WindowHome(*window, *m_screens); }
}

void HubApp::releaseMainWindow()
{
    if (!m_main) { return; }
    m_mainHome->takeNow();
    m_main->showPage(nullptr);
    m_main->disconnect(this);
    m_main->hide();
    // The request to leave may have come from one of its own buttons.
    m_retired = m_main.release();
    m_retired->deleteLater();
}

void HubApp::applyWindowMode(bool hidden)
{
    leaveFullScreen();
    if (dockMode())
    {
        if (m_main) { m_main->showPage(nullptr); }
        if (!m_dock)
        {
            m_dock.reset(DockUi::create(*this, *m_stage, nullptr));
            connect(m_stage.get(), &DockStage::dialogOpens, this, &HubApp::leaveFullScreen);
            connect(m_dock.get(), &DockUi::expandedChanged, this, [this](bool expanded)
            {
                m_stepAside.stop();
                if (expanded) { markSeen(m_config->config().settings.activeServiceId); }
            });
            connect(m_dock.get(), &DockUi::bubbleResized, this, [this](const QSize& size)
            {
                m_config->update([&](HubConfig& config) { config.settings.bubbleSize = size; });
            });
        }
        m_dock->render(snapshot());
        presentPage();                                      // See below.
        m_dock->setActive(true, !hidden);
        releaseMainWindow();
        m_trayGuard.stop();
    }
    else
    {
        if (m_dock)
        {
            m_dock->showPage(nullptr);
            m_dock->setActive(false);
            releaseDock();
        }
        ensureMainWindow();
        // Before the window is shown: one that gets its first web view later is taken away and made anew, for all to see.
        presentPage();
        if (!hidden) { showMainWindow(); }
    }
    m_presented.clear();                                    // In another window it is new.
    presentPage();
    updateMemorySampling();
    scheduleRender();
}

void HubApp::onTrayReady(bool available)
{
    if (dockMode() || !m_main || m_main->isVisible() || !std::exchange(m_startHidden, false)) { return; }
    // Hidden was only possible as long as there is a way back.
    if (available) { m_trayGuard.start(); }
    else { goToTaskbar(); }
}

void HubApp::goToTaskbar()
{
    m_main->showMinimized();
    m_waitsForTray = true;
}

void HubApp::watchTray()
{
    // The desktop's tray can go away while the app sits in it, on GNOME with every locked screen. Then the taskbar is the
    // way back, until the tray returns. A window that somebody has opened since stays where it is.
    const bool waits = m_waitsForTray && m_main && m_main->isMinimized();
    if (dockMode() || !m_main || (m_main->isVisible() && !waits)) { m_trayGuard.stop(); return; }
    const bool available = m_tray && m_tray->isActive();
    if (!waits && !available) { goToTaskbar(); }
    if (!waits || !available) { return; }
    m_waitsForTray = false;
    m_main->hide();
    m_trayGuard.start();
}

void HubApp::onMainCloseRequested()
{
    if (!m_config->config().settings.closeToTray || !m_tray || !m_tray->isActive()) { quit(); return; }
    m_mainHome->takeNow();
    m_main->hide();
    m_trayGuard.start();
}

void HubApp::presentPage()
{
    PageHost* page = host();
    if (!page || m_closing) { return; }
    const QString active = m_config->config().settings.activeServiceId;
    const ServiceState state = m_manager->state(active);
    WebView* view = m_manager->activeView();
    if (m_searched && m_searched != view)
    {
        m_searched->find({}, true);
        m_searched.clear();
    }
    leaveStaleFullScreen();
    if (view && !state.blank)
    {
        const bool isNew = std::exchange(m_presented, view) != view;
        page->showPage(view->widget());
        // Who went on to something else while the page was loading stays there.
        const QWidget* focus = QApplication::focusWidget();
        const bool inPage = focus == view->widget() || view->widget()->isAncestorOf(focus);
        const bool stays = std::exchange(m_awaited, {}) == active && focus && !inPage && focus != m_focusBefore;
        // This also runs when another app has fallen asleep, and then nobody has asked for this page. Behind the settings nobody
        // sees who gets what is typed; there it has to wait until it is uncovered.
        const bool isCovered = !dockMode() && m_main && m_main->isPageCovered();
        if (const QWidget* window = hostWindow(); isNew && !stays && !isCovered && window && window->isActiveWindow()) { view->focusPage(); }
        if (const Service* owner = isNew ? service(active) : nullptr) { offerHeldDownloads(*owner); }
        return;
    }

    m_presented.clear();
    const Service* selected = service(active);
    PagePlaceholder content;
    if (selected && selected->enabled)
    {
        const QString name = selected->name;
        content.service = *selected;
        content.address = format::shortHost(selected->url);
        content.busy = state.status != ServiceStatus::Error;
        if (content.busy)
        {
            content.title = (state.woken || state.status == ServiceStatus::Sleeping ? u"Waking "_s : u"Opening "_s) + name;
            const bool isWaiting = m_options.vault && m_options.vault->state().waiting.contains(ProfileVault::folderOf(active));
            content.body = isWaiting ? words::encrypting(name) : content.address;
        }
        else
        {
            content.title = state.offline ? u"Can't reach "_s + name : name + u" didn't load"_s;
            content.body = words::didNotLoad(state, name);
            // While offline, "net::ERR_…" says no more than the heading does. And what needs room is in the sentence.
            if (!state.offline && state.reason != LoadFailure::NoRoom && content.body != state.error) { content.error = state.error; }
            content.offer = state.reason == LoadFailure::Damaged ? PagePlaceholder::Offer::StartAfresh : PagePlaceholder::Offer::Retry;
        }
    }
    page->showPlaceholder(content, view ? view->widget() : nullptr);
    if (m_awaited == active) { return; }
    m_awaited = active;
    m_focusBefore = QApplication::focusWidget();
}

bool HubApp::eventFilter(QObject* watched, QEvent* event)
{
    if (watched->isWindowType() && isInput(*event)) { renderDue(); } // Before the window looks for the button that is meant.
    switch (event->type())
    {
    case QEvent::Quit:
        // The session ends. Qt would ask every window to close first, and the dock's never do. Nobody is there to answer.
        if (watched == QCoreApplication::instance()) { quitNow(); return true; }
        break;
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    {
        const auto* widget = qobject_cast<QWidget*>(watched);
        const QWidget* window = widget ? widget->window() : nullptr;
        const bool ours = window && (window == m_main.get() || (m_dock && window == m_dock->window()));
        if (!ours || QApplication::activeModalWidget() || QApplication::activePopupWidget()) { break; }
        // Inside the page the engine reports keys through keyPressed(), which must not see them twice.
        WebView* view = m_manager->activeView();
        const QWidget* page = view ? view->widget() : nullptr;
        if (page && (page == widget || page->isAncestorOf(widget))) { break; }
        if (event->type() == QEvent::KeyPress)
        {
            const auto* key = static_cast<QKeyEvent*>(event);
            if (runShortcut(key->key(), key->modifiers(), key->isAutoRepeat())) { return true; }
            break;
        }
        const Qt::MouseButton button = static_cast<QMouseEvent*>(event)->button();
        if (button == Qt::BackButton) { uncoverPage(); goBack(); return true; }
        if (button == Qt::ForwardButton) { uncoverPage(); goForward(); return true; }
        break;
    }
    case QEvent::WindowActivate:
        if (watched == m_main.get() || (m_dock && watched == m_dock->window()))
        {
            const Service* const open = service(m_config->config().settings.activeServiceId);
            if (open) { markSeen(open->id); }
            if (const auto held = open ? m_held.find(open->id) : m_held.end(); held != m_held.end() && held->isMissed)
            {
                held->quietUntil.clear();
                offerHeldDownloads(*open);
            }
            checkForUpdatesAgain();
            tellOfSleep();
        }
        [[fallthrough]];
    case QEvent::WindowDeactivate:
        if (watched == m_main.get()) { updateMemorySampling(); }
        break;
    case QEvent::Show:
        giveHome(watched);
        [[fallthrough]];
    case QEvent::Hide:
    case QEvent::WindowStateChange:
        if (watched == m_main.get())
        {
            m_waitsForTray = m_waitsForTray && m_main->isMinimized();
            // Queued: the window has not finished changing yet.
            QMetaObject::invokeMethod(this, &HubApp::updateMemorySampling, Qt::QueuedConnection);
        }
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

// --------------------------------------------------------------------------------------------------------- reactions

void HubApp::onConfigChanged()
{
    if (m_closing) { return; }
    const HubConfig& config = m_config->config();
    m_attention.removeIf([&](auto it) { return !service(it.key()); });
    if (m_tray && m_dockWay.problem.isEmpty()) { m_tray->setDockItem(dockMode() ? Tray::DockItem::Show : Tray::DockItem::Enter); }
    m_pace->setMaySlow(config.settings.slowUnusedPages && m_engine->canSlowPages());
    m_updates->setByItself(config.settings.installUpdates);
    m_looks.setApps(config.services, monotonicMs());
    m_manager->sync(config);
    // The number of a sleeping app is worth something only as long as somebody reads it again.
    for (const Service& service : config.services) { if (!isChecked(service) && !m_manager->view(service.id)) { setUnread(service.id, 0); } }
    followChecks();
    updateAttention();
    updateMemorySampling();
    scheduleRender();
}

void HubApp::onServiceState(const QString& id)
{
    followTakeover(id);
    const ServiceState state = m_manager->state(id);
    // What the last page counted is not known any more. Alerts did arrive, so they stay.
    if (state.signedOut) { setUnread(id, 0); }
    if (m_sleepAsked.contains(id))
    {
        // Only what can end "Sleep now" is an outcome. A refusal comes by itself, see onSleepRefused().
        const bool overtaken = state.protection == Protection::Popup || state.protection == Protection::Active
            || state.status == ServiceStatus::Disabled || state.status == ServiceStatus::Error;
        const Service* owner = service(id);
        if (state.status == ServiceStatus::Sleeping && owner)
        {
            showStatus(isChecked(*owner) ? words::isNowChecked(*snapshot().find(id)) : words::fellAsleep(*owner));
        }
        if (state.status == ServiceStatus::Sleeping || overtaken) { m_sleepAsked.remove(id); }
    }
    if (id == m_config->config().settings.activeServiceId && (!m_presented || m_presented != m_manager->activeView())) { presentPage(); }
    watchSilence(id);
    scheduleRender();
}

void HubApp::watchSilence(const QString& id)
{
    const Service* owner = service(id);
    const ServiceState state = m_manager->state(id);
    const bool failed = state.status == ServiceStatus::Error;
    const bool works = state.hasView && !state.blank && !state.signedOut && !failed && state.status != ServiceStatus::Loading;
    if (!owner || !owner->enabled || works) { m_silence.remove(id); return; }

    Silence& silence = m_silence[id];
    if (!std::exchange(silence.failed, failed) && failed) { ++silence.failures; }
    const qint64 now = monotonicMs();
    if (!state.signedOut) { silence.signedOutAt.reset(); }
    else if (!silence.signedOutAt) { silence.signedOutAt = now; }
    if (silence.told || !(owner->keepAlive || (state.signedOut && isChecked(*owner)))) { return; }

    // A page that is tried again by itself gets two more attempts, a sign-in page the time to pass by.
    const qint64 left = silence.signedOutAt ? *silence.signedOutAt + m_options.signedOutMs - now : 0;
    if (left > 0 && (!m_silenceTimer.isActive() || m_silenceTimer.remainingTime() > left)) { m_silenceTimer.start(static_cast<int>(left)); }
    const bool gone = silence.signedOutAt && left <= 0;
    if (!gone && !(failed && (state.givenUp || silence.failures >= AttemptsBeforeAlert))) { return; }
    silence.told = true;
    if (!isViewing(id)) { tellSilence(*owner, words::silent(*owner, gone)); } // Else the page says it itself.
}

void HubApp::tellSilence(const Service& owner, const QString& text)
{
    const QString id = owner.id;
    const bool shown = owner.notifications.desktopEnabled
        && showToast({ id, u"silent"_s, u"Comms Hub"_s, text, true, [this, id]() { activate(id); reveal(); }, {} });
    if (!shown) { showStatus(text); }
}

void HubApp::onSleepRefused(const QString& id, Protection why)
{
    m_sleepAsked.remove(id);
    const Service* owner = service(id);
    if (!owner || m_closing) { return; }
    showStatus(words::cannotSleep(owner->name, isDownloading(id) ? u"a download is running"_s : words::refusal(why)));
}

void HubApp::onFellAsleep(const QString& id)
{
    if (!m_dozedOff.contains(id)) { m_dozedOff.append(id); }
    tellOfSleep();
}

const Service* HubApp::unsaidSleeper() const
{
    if (m_closing || monotonicMs() < m_sleepQuietUntil || !m_config->config().settings.notificationsEnabled) { return nullptr; }
    // In a window that lies behind another one nobody would read it. And whatever else is to be said is more important.
    const QWidget* window = hostWindow();
    if (!window || !window->isActiveWindow() || !m_films.isEmpty() || m_news || host()->hasStatus()) { return nullptr; }
    for (const QString& id : m_dozedOff)
    {
        const Service* owner = service(id);
        if (!owner || owner->toldOfSleep || !owner->notifications.desktopEnabled || !words::hasAlerts(*owner) || isChecked(*owner)) { continue; }
        // Since then it may have been opened, put to sleep by the user or hidden.
        const ServiceState state = m_manager->state(id);
        if (state.status == ServiceStatus::Sleeping && !state.manuallySlept && !state.signedOut) { return owner; }
    }
    return nullptr;
}

void HubApp::tellOfSleep()
{
    if (!unsaidSleeper()) { return; }
    whenNobodyShares([this]()
    {
        const Service* owner = unsaidSleeper();
        if (!owner) { return; }
        const QString id = owner->id;
        const QString text = words::fellAsleep(*owner, true);
        m_sleepQuietUntil = monotonicMs() + m_options.sleepLineMs;
        updateService(id, [](Service& service) { service.toldOfSleep = true; });
        showStatus(text, Tone::Info, { u"Stay awake"_s, [this, id]()
        {
            if (const Service* wanted = service(id); wanted && wanted->enabled) { setWhenUnused(id, WhenUnused::StayAwake); }
        } });
    });
}

void HubApp::scheduleRender()
{
    if (!m_closing && !m_renderTimer.isActive()) { m_renderTimer.start(0); }
}

void HubApp::render()
{
    if (PageHost* page = host()) { page->render(snapshot()); }
}

void HubApp::renderDue()
{
    if (!m_renderTimer.isActive()) { return; }
    m_renderTimer.stop();
    render();
}

HubSnapshot HubApp::snapshot() const
{
    const HubConfig& config = m_config->config();
    HubSnapshot shot;
    shot.services.reserve(config.services.size());
    for (const Service& service : config.services)
    {
        ServiceRow row;
        row.service = service;
        row.state = m_manager->state(service.id);
        row.badge = badgeFor(service, &row.badgeIsAlerts);
        const WebView* view = m_manager->view(service.id);
        row.memoryBytes = view ? m_memoryByService.value(service.id, -1) : -1;
        if (view && url::isWeb(view->url()))
        {
            row.pageOrigin = QUrl(url::originOf(view->url()));
            row.pageIsForeign = !isOwnSite(view->url(), service) && !url::isSignInPage(view->url(), service);
        }
        row.hasRememberedPermissions = !config.permissions.value(service.id).isEmpty();
        row.isChecked = isChecked(service);
        row.checkPause = m_lookPause;
        row.cantBeChecked = m_looks.isStuck(service.id);
        shot.services.append(row);
    }
    shot.programs = config.programs;
    shot.activeId = config.settings.activeServiceId;
    shot.settings = config.settings;
    shot.totalMemoryBytes = m_memoryTotal;
    shot.shellMemoryBytes = m_memoryShell;
    shot.update = m_updates->info();
    shot.dockUnavailableReason = m_dockWay.problem;
    shot.dockSupported = m_dockWay.problem.isEmpty();
    shot.dockNote = m_dockWay.note;
    shot.autostartSupported = m_options.standardProfile;
    shot.canSlowPages = m_engine->canSlowPages();
    shot.protection = protection();
    shot.version = QString::fromLatin1(version());
    shot.engine = m_engine->description();
    shot.engineLacksFixes = m_engine->lacksFixes();
    return shot;
}

int HubApp::badgeFor(const Service& service, bool* alerts) const
{
    *alerts = false;
    if (!service.enabled) { return 0; }
    const Attention attention = m_attention.value(service.id);
    if (service.notifications.badgeEnabled && service.badgeFromTitle && attention.unreadInTitle > 0) { return attention.unreadInTitle; }
    *alerts = attention.unseenAlerts > 0;
    return attention.unseenAlerts;
}

void HubApp::updateAttention()
{
    int total = 0;
    bool alerts = false;
    for (const Service& service : m_config->config().services) { total += badgeFor(service, &alerts); }
    if (m_tray) { m_tray->setUnread(total); }
    if (m_taskbar) { m_taskbar->setCount(total); }
    scheduleRender();
}

void HubApp::markSeen(const QString& id)
{
    const auto known = m_attention.find(id);
    if (known == m_attention.end() || known->unseenAlerts == 0) { return; }
    known->unseenAlerts = 0;
    updateAttention();
}

void HubApp::forgetAlerts(const QString& id)
{
    markSeen(id);
    m_throttle.forget(id);
    if (m_notifier) { m_notifier->forget(id); }
}

void HubApp::updateMemorySampling()
{
    using Watched = MemoryStats::Watched;
    const bool watched = !m_closing && !dockMode() && hostWindow() && m_main->isSidebarOpen();
    m_memory->watch(!watched ? Watched::No : m_main->isActiveWindow() ? Watched::Closely : Watched::Aside);
}

bool HubApp::runShortcut(int qtKey, Qt::KeyboardModifiers modifiers, bool autoRepeat)
{
    const std::optional<Shortcut> shortcut = resolveShortcut(qtKey, modifiers, autoRepeat);
    if (!shortcut) { return false; }
    // Queued: this may run inside the engine's own key handling, and most actions replace or reload the page.
    QMetaObject::invokeMethod(this, [this, wanted = *shortcut]() { runShortcutAction(wanted); }, Qt::QueuedConnection);
    return true;
}

void HubApp::runShortcutAction(const Shortcut& shortcut)
{
    const HubConfig& config = m_config->config();
    const QString active = config.settings.activeServiceId;
    const QStringList ids = enabledIds(config);
    const Service* selected = service(active);
    const double zoom = selected ? selected->zoom : 1.0;
    switch (shortcut.action)
    {
    case Shortcut::Action::SelectIndex:
        if (const QString id = railIds(config).value(shortcut.value); programs::byId(id)) { openProgram(id); }
        else { activate(id); }
        break;
    case Shortcut::Action::Cycle:
        if (!ids.isEmpty())
        {
            const qsizetype current = ids.indexOf(active);
            const qsizetype next = current < 0 ? (shortcut.value < 0 ? ids.size() - 1 : 0) : (current + shortcut.value + ids.size()) % ids.size();
            activate(ids.at(next));
        }
        break;
    case Shortcut::Action::Reload: uncoverPage(); reload(false); break;
    case Shortcut::Action::HardReload: uncoverPage(); reload(true); break;
    case Shortcut::Action::ZoomIn: setZoom(active, zoom + 0.1); break;
    case Shortcut::Action::ZoomOut: setZoom(active, zoom - 0.1); break;
    case Shortcut::Action::ZoomReset: setZoom(active, 1.0); break;
    case Shortcut::Action::Find:
        if (!hostWindow() || !m_films.isEmpty()) { reveal(); }
        renderDue();                                        // Else the bar is still the last app's, and goes with it.
        if (PageHost* page = host(); page && m_manager->activeView() && !page->openFind()) { m_manager->activeView()->pressFind(); }
        break;
    case Shortcut::Action::Back: uncoverPage(); goBack(); break;
    case Shortcut::Action::Forward: uncoverPage(); goForward(); break;
    case Shortcut::Action::DevTools: openDevTools(); break;
    case Shortcut::Action::ToggleSettings: if (m_main) { m_main->toggleSidebar(); } break;
    case Shortcut::Action::Swallow: break;
    }
}

// ---------------------------------------------------------------------------------------------------------- messages

void HubApp::showStatus(const QString& text, Tone tone, const StatusAction& action, const QString& about)
{
    if (m_closing || text.isEmpty()) { return; }
    if (hostWindow()) { host()->showStatus(text, tone, action, about); return; }
    // Nobody would see an error in a hidden window. Plain news is not worth a notification.
    if (tone == Tone::Error) { showToast({ {}, u"status"_s, u"Comms Hub"_s, text, true, {}, {} }); }
}

bool HubApp::showToast(Toast toast, bool evenWhenOff)
{
    if (!m_notifier || (!evenWhenOff && !m_config->config().settings.notificationsEnabled)) { return false; }
    m_notifier->show(std::move(toast));
    return true;
}

// ----------------------------------------------------------------------------------------------------------- actions

const Service* HubApp::service(const QString& id) const
{
    const QList<Service>& all = m_config->config().services;
    const auto it = std::find_if(all.cbegin(), all.cend(), [&](const Service& service) { return service.id == id; });
    return it == all.cend() ? nullptr : &*it;
}

void HubApp::updateService(const QString& id, const std::function<void(Service&)>& edit)
{
    m_config->update([&](HubConfig& config)
    {
        for (Service& service : config.services) { if (service.id == id) { edit(service); } }
        repairSelection(config);
    });
}

void HubApp::activate(const QString& id)
{
    const Service* wanted = service(id);
    if (!wanted || !wanted->enabled) { return; }
    m_stepAside.stop();                                     // The user stays here after all.
    uncoverPage();
    m_config->update([&](HubConfig& config) { config.settings.activeServiceId = id; });
    if (m_options.vault) { m_options.vault->takeNext(ProfileVault::folderOf(id)); }
    markSeen(id);
}

void HubApp::uncoverPage()
{
    if (m_main) { m_main->uncoverPage(); }
}

void HubApp::selectService(const QString& id)
{
    activate(id);
    if (dockMode() && m_dock) { m_dock->expand(); }
}

void HubApp::reorderServices(const QStringList& ids)
{
    m_config->update([&](HubConfig& config)
    {
        // Apps the list does not name keep their place behind the ones it does; unknown names are ignored.
        const auto place = [&](const Service& service) { const qsizetype at = ids.indexOf(service.id); return at < 0 ? ids.size() : at; };
        std::stable_sort(config.services.begin(), config.services.end(), [&](const Service& a, const Service& b) { return place(a) < place(b); });
        config.programs = programs::placedBy(ids, idsOf(config.services), config.programs);
    });
}

QString HubApp::saveService(const ServiceDraft& draft)
{
    const Service* existing = service(draft.id);
    if (!draft.id.isEmpty() && !existing) { return u"This app no longer exists."_s; }
    Service next = existing ? *existing : Service();
    const bool isNew = !existing;

    next.name = draft.name.simplified().left(MaxNameLength);
    if (next.name.isEmpty()) { return u"Enter a name."_s; }
    // An address that was not touched stays valid even if today's rules would refuse it.
    const bool sameAddress = existing && draft.address.trimmed() == existing->url.toString();
    if (!sameAddress)
    {
        const url::NormalizedAddress address = url::normalizeServiceAddress(draft.address);
        if (address.url.isEmpty()) { return address.error.isEmpty() ? u"Enter a valid address."_s : address.error; }
        next.url = address.url;
    }
    if (!draft.iconFile.isEmpty())
    {
        QString error;
        const QString adopted = m_config->adoptIcon(draft.iconFile, &error);
        if (adopted.isEmpty()) { return u"Couldn't use that icon. "_s + error; }
        next.icon = adopted;
    }
    else if (!draft.icon.isEmpty()) { next.icon = draft.icon; }
    else if (isNew) { next.icon = u"builtin:globe"_s; }
    next.enabled = draft.enabled;
    if (isNew) { next.id = u"app-"_s + QUuid::createUuid().toString(QUuid::Id128); }

    // A new address and hiding close the page, so they wait for the answer. The rest is saved at once.
    const Service wanted = next;
    const bool moves = existing && existing->url != wanted.url;
    // Another page of the same site is no reason to sign in again.
    const bool isOtherSite = moves && url::originOf(existing->url) != url::originOf(wanted.url);
    const bool closes = existing && existing->enabled && (moves || !wanted.enabled);
    if (closes)
    {
        next.url = existing->url;
        next.enabled = true;
    }

    m_config->update([&](HubConfig& config)
    {
        if (isNew) { config.services.append(next); }
        for (Service& service : config.services) { if (service.id == next.id) { service = next; } }
        if (isNew && next.enabled) { config.settings.activeServiceId = next.id; }
        repairSelection(config);
    });
    if (!service(next.id)) { return u"There is no room for another app. Remove one first."_s; }
    m_config->removeUnusedIcons();
    const auto finish = [this, wanted, moves, isOtherSite]()
    {
        if (!service(wanted.id)) { return; }
        if (!wanted.enabled) { forgetAlerts(wanted.id); }
        if (isOtherSite) { m_engine->forgetSession(wanted.id); }
        updateService(wanted.id, [&](Service& service)
        {
            service.url = wanted.url;
            service.enabled = wanted.enabled;
        });
        if (moves) { setUnread(wanted.id, 0); }
        showStatus(u"Saved %1."_s.arg(wanted.name));
    };
    if (isNew && next.enabled) { uncoverPage(); }
    if (isNew) { showStatus(u"Added %1."_s.arg(next.name)); }
    else if (!closes) { finish(); }
    else
    {
        askIfBusy({ .key = wanted.id, .question = (wanted.enabled ? u"Change the address of %1?"_s : u"Hide %1?"_s).arg(format::singleLine(wanted.name, MaxNameLength)),
                    .button = wanted.enabled ? u"Change it"_s : u"Hide"_s, .pages = pagesOf(wanted.id), .downloads = downloadsLost({ wanted.id }), .then = finish });
    }
    return {};
}

void HubApp::removeService(const QString& id, bool deleteData)
{
    const Service* target = service(id);
    if (!target) { return; }
    if (target->builtIn) { setServiceEnabled(id, false); return; }
    askIfBusy({ .key = id, .question = u"Remove %1?"_s.arg(format::singleLine(target->name, MaxNameLength)), .button = u"Remove"_s, .pages = pagesOf(id),
                .downloads = deleteData ? downloadsOf({ id }) : downloadsLost({ id }), .then = [this, id, deleteData]() { removeNow(id, deleteData); } });
}

void HubApp::removeNow(const QString& id, bool deleteData)
{
    const Service* target = service(id);
    if (!target) { return; }
    const QString name = target->name;

    closePopups(id);
    forgetAlerts(id);
    m_permissions->forget(id);
    m_sleepAsked.remove(id);
    m_config->update([&](HubConfig& config)
    {
        const QStringList before = programs::railOrder(idsOf(config.services), config.programs);
        config.services.removeIf([&](const Service& service) { return service.id == id; });
        config.programs = programs::placedBy(before, idsOf(config.services), config.programs);
        config.permissions.remove(id);
        repairSelection(config);
    });
    m_config->removeUnusedIcons();
    showStatus(u"Removed %1."_s.arg(name));

    if (!sharingProfile(id).isEmpty()) { return; }
    m_engine->forgetSession(id);
    if (!deleteData) { return; }
    // The page is closing by now; the engine deletes only after it has gone.
    eraseProfile(id, [self = QPointer<HubApp>(this), name](bool ok)
    {
        if (self && !ok) { self->showStatus(words::dataLeft(name), Tone::Error); }
    });
}

void HubApp::setServiceEnabled(const QString& id, bool enabled)
{
    const Service* target = service(id);
    if (!target || target->enabled == enabled) { return; }
    const QString name = target->name;
    if (!enabled)
    {
        askIfBusy({ .key = id, .question = u"Hide %1?"_s.arg(format::singleLine(name, MaxNameLength)), .button = u"Hide"_s, .pages = pagesOf(id),
                    .downloads = downloadsLost({ id }), .then = [this, id]() { hideNow(id); } });
        return;
    }
    updateService(id, [](Service& service) { service.enabled = true; });
    showStatus(words::isBack(name));
}

void HubApp::hideNow(const QString& id)
{
    const Service* target = service(id);
    if (!target || !target->enabled) { return; }
    const QString name = target->name;
    closePopups(id);
    forgetAlerts(id);
    updateService(id, [](Service& service) { service.enabled = false; }); // Shown again, it is as it was.
    showStatus(words::hid(name));
}

void HubApp::setWhenUnused(const QString& id, WhenUnused way)
{
    updateService(id, [&](Service& service)
    {
        service.keepAlive = way == WhenUnused::StayAwake;
        service.shortChecks = way == WhenUnused::Check;
    });
    if (way == WhenUnused::Check && m_looks.beat() != 0) { mayCheckNow(); } // If it has to wait, it says so at once.
}

void HubApp::setServiceNotifications(const QString& id, const NotificationSettings& settings)
{
    updateService(id, [&](Service& service) { service.notifications = settings; });
    updateAttention();
}

void HubApp::setZoom(const QString& id, double factor)
{
    // On the 10 % grid, so repeated steps never drift.
    updateService(id, [&](Service& service) { service.zoom = std::clamp(qRound(factor * 10.0) / 10.0, 0.5, 2.0); });
}

void HubApp::sleepService(const QString& id)
{
    const Service* target = service(id);
    if (!target || !m_manager->view(id)) { return; }
    const QString name = target->name;
    if (id == m_config->config().settings.activeServiceId)
    {
        showStatus(words::cannotSleep(name, words::refusal(Protection::Active)));
        return;
    }
    if (isDownloading(id)) { showStatus(words::cannotSleep(name, u"a download is running"_s)); return; }

    const int windows = m_popupGate.openCount(id);
    if (windows == 0)
    {
        m_sleepAsked.insert(id);
        if (!m_manager->sleep(id)) { m_sleepAsked.remove(id); showStatus(words::cannotSleep(name)); }
        return;
    }
    Question question;
    question.title = u"Put app to sleep"_s;
    question.text = (windows == 1 ? u"Close %1's open window and put it to sleep?"_s : u"Close %1's open windows and put it to sleep?"_s).arg(name);
    question.detail = u"They are closed first. If one holds something unsaved, such as an unsent message, the app stays awake."_s;
    question.buttons = { u"Cancel"_s, u"Close windows and sleep"_s };
    m_prompts->ask(hostWindow(), question, this, [this, id](const Answer& answer) { if (answer.button == 1) { sleepClosingPopups(id); } });
}

void HubApp::sleepClosingPopups(const QString& id)
{
    // The app's own page too, or its windows would be closed for nothing.
    const QPointer<WebView> own = m_manager->view(id);
    askPages(pagesOf(id), PopupAnswerMs, [this, id, own](const QList<Asked>& pages)
    {
        const Service* target = service(id);
        if (!target) { return; }
        QString refusal;                                    // Of the page itself or of one of its windows.
        for (const Asked& one : pages)
        {
            if (!one.page || !refusal.isEmpty()) { continue; }
            const Protection why = atStake(one);
            if (one.page == own) { refusal = words::refusal(why); }
            else if (why == Protection::Capture) { refusal = u"one of its windows is in a call or sharing"_s; }
            // A window that is too busy to answer may hold anything.
            else if (why != Protection::None || !one.guest.answered) { refusal = u"one of its windows holds something unsaved"_s; }
        }
        if (!refusal.isEmpty())
        {
            showStatus(words::cannotSleep(target->name, refusal));
            return;
        }
        closePopups(id);
        m_sleepAsked.insert(id);
        if (!m_manager->sleep(id, true)) { m_sleepAsked.remove(id); }
    });
}

void HubApp::resetPermissions(const QString& id)
{
    const Service* target = service(id);
    if (!target) { return; }
    const QString name = target->name;
    // The pages that are open go on with the answers they have.
    if (WebView* view = m_manager->view(id)) { view->forgetPermissions(); }
    for (const Popup& popup : m_popups) { if (popup.serviceId == id && popup.view) { popup.view->forgetPermissions(); } }
    if (m_config->config().permissions.contains(id)) { m_config->update([&](HubConfig& config) { config.permissions.remove(id); }); }
    showStatus(u"Reset site permissions for %1. Other sites will ask again before using the camera or microphone. "
                "If one is using them now, reload the app to end that."_s.arg(name));
}

void HubApp::openInBrowser(const QString& id)
{
    const Service* target = service(id);
    if (!target) { return; }
    const WebView* view = m_manager->view(id);
    openLink(view && url::isWeb(view->url()) ? view->url() : target->url, u"shell"_s, target->name);
}

void HubApp::sendTestAlert(const QString& id)
{
    const Service* target = service(id);
    if (!target) { return; }
    const QString name = target->name;
    const ToastText text = cleanToast(name, u"%1 test alert"_s.arg(name), u"This is a sample notification from Comms Hub."_s);
    if (!isViewing(id)) { ++m_attention[id].unseenAlerts; updateAttention(); }
    Toast toast { id, u"test"_s, text.title, text.body, false, [this, id]() { activate(id); reveal(); }, {} };
    const bool shown = target->notifications.desktopEnabled && showToast(std::move(toast));
    showStatus(shown ? words::sentTest(name) : words::noTest(name, !m_config->config().settings.notificationsEnabled));
}

void HubApp::reload(bool bypassCache) { m_manager->reloadActive(bypassCache); }
void HubApp::reloadService(const QString& id)
{
    const Service* target = service(id);
    if (!target) { return; }
    const auto reload = [this, id]() { m_manager->reload(id, false); };
    WebView* page = m_manager->view(id);
    // The app in front asks for itself. What another one asks nobody would see, so it is answered for the user (PageMessages).
    if (!page || id == m_config->config().settings.activeServiceId) { reload(); return; }
    askIfBusy({ .key = id, .question = u"Reload %1?"_s.arg(format::singleLine(target->name, MaxNameLength)), .button = u"Reload"_s,
                .pages = { page }, .then = reload });
}
void HubApp::startAfresh(const QString& id)
{
    // Anybody may have got it to work meanwhile.
    if (m_manager->state(id).reason != LoadFailure::Damaged) { return; }
    if (m_options.vault) { m_options.vault->setAside(ProfileVault::folderOf(id)); }
    m_manager->reload(id, false);
}
void HubApp::goHome() { m_manager->goHome(); }
void HubApp::goBack() { if (WebView* view = m_manager->activeView()) { view->back(); } }
void HubApp::goForward() { if (WebView* view = m_manager->activeView()) { view->forward(); } }
void HubApp::openDevTools() { if (WebView* view = m_manager->activeView()) { view->openDevTools(); } }

void HubApp::find(const QString& text, bool forward)
{
    WebView* view = m_manager->activeView();
    if (!view) { return; }
    view->find(text, forward);
    m_searched = text.isEmpty() ? nullptr : view;
}

void HubApp::changeSettings(const Settings& settings)
{
    const Settings before = m_config->config().settings;
    Settings next = settings;
    // These two have actions of their own; a dialog that was open for a while must not undo them.
    next.activeServiceId = before.activeServiceId;
    next.windowMode = before.windowMode;
    if (next.launchAtLogin != before.launchAtLogin)
    {
        const QString problem = m_options.standardProfile ? autostart::setEnabled(next.launchAtLogin) : u"It is not available for this copy."_s;
        if (!problem.isEmpty())
        {
            next.launchAtLogin = before.launchAtLogin;
            showStatus(u"Couldn't change \"Start at login\". "_s + problem, Tone::Error);
        }
    }
    m_config->update([&](HubConfig& config) { config.settings = next; });
    // Later: the click came from a view that the new look takes away.
    if (next.theme != before.theme || next.appearance != before.appearance) { ThemeHost::instance().applyLater(next); }
    scheduleRender();
}

void HubApp::enterFullMode()
{
    m_startHidden = false;
    if (!dockMode()) { reveal(); return; }
    m_config->update([](HubConfig& config) { config.settings.windowMode = WindowMode::Full; });
    applyWindowMode(false);
}

} // namespace hub
