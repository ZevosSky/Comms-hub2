/**
 * @file Looks.cpp
 * @brief See Looks.h.
 */
#include "core/Looks.h"

#include "core/Catalog.h"
#include "core/UrlPolicy.h"

#include <algorithm>
#include <utility>

namespace hub
{

namespace
{

/** That many checks in a row with nothing read are no accident any more. */
constexpr int StuckAfter = 3;
/** Where a page takes long to load, so does each answer that it waits for afterwards, and a new sign-in can need several. */
constexpr int AnswersToWaitFor = 4;

} // namespace

LookPause pauseOf(const Surroundings& now, const LookTimes& times)
{
    // What can be said comes first: whoever reads it sees the reason that lasts.
    if (now.isOffline) { return LookPause::NoNetwork; }
    if (now.isMetered) { return LookPause::Metered; }
    if (now.savesBattery) { return LookPause::BatterySaver; }
    if (now.isMemoryShort) { return LookPause::LittleMemory; }
    const bool isNobodyHere = now.unusedFor && *now.unusedFor >= times.nobodyHere;
    return !now.isPageOpen || now.isGoingToSleep || isNobodyHere ? LookPause::Unsaid : LookPause::None;
}

// ---- Whose turn it is -----------------------------------------------------------------------------------------------

void Looks::setApps(const QList<Service>& services, qint64 now)
{
    std::map<QString, App> apps;
    for (const Service& service : services)
    {
        const auto old = m_apps.find(service.id);
        App app;
        if (old != m_apps.end() && old->second.address == service.url) { app = old->second; }
        app.address = service.url;
        const bool wasChecked = std::exchange(app.isChecked, service.enabled && catalog::checks(service));
        if (app.isChecked && !wasChecked)
        {
            app.failures = 0;
            app.dueAt = now + m_times.afterPage; // Its page may have closed a moment ago.
        }
        apps.emplace(service.id, std::move(app));
    }
    m_apps = std::move(apps);
    if (m_running && !m_apps.contains(m_running->id)) { m_running.reset(); }
}

QStringList Looks::due(qint64 now) const
{
    if (m_running || now - m_startedAt < m_times.afterStart) { return {}; }
    QList<std::pair<qint64, QString>> waiting;
    for (const auto& [id, app] : m_apps) { if (app.isChecked && app.dueAt <= now) { waiting.append({ app.dueAt, id }); } }
    std::ranges::sort(waiting);
    QStringList ids;
    for (const auto& one : std::as_const(waiting)) { ids.append(one.second); }
    return ids;
}

int Looks::beat() const
{
    if (m_running) { return static_cast<int>(m_times.fastBeat); }
    return std::ranges::any_of(m_apps, [](const auto& one) { return one.second.isChecked; }) ? static_cast<int>(m_times.beat) : 0;
}

bool Looks::isStuck(const QString& id) const
{
    const auto it = m_apps.find(id);
    return it != m_apps.end() && it->second.failures >= StuckAfter;
}

void Looks::retry(qint64 now)
{
    for (auto& [id, app] : m_apps) { if (app.failures >= StuckAfter) { app.dueAt = std::min(app.dueAt, now); } }
}

void Looks::pageClosed(const QString& id, qint64 now)
{
    if (const auto it = m_apps.find(id); it != m_apps.end()) { it->second.dueAt = now + m_times.afterPage; }
}

void Looks::forget(const QString& id)
{
    if (const auto it = m_apps.find(id); it != m_apps.end()) { it->second.known.reset(); }
}

// ---- During a check -------------------------------------------------------------------------------------------------

void Looks::begin(const QString& id, qint64 now)
{
    const auto it = m_apps.find(id);
    if (m_running || it == m_apps.end()) { return; }
    it->second.dueAt = now + m_times.every;
    m_running = Running { .id = id, .began = now, .heardAt = now, .loadingSince = now };
}

void Looks::hear(qint64 now)
{
    Running& one = *m_running;
    const qint64 passed = now - std::exchange(one.heardAt, now);
    if (passed <= m_times.gap) { return; }
    // Windows' clock goes on while the computer sleeps. The page has still to do what it was doing.
    one.began += passed;
    one.loadingSince += passed;
    one.numberAt += passed;
    if (one.loadedAt) { *one.loadedAt += passed; }
}

void Looks::loading(const QString& id, bool isLoading, qint64 now)
{
    Running* const one = running(id);
    if (!one) { return; }
    hear(now);
    if (isLoading)
    {
        if (one->loadedAt) { one->loadingSince = now; }
        one->loadedAt.reset();
        return;
    }
    if (!one->loadedAt) { one->longestLoad = std::max(one->longestLoad, now - one->loadingSince); }
    one->loadedAt = now;
}

void Looks::wentTo(const Service& service, const QUrl& address)
{
    Running* const one = running(service.id);
    if (!one) { return; }
    const catalog::App* const app = catalog::forAddress(service.url);
    const bool isSignIn = url::isSignInPage(address, service);
    one->isInApp = !isSignIn && app && catalog::isHome(address, *app);
    one->isSignedOut = isSignIn || (one->isSignedOut && !one->isInApp);
    // A page may show what it has stored before it notices that nobody is signed in any more.
    if (one->isSignedOut) { one->number.reset(); }
}

void Looks::alerted(const QString& id, qint64 now)
{
    if (Running* const one = running(id))
    {
        hear(now);
        one->hasAlerted = true;
        one->numberAt = now;                                // Its title may be about to say the same.
    }
    else if (const auto it = m_apps.find(id); it != m_apps.end()) { ++it->second.alerts; }
}

void Looks::counted(const QString& id, int number, qint64 now)
{
    const auto it = m_apps.find(id);
    if (it == m_apps.end()) { return; }
    Running* const one = running(id);
    if (!one)
    {
        App& app = it->second;
        app.known = number;
        app.alerts = 0;
        app.saidNone = false;
        app.failures = 0;
        return;
    }
    if (!one->isInApp || one->number == number) { return; }
    hear(now);
    one->number = number;
    one->numberAt = now;
}

// ---- Its end --------------------------------------------------------------------------------------------------------

std::optional<Looks::Found> Looks::tick(qint64 now)
{
    if (!m_running) { return {}; }
    hear(now);
    const Running& one = *m_running;
    const qint64 settled = std::max(m_times.settled, AnswersToWaitFor * one.longestLoad);
    const bool isSettled = one.number && one.loadedAt && now - *one.loadedAt >= settled && now - one.numberAt >= m_times.steady;
    if (!isSettled && now - one.began < m_times.limit) { return {}; }
    return end(one.number ? Result::Read : one.isSignedOut ? Result::SignedOut : Result::Nothing);
}

std::optional<Looks::Found> Looks::broke(const QString& id)
{
    return running(id) ? std::optional(end(Result::Nothing)) : std::nullopt;
}

void Looks::drop(const QString& id)
{
    if (running(id)) { m_running.reset(); }
}

std::optional<int> Looks::takenOver(const QString& id)
{
    const Running* const one = running(id);
    if (!one) { return {}; }
    const std::optional<int> number = one->number;
    const qint64 at = one->numberAt;
    m_running.reset();
    if (number) { counted(id, *number, at); }
    return number;
}

Looks::Found Looks::end(Result result)
{
    const Running one = *std::exchange(m_running, {});
    App& app = m_apps.at(one.id);
    Found found { .id = one.id, .result = result };
    if (result == Result::Nothing)
    {
        if (++app.failures < StuckAfter) { return found; }
        app.dueAt = one.began + m_times.whenStuck;
        found.isStuck = app.failures == StuckAfter;
        if (found.isStuck) { found.number = 0; }
        return found;
    }

    app.failures = 0;
    if (result == Result::SignedOut) { found.number = 0; return found; }

    const int number = *one.number;
    // A title without a number may only mean that the page has not got its list yet.
    app.saidNone = number == 0 && app.known.value_or(0) > 0 && !app.saidNone;
    if (app.saidNone) { return found; }
    found.number = number;
    found.isMore = app.known && number > *app.known;
    // While a conversation was open, its title said no number, and alerts for what came meanwhile have been shown.
    found.wantsAlert = found.isMore && !one.hasAlerted && number > *app.known + app.alerts;
    app.known = number;
    app.alerts = 0;
    return found;
}

} // namespace hub
