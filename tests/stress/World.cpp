/**
 * @file World.cpp
 * @brief See World.h. Goes through the program's own classes, or tells a page to do something.
 */
#include "World.h"

#include "Controls.h"
#include "ScreenSize.h"
#include "pages/Pages.h"

#include "app/HubApp.h"
#include "app/SingleInstance.h"
#include "core/ConfigStore.h"
#include "core/ServiceManager.h"
#include "ui/Format.h"
#include "ui/Motion.h"
#include "ui/ThemeHost.h"
#include "ui/Windows.h"

#include <QApplication>
#include <QProcess>

#include <array>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

constexpr std::array Screens { QSize(1920, 1080), QSize(1366, 768), QSize(1280, 720), QSize(1024, 640), QSize(1600, 900) };
constexpr std::array TextScales { 1.0, 1.25, 1.5 };
constexpr int BallastBytes = 60 * 1024 * 1024;

} // namespace

void World::draw(Dice& dice, Step& step) const
{
    const HubApp* hub = m_reach.hub();
    QStringList apps;
    if (hub) { for (const Service& service : hub->config().config().services) { if (service.enabled || dice.chance(20)) { apps.append(service.id); } } }
    step.app = apps.isEmpty() ? QString() : dice.oneOf(apps);
    step.event = dice.weighed<QString>({
        { 12, u"sleep"_s }, { 8, u"wake"_s }, { 6, u"idle"_s }, { 6, u"crash"_s }, { 5, u"hang"_s }, { 6, u"network"_s },
        { 12, u"title"_s }, { 6, u"flood"_s }, { 6, u"alert"_s }, { 3, u"alert flood"_s },
        { 5, u"camera"_s }, { 3, u"screen"_s }, { 4, u"notify"_s }, { 3, u"sign in"_s }, { 4, u"elsewhere"_s }, { 4, u"pop-out"_s }, { 4, u"full screen"_s },
        { 5, u"download"_s }, { 3, u"mail"_s }, { 3, u"draft"_s }, { 1, u"veto"_s }, { 2, u"close"_s },
        { 6, u"memory"_s }, { 6, u"theme"_s }, { 6, u"appearance"_s }, { 3, u"text size"_s }, { 3, u"screen size"_s }, { 2, u"motion"_s }, { 2, u"title bar"_s },
        { 3, u"second start"_s }, { 3, u"tray open"_s }, { 3, u"tray dock"_s }, { 1, u"tray quit"_s }, { 3, u"minimise"_s }, { 2, u"close window"_s },
        { 4, u"show app"_s }, { 4, u"hide app"_s }, { 3, u"order"_s }, { 3, u"width"_s } });
    step.value = dice.in(0, 999);
    if (step.event == "hang"_L1) { step.value = dice.in(500, 5000); }
    if (step.event == "title"_L1) { step.value = dice.weighed<int>({ { 2, 0 }, { 6, dice.in(1, 12) }, { 2, dice.in(90, 1200) }, { 1, -dice.in(10, 400) } }); }
}

void World::happen(const QString& event, const QString& app, int value)
{
    HubApp* const hub = m_reach.hub();
    if (!hub) { return; }
    const auto settings = [&](const auto& edit)
    {
        Settings all = hub->config().config().settings;
        edit(all);
        hub->changeSettings(all);
    };
    if (event == "sleep"_L1) { hub->sleepService(app); }
    else if (event == "wake"_L1) { hub->selectService(app); }
    else if (event == "idle"_L1) { hub->services().tick(); }
    else if (event == "network"_L1)
    {
        m_reach.pages->setNetwork(value % 2 == 0);
        if (value % 2 == 0) { hub->services().retryFailed(); }  // As when the desktop says that it is back.
        else { hub->reloadService(app); }
    }
    else if (event == "flood"_L1)
    {
        const QStringList apps = hub->services().loadedIds();
        for (int i = 0; i < 40; ++i) { for (const QString& one : apps) { m_reach.pages->tell(one, u"title"_s, (value + i) % 130); } }
    }
    else if (event == "alert flood"_L1) { for (int i = 0; i < 60; ++i) { m_reach.pages->tell(app, u"alert"_s, value + i); } }
    else if (event == "memory"_L1) { m_ballast = m_ballast.isEmpty() ? QByteArray(BallastBytes, 'x') : QByteArray(); }
    else if (event == "theme"_L1)
    {
        const auto& themes = ThemeHost::instance().themes();
        settings([&](Settings& all) { all.theme = themes.at(size_t(value) % themes.size()).id; });
    }
    else if (event == "appearance"_L1) { settings([&](Settings& all) { all.appearance = Appearance(value % 3); }); }
    else if (event == "text size"_L1)
    {
        *m_reach.textScale = TextScales.at(size_t(value) % TextScales.size());
        QEvent changed(QEvent::ThemeChange);                // What Qt sends when the system's font is another one.
        QApplication::sendEvent(qApp, &changed);
    }
    else if (event == "screen size"_L1) { if (m_reach.ownScreen) { setScreenSize(Screens.at(size_t(value) % Screens.size())); } }
    else if (event == "motion"_L1) { motion::setReduced(value % 3 == 0); }
    else if (event == "title bar"_L1) { settings([&](Settings& all) { all.systemTitleBar = !all.systemTitleBar; }); }
    else if (event == "second start"_L1) { QProcess::startDetached(QCoreApplication::applicationFilePath(), { u"--second-start"_s, m_reach.dataFolder }); }
    else if (event == "tray open"_L1) { hub->enterFullMode(); } // What the program connects the three entries of its tray menu to.
    else if (event == "tray dock"_L1) { if (hub->config().config().settings.windowMode == WindowMode::Dock) { hub->reveal(); } else { hub->enterDockMode(); } }
    else if (event == "tray quit"_L1)
    {
        m_quitAsked = true;
        hub->quit();
    }
    else if (event == "minimise"_L1) { if (hub->mainWindow()) { hub->mainWindow()->showMinimized(); } }
    else if (event == "scroll to"_L1) { scrollTo(app); }
    else if (event == "close window"_L1) { if (hub->mainWindow()) { hub->mainWindow()->close(); } }
    // What only the desktop offers: a window's own close button, the task bar, a shortcut to fetch a window back.
    else if (event == "close developer tools"_L1) { for (QWidget* window : windowsOnScreen()) { if (windowKind(window) == "developer tools"_L1) { window->close(); } } }
    else if (event == "close pop-out"_L1) { for (QWidget* window : QApplication::topLevelWidgets()) { if (qobject_cast<PopupWindow*>(window)) { window->close(); } } }
    else if (event == "reveal"_L1) { hub->reveal(); }
    else if (event == "to the middle"_L1) { for (QWidget* window : windowsOnScreen()) { if (windowKind(window) == "main"_L1) { window->move(20, 20); } } }
    else if (event == "show app"_L1) { hub->setServiceEnabled(app, true); }
    else if (event == "hide app"_L1) { if (hub->config().config().services.size() > 3) { hub->setServiceEnabled(app, false); } }
    else if (event == "order"_L1)
    {
        QStringList ids;
        for (const Service& service : hub->config().config().services) { ids.append(service.id); }
        ids.move(value % ids.size(), (value / 7) % ids.size());
        hub->reorderServices(ids);
        ids = format::railIds(hub->snapshot());
        if (value % 2 == 0) { hub->setFolders({ { .id = {}, .name = {}, .isOpen = value % 4 == 0, .apps = ids.mid(value % 5, 2 + value % 3) } }, {}); }
    }
    else if (event == "width"_L1)
    {
        MainWindow* const window = hub->mainWindow();
        if (window && window->isVisible() && !window->isMaximized() && !window->isMinimized()) { window->resize(700 + value, 520 + value / 3); }
    }
    else { m_reach.pages->tell(app, event, value); }
}

void World::calm()
{
    m_ballast.clear();
    m_reach.pages->setNetwork(true);
    motion::setReduced(false);
    if (*m_reach.textScale != 1.0) { happen(u"text size"_s, {}, 0); }
    if (m_reach.ownScreen) { restoreScreenSize(); }
}

int runSecondStart(int argc, char** argv, const QString& dataFolder)
{
    const QGuiApplication app(argc, argv);
    SingleInstance instance(dataFolder);
    return instance.claim() == SingleInstance::Role::Secondary ? 0 : 1;
}

} // namespace stress
