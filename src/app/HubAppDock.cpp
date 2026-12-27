/**
 * @file HubAppDock.cpp
 * @brief The dock's side of HubApp: whether this desktop has a place for it, the way there and back, and pages in full screen.
 *
 * The user's choice is kept where dock mode cannot work today: the full window is shown instead, and the next session may be
 * another one.
 */
#include "app/HubApp.h"

#include "app/Downloads.h"
#include "app/Prompts.h"
#include "core/ConfigStore.h"
#include "platform/ScreenWatch.h"
#include "platform/dock/DockStage.h"

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** True for every program there that uses X11. The full window uses Wayland and is not concerned. */
QString readableByOthers()
{
    return u"On this desktop, other X11 programs can read what is typed into the dock."_s;
}

} // namespace

std::unique_ptr<DockStage> HubApp::makeStage(QString* problem) const
{
    return m_options.dockStage ? m_options.dockStage(*m_screens, problem) : DockStage::create(*m_screens, problem);
}

void HubApp::findDockWay()
{
    QString problem;
    std::unique_ptr<DockStage> stage = makeStage(&problem);
    const bool throughX11 = !(m_options.dockPlatform ? m_options.dockPlatform() : DockStage::platformForDock()).isEmpty();
    m_dockWay.needsRestart = !stage && throughX11;
    m_dockWay.problem = stage || throughX11 ? QString() : problem;
    m_dockWay.note = throughX11 ? readableByOthers() : QString();
    // It listens to the desktop, so it is there only as long as there is a dock.
    if (m_config->config().settings.windowMode == WindowMode::Dock) { m_stage = std::move(stage); }
}

bool HubApp::dockMode() const
{
    return m_stage && m_config->config().settings.windowMode == WindowMode::Dock;
}

void HubApp::enterDockMode()
{
    QString problem = m_dockWay.problem;
    if (problem.isEmpty() && !m_stage && !m_dockWay.needsRestart) { m_stage = makeStage(&problem); }
    if (!problem.isEmpty()) { showStatus(problem, Tone::Error); return; }
    if (!m_stage) { askToRestartForDock(); return; }
    m_startHidden = false;
    m_config->update([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; });
    applyWindowMode(false);
}

/** Qt cannot change from Wayland to X11 while the program runs. */
void HubApp::askToRestartForDock()
{
    if (m_restartQuestion)
    {
        m_restartQuestion->raise();
        m_restartQuestion->activateWindow();
        return;
    }
    Question question;
    question.title = u"Dock mode"_s;
    question.text = u"Dock mode needs a restart of Comms Hub"_s;
    question.detail = u"Calls end and unsent text is lost.\n\n"_s + m_dockWay.note;
    question.buttons = { u"Restart"_s, u"Not now"_s };
    question.safeButton = 1;
    m_restartQuestion = m_prompts->ask(hostWindow(), question, this, [this](const Answer& answer)
    {
        if (answer.button != 0 || m_closing) { return; }
        m_config->update([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; });
        m_config->flush();
        m_downloads->cancelDialog();                        // As in quit().
        emit restartRequested();
    });
}

/** Later, because the user may have pressed a button of the dock. Its windows are gone by then. */
void HubApp::releaseDock()
{
    QMetaObject::invokeMethod(this, [this]
    {
        if (dockMode()) { return; }                         // Back again already.
        m_dock.reset();
        m_stage.reset();
    }, Qt::QueuedConnection);
}

void HubApp::followFullScreen(WebView& view)
{
    const auto note = [this, page = QPointer<WebView>(&view)](bool on)
    {
        if (m_closing) { return; }
        m_films.removeIf([&](const QPointer<WebView>& film) { return !film || film == page; });
        if (on) { m_films.append(page); }
        if (m_dock) { m_dock->setAway(!m_films.isEmpty()); }
    };
    connect(&view, &WebView::fullScreenChanged, this, note);
    connect(&view, &QObject::destroyed, this, [note] { note(false); });
}

void HubApp::leaveFullScreen()
{
    for (const QPointer<WebView>& film : QList(m_films)) { if (film) { film->leaveFullScreen(); } }
}

void HubApp::leaveStaleFullScreen()
{
    for (const QPointer<WebView>& film : QList(m_films))
    {
        if (film && film != m_manager->activeView() && !popupFor(*film)) { film->leaveFullScreen(); }
    }
}

} // namespace hub
