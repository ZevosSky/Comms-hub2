/**
 * @file HubAppUpdates.cpp
 * @brief What the user hears of a new version, and the restart that brings it. See Updater.h for how it gets here.
 *
 * One quiet line for each version, when the user is there to read it, and otherwise the settings and the tray's menu. Nothing
 * ever restarts by itself.
 */
#include "app/HubApp.h"

#include "app/Downloads.h"
#include "app/LinkOpener.h"
#include "app/Tray.h"
#include "app/Updater.h"
#include "core/ConfigStore.h"
#include "core/Version.h"
#include "ui/Words.h"
#include "update/Copy.h"

#include <algorithm>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int ShareAnswerMs = 600;
constexpr qint64 SayAgainMs = 7LL * 24 * 60 * 60 * 1000;    // For somebody who never quits.

QUrl pageOf(const QString& release)
{
    return QUrl(u"https://github.com/ZevosSky/Comms-hub2/releases/tag/v"_s + release);
}

} // namespace

void HubApp::startUpdates()
{
    Updater::Parts parts;
    if (m_options.updateParts) { parts = m_options.updateParts(); }
    else if (m_options.standardProfile) { parts = Updater::ownParts(m_options.dataFolder); } // The others take the files they find.
    if (!m_options.updateEndpoint.isEmpty()) { parts.endpoint = m_options.updateEndpoint; }
    parts.mayFetch = [this](std::function<void()> then) { whenNobodyShares(std::move(then)); };
    m_updates = std::make_unique<Updater>(std::move(parts));
    connect(m_updates.get(), &Updater::changed, this, &HubApp::onUpdateChanged);
    connect(m_updates.get(), &Updater::troubled, this, [this](const UpdateTroubles& troubles)
    {
        m_config->update([&](HubConfig& config)
        {
            config.settings.triedUpdate = troubles.tried;
            config.settings.alteredUpdate = troubles.altered;
        });
    });
}

void HubApp::recallUpdates()
{
    const Settings& settings = m_config->config().settings;
    m_updates->setTroubles({ settings.triedUpdate, settings.alteredUpdate });
    m_updates->setByItself(settings.installUpdates);
    m_alteredTold = settings.alteredUpdate;
}

void HubApp::whenNobodyShares(std::function<void()> then)
{
    const QList<WebView*> pages = everyPage();
    if (pages.isEmpty()) { then(); return; }
    struct Round { qsizetype missing = 0; bool shares = false; };
    const auto round = std::make_shared<Round>(Round { pages.size() });
    for (WebView* page : pages)
    {
        // A page that is closed meanwhile never answers. Then it is not now, but the next time.
        page->queryGuestState(false, ShareAnswerMs, [self = QPointer<HubApp>(this), round, then](const GuestState& guest)
        {
            round->shares = round->shares || guest.captures > 0;
            if (--round->missing == 0 && !round->shares && self && !self->m_closing) { then(); }
        });
    }
}

void HubApp::onUpdateChanged()
{
    const UpdateInfo& info = m_updates->info();
    const QString ready = m_updates->ready();
    if (m_tray) { m_tray->setReadyVersion(ready); }
    const bool isBusy = info.status == UpdateInfo::Status::Fetching || info.status == UpdateInfo::Status::Installing;
    if (!ready.isEmpty() && (m_installAsked || m_config->config().settings.readyUpdate != ready))
    {
        m_updateAsked = m_installAsked = false;             // This is the answer.
        // Also not once more in the next start. That one takes it, unless another copy runs, and then a restart would not help.
        m_config->update([&](HubConfig& config) { config.settings.readyUpdate = ready; });
        tellReady();
    }
    else if (!isBusy && std::exchange(m_installAsked, false))
    {
        showStatus(info.status == UpdateInfo::Status::Available ? info.message : words::updateNews(info), Tone::Error);
    }
    else if (info.status != UpdateInfo::Status::Checking && std::exchange(m_updateAsked, false))
    {
        const bool isTrouble = info.status == UpdateInfo::Status::Failed || info.status == UpdateInfo::Status::InstallFailed
            || info.status == UpdateInfo::Status::Altered;
        showStatus(words::updateNews(info), isTrouble ? Tone::Error : Tone::Info);
    }
    else if (info.status == UpdateInfo::Status::Altered && std::exchange(m_alteredTold, info.latestVersion) != info.latestVersion)
    {
        m_news = { words::updateNews(info), Tone::Error, {} };
        tellNews();
    }
    scheduleRender();
}

void HubApp::tellReady()
{
    m_readyToldAt = QDateTime::currentDateTimeUtc();
    const UpdateInfo& info = m_updates->info();
    m_news = { words::updateNews(info), Tone::Info, { words::restartLabel(info), [this]() { restartForUpdate(); } } };
    tellNews();
}

void HubApp::tellNews()
{
    // Not over a film or in the middle of a call. It waits until the user comes back to the window.
    if (!m_news || !hostWindow() || !m_films.isEmpty()) { return; }
    whenNobodyShares([this]()
    {
        if (!m_news || !hostWindow() || !m_films.isEmpty()) { return; }
        const News news = *std::exchange(m_news, std::nullopt);
        showStatus(news.text, news.tone, news.action);
    });
}

void HubApp::tellWhatRuns()
{
    if (!m_options.standardProfile) { return; }
    const QString current = QString::fromLatin1(version());
    const QString last = m_config->config().settings.lastVersion;
    if (last != current) { m_config->update([&](HubConfig& config) { config.settings.lastVersion = current; }); }

    const update::Copy& copy = update::ownCopy();
    const update::State state = copy.hasState() ? update::readState(copy.root) : update::State();
    const QString failed = QString::fromStdString(state.failed);
    if (!failed.isEmpty() && state.failed != state.told && compareVersions(failed, current) > 0)
    {
        const auto openPage = [this, failed]() { openLink(pageOf(failed), u"updates"_s, {}); };
        m_news = { words::wentBack(failed, current), Tone::Error, { u"Open release page"_s, openPage } };
        update::changeState(copy.root, [](update::State& now) { now.told = now.failed; return true; });
    }
    else if (!last.isEmpty() && compareVersions(current, last) > 0)
    {
        m_news = { u"Comms Hub is now %1."_s.arg(current), Tone::Info,
                   { u"What's new"_s, [this, current]() { openLink(pageOf(current), u"updates"_s, {}); } } };
    }
    tellNews();
}

// ----------------------------------------------------------------------------------------------------------- actions

void HubApp::checkForUpdates()
{
    m_updateAsked = true;
    m_updates->check();
}

void HubApp::checkForUpdatesAgain()
{
    if (m_options.standardProfile) { m_updates->checkIfDue(m_options.updateCheckMs); }
    if (!m_updates->ready().isEmpty() && m_readyToldAt.msecsTo(QDateTime::currentDateTimeUtc()) > SayAgainMs) { tellReady(); }
    else { tellNews(); }
}

void HubApp::openUpdatePage()
{
    const QUrl page = m_updates->releasePage();
    if (!isReleasePage(page)) { showStatus(u"No download is available right now."_s); return; }
    openLink(page, u"updates"_s, {});
}

void HubApp::installUpdate()
{
    m_updates->install();
    m_installAsked = m_updates->info().status == UpdateInfo::Status::Fetching;
}

void HubApp::restartForUpdate()
{
    if (m_closing || m_updates->ready().isEmpty()) { return; }
    m_news.reset();
    // A package first, since the password and the package manager can take minutes. What the user writes meanwhile is asked for as well.
    m_updates->finish([this]()
    {
        if (m_closing) { return; }
        // Before the question: that may bring the window back, and then it is not as the user had left it.
        const bool isHidden = dockMode() ? !m_dock : !m_main || !m_main->isVisible();
        askIfBusy({ .question = u"Restart Comms Hub?"_s, .button = u"Restart"_s, .pages = everyPage(), .downloads = m_running.size(), .fromAnywhere = true,
                    .then = [this, isHidden]() { leaveNow([this, isHidden]() { emit restartRequested(isHidden); }); } });
    });
}

} // namespace hub
