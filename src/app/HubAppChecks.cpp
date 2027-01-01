/**
 * @file HubAppChecks.cpp
 * @brief The short checks of sleeping apps: when one may begin, and what follows from what it has found. The rules are in core/Looks.h.
 */
#include "app/HubApp.h"

#include "app/MemoryWatch.h"
#include "app/MonotonicClock.h"
#include "app/Notifier.h"
#include "core/Catalog.h"
#include "core/ConfigStore.h"
#include "ui/Words.h"

#include <QNetworkInformation>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** What only the system knows. */
Surroundings ofComputer()
{
    using Network = QNetworkInformation;
    Surroundings now;
    // Only what is certain. Windows calls a network local whose owner does not let it ask Microsoft.
    now.isOffline = Network::loadBackendByFeatures(Network::Feature::Reachability)
        && Network::instance()->reachability() == Network::Reachability::Disconnected;
    now.isMetered = Network::loadBackendByFeatures(Network::Feature::Metered) && Network::instance()->isMetered();
#ifdef Q_OS_WIN
    SYSTEM_POWER_STATUS power {};
    now.savesBattery = ::GetSystemPowerStatus(&power) && power.SystemStatusFlag == 1;
    LASTINPUTINFO last {};
    last.cbSize = sizeof(last);
    // Both are 32 bits and begin again every 49 days. The difference stays right.
    if (::GetLastInputInfo(&last)) { now.unusedFor = static_cast<DWORD>(::GetTickCount() - last.dwTime); }
#endif
    return now;
}

} // namespace

bool HubApp::isChecked(const Service& service) const
{
    const NotificationSettings& wanted = service.notifications;
    const bool hasUse = wanted.badgeEnabled || (wanted.desktopEnabled && m_config->config().settings.notificationsEnabled);
    return service.enabled && hasUse && catalog::checks(service);
}

bool HubApp::isLook(const WebView& view) const
{
    // While the manager destroys its pages, one of them may still say something.
    return m_manager && m_manager->isLook(&view);
}

Surroundings HubApp::surroundings() const
{
    Surroundings now = m_options.surroundings ? m_options.surroundings() : ofComputer();
    now.isPageOpen = !m_manager->loadedIds().isEmpty();
    now.isGoingToSleep = m_isGoingToSleep;
    now.isMemoryShort = isShort(m_options.systemMemory ? m_options.systemMemory() : systemMemory());
    return now;
}

/** After whatever can change who is checked, or whether a check is going on. */
void HubApp::followChecks()
{
    const int beat = m_looks.beat();
    if (beat == 0)
    {
        m_lookTimer.stop();
        m_lookPause = LookPause::None;
    }
    // Not anew each time: the settings can change more often than it beats.
    else if (!m_lookTimer.isActive() || m_lookTimer.interval() != beat) { m_lookTimer.start(beat); }
}

bool HubApp::mayCheckNow()
{
    const LookPause now = pauseOf(surroundings(), m_options.lookTimes);
    if (std::exchange(m_lookPause, now) != now) { scheduleRender(); }
    return now == LookPause::None;
}

void HubApp::beatChecks()
{
    if (m_closing || m_isLeaving || m_looks.beat() == 0) { return; }
    const qint64 now = monotonicMs();
    if (!m_looks.running().isEmpty())
    {
        if (m_isGoingToSleep) { return; }                   // Until the network is back the page can't renew its sign-in.
        if (const std::optional<Looks::Found> found = m_looks.tick(now)) { onChecked(*found); }
        followChecks();
        return;
    }
    if (!mayCheckNow()) { return; }
    for (const QString& id : m_looks.due(now))
    {
        const Service* const owner = service(id);
        if (!owner || !isChecked(*owner) || !m_manager->canLook(id)) { continue; }
        m_looks.begin(id, now);                             // First: the page may be there, and broken, before look() returns.
        m_manager->look(id);
        break;
    }
    followChecks();
}

/** The app that is being checked was opened, or is to stay awake: the page is its own from now on. */
void HubApp::followTakeover(const QString& id)
{
    if (m_looks.running() != id || m_manager->isLooking(id)) { return; }
    if (const std::optional<int> number = m_looks.takenOver(id)) { setUnread(id, *number); }
    followChecks();
}

void HubApp::onChecked(const Looks::Found& found)
{
    const QString id = found.id;
    const bool isSignedOut = found.result == Looks::Result::SignedOut;
    scheduleRender();                                       // Whether it can be checked stands in the list.
    m_manager->endLook(id, isSignedOut ? LookEnd::SignedOut : found.isMore ? LookEnd::ToHome : LookEnd::Plain);
    if (found.number) { setUnread(id, *found.number); }
    if (found.result == Looks::Result::Read) { m_silence.remove(id); } // Somebody has signed in, perhaps through another app.
    const Service* const owner = service(id);
    if (!owner) { return; }
    if (found.isStuck) { tellSilence(*owner, words::notChecked(owner->name)); }
    if (!found.wantsAlert || !owner->notifications.desktopEnabled) { return; }
    // Not one of the alerts that the icon counts: it has the number, which goes again when the mail is read elsewhere.
    showToast({ id, u"unread"_s, cleanToast(owner->name, {}, {}).title, words::unread(*found.number), false,
                [this, id]() { activate(id); reveal(); }, {} });
}

void HubApp::onCheckBroke(const QString& id)
{
    if (const std::optional<Looks::Found> found = m_looks.broke(id)) { onChecked(*found); }
    followChecks();
}

} // namespace hub
