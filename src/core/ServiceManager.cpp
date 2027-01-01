/**
 * @file ServiceManager.cpp
 * @brief The memory saver: which apps are loaded, what keeps an idle one awake, and when it is put to sleep.
 *
 * Views and listeners call back at awkward moments: a view can fail inside load(), and a listener can remove the
 * very app a signal is about. Every entry point therefore works in two halves:
 *  1. Decide. Only entries change; nothing outside this file is called except the clock and plain view getters.
 *  2. settle(). Makes the outstanding calls and signals one at a time and starts looking again after each one, so no
 *     reference or iterator is ever held across code that may call back in.
 * A view is never destroyed on the spot: it leaves its entry at once and is deleted from the outermost event loop.
 */
#include "core/ServiceManager.h"

#include "core/Catalog.h"
#include "core/UrlPolicy.h"

#include <QPointer>
#include <QThread>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <optional>
#include <set>
#include <utility>
#include <vector>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Delay before each automatic reload of a page that failed for network reasons. The last one repeats. */
constexpr std::array<qint64, 7> NetworkRetryDelaysMs { 5'000, 15'000, 30'000, 60'000, 120'000, 300'000, 600'000 };
/** The same for any other reason: a wrong clock, a network that wants a sign-in, a server that starts over. */
constexpr qint64 OtherRetryDelayMs = 600'000;
/** Between two rounds of retryFailed(), for a network that comes and goes. */
constexpr qint64 RetryAgainMs = 30'000;
/** Delay before each automatic restart of a crashed page. Further crashes inside the window need a manual reload. */
constexpr std::array<qint64, 3> CrashRecoveryDelaysMs { 2'000, 15'000, 60'000 };
constexpr qint64 CrashWindowMs = 30 * 60'000;

/** Protection after a camera, microphone or screen grant, and after the last live track was seen to end. */
constexpr qint64 CaptureGraceMs = 45'000;
/** The engines report audible sound, not playback, so a quiet passage must not count as the end of it. */
constexpr qint64 MediaGraceMs = 45'000;

/** Renewing a session passes through the provider's sign-in page and comes back by itself; that must not be cut short. */
constexpr qint64 SignedOutGraceMs = 2 * 60'000;

constexpr int AnswerTimeoutMs = 3'000;
/** Backstop on top of the view's own timeout: even a view that breaks its promise to call back cannot stay for ever. */
constexpr qint64 AnswerBackstopMs = 2'000;
/** A page that says nothing for this long after "Reload" hangs. It would never let go of itself, so it is replaced. */
constexpr int HangMs = 2'000;

constexpr qint64 DefaultIdleMs = 10 * 60'000;
/** While the memory is short: until a page that was left alone for doubt is asked again. */
constexpr qint64 EarlyAgainMs = 60'000;
/** At the start: how long the others wait for the open app at most, and how far apart they follow. */
constexpr qint64 StartWaitMs = 3'000;
constexpr qint64 StartStepMs = 200;
constexpr int NestedLoopRecheckMs = 250;
constexpr int MaxCaptures = 1'000;

double safeZoom(double factor)
{
    return std::isfinite(factor) ? std::clamp(factor, 0.5, 2.0) : 1.0;
}

} // namespace

struct ServiceManager::Entry
{
    enum class Failure { None, Network, Load, Crash };
    enum class Navigation { None, Load, Reload, HardReload };

    Service service;
    std::unique_ptr<WebView> view;
    quint64 serial = 0;               ///< Names the current view, or the one about to be created. 0: neither.

    // Outstanding calls, made by settle().
    bool createDue = false;
    qint64 createAt = 0;              ///< Not before this, unless the app is open. Only the start sets it.
    bool zoomDue = false;
    bool askDue = false;
    bool checkDue = false;            ///< Before a reload: whether the page still answers.
    Navigation navigation = Navigation::None;

    bool locked = false;              ///< No page may open, see lock().
    bool visited = false;
    bool loading = false;
    bool blank = true;                ///< The current view has nothing to look at: no document yet, or it could not be loaded.
    bool woken = false;               ///< The app was asleep before the current view.
    bool committed = false;           ///< The current view has shown a document, so reload() has something to reload.
    bool manuallySlept = false;
    int popups = 0;                   ///< Counts windows, not views: a popup can outlive a page that crashed.

    QUrl lastUrl;
    QUrl landing;
    bool landingOpen = false;         ///< The next document committed is where the home address landed.
    QUrl openStep;                    ///< The first address on the way there that is not encrypted.
    bool firstDue = false;            ///< The next document committed is the app's first one, or that once more.
    bool isFirst = false;             ///< This one is, and it is on the app's own site.
    bool refusalRead = false;         ///< The user knows that the site refuses it, and has tried again. Now he sees what the site says itself.
    bool startedOver = false;         ///< See mayStartOver(): that is done once per address.
    std::optional<qint64> signedOutAt; ///< Since when the page has been a sign-in page. Kept while the app sleeps.
    bool signingIn = false;           ///< It is on another site since a sign-in page, perhaps on the sign-in page of a company.

    Failure failure = Failure::None;
    LoadFailure reason = LoadFailure::Other; ///< Of a page that could not be loaded.
    QString error;
    int retryAttempt = 0;
    QList<qint64> crashes;

    // What the page said when it was last asked.
    bool draft = false;
    int captures = 0;
    bool vetoed = false;
    bool unanswered = false;

    // The question on its way to the page. 0: none.
    quint64 question = 0;
    bool questionManual = false;
    bool questionForced = false;
    bool questionEarly = false;       ///< Its time is not up, but the memory is short.
    quint64 check = 0;                ///< Names the one of a reload. 0: none is on its way, or a new document was faster.

    qint64 inactiveSince = 0;
    std::optional<qint64> askedAt;    ///< The page had a reason to stay awake then; it gets another idle period.
    qint64 earlyFrom = 0;             ///< sleepOldest() does not ask the page again before this.
    qint64 captureUntil = 0;
    qint64 mediaUntil = 0;

    std::optional<Protection> refusal; ///< "Sleep now" was refused for this, and nobody has been told yet.
    bool dozedOff = false;            ///< It went to sleep without being told to, and nobody has been told yet.

    /**
     * The page of a short check, with everything that is known of it. An entry of its own, so that whatever goes through the apps finds this
     * one asleep as before. It has none itself.
     */
    std::unique_ptr<Entry> look;
    bool lookBroke = false;           ///< Nobody has been told yet.
    std::optional<bool> muteDue;

    std::optional<qint64> sleepAt;    ///< When the page is asked whether it may sleep.
    std::optional<qint64> retryAt;
    qint64 hurryFrom = 0;             ///< retryFailed() does not try the page again before this.
    std::optional<qint64> answerBy;

    ServiceState announced;
};

struct ServiceManager::Private
{
    struct Closing
    {
        QString id;
        std::unique_ptr<WebView> view;
        bool isLook = false;
    };

    Private(ServiceManager* owner, ViewFactory viewFactory, Clock monotonicClock)
        : q(owner), factory(std::move(viewFactory)), clock(std::move(monotonicClock))
    {
        timer.setSingleShot(true);
        reaper.setSingleShot(true);
    }

    // ---- Lookup -----------------------------------------------------------------------------------------------

    Entry* find(const QString& id) const
    {
        const auto it = q->m_entries.find(id);
        return it == q->m_entries.end() ? nullptr : it->second.get();
    }

    /** The app's own page, or that of a check, whichever has this number. Null: that page is gone. */
    Entry* holderOf(const QString& id, quint64 serial) const
    {
        Entry* const entry = find(id);
        if (!entry || entry->serial == serial) { return entry; }
        return entry->look && entry->look->serial == serial ? entry->look.get() : nullptr;
    }

    bool isLook(const Entry& page) const
    {
        const Entry* const entry = find(page.service.id);
        return entry && entry->look.get() == &page;
    }

    bool isActive(const Entry& entry) const { return entry.service.id == activeId; }

    /** The selected page while there is something to show; a failed page gives way to the placeholder. */
    const Entry* showable() const
    {
        const Entry* entry = find(activeId);
        return entry && entry->view && entry->failure == Entry::Failure::None ? entry : nullptr;
    }

    /** Not always the address in the settings: somebody may have saved one from inside such a session. */
    static QUrl homeOf(const Entry& entry) { return catalog::homeOf(entry.service.url); }

    /** A signed-out page has no messages to wait for, so pinning it would only cost memory. */
    static bool pinned(const Entry& entry) { return entry.service.keepAlive && !entry.signedOutAt; }

    /**
     * The app shows a site its address does not explain. That is so after a first sign-in: the provider's page came
     * first, and what follows a page is no longer the server's word. Its alerts and permission requests count as a
     * stranger's until the address is loaded in a fresh page. So the app starts over once, even a pinned one. Only when it
     * is idle or put to sleep: right after a sign-in the site may still be finishing it.
     */
    static bool mayStartOver(const Entry& entry)
    {
        return !entry.startedOver && entry.committed && !entry.signedOutAt && entry.landing.isEmpty()
            && !url::isOwned(entry.lastUrl, entry.service, {});
    }

    /** Idle apps do not sleep when the user has switched that off. One that is checked does: it can't be both open and checked. */
    bool sleepsWhenIdle(const Entry& entry) const { return saver || catalog::checks(entry.service); }

    /** Selected and pinned pages are kept connected; a page the user put to sleep waits to be selected. */
    bool wantsLoaded(const Entry& entry) const
    {
        return entry.service.enabled
            && (isActive(entry) || (!entry.manuallySlept && (pinned(entry) || (!sleepsWhenIdle(entry) && entry.visited))));
    }

    /** Only an event ends these, and that event reschedules. Drafts and captures are asked for when it matters. */
    bool held(const Entry& entry) const
    {
        return isActive(entry) || (pinned(entry) && !mayStartOver(entry)) || entry.popups > 0 || entry.view->isAudible();
    }

    /** What the user would lose if this app slept now. It stops even "Sleep now". None: nothing that is known. */
    Protection holds(const Entry& entry) const
    {
        if (entry.captures > 0 || entry.captureUntil > clock()) { return Protection::Capture; }
        if (entry.draft) { return Protection::Draft; }
        return entry.vetoed ? Protection::UnloadVeto : Protection::None;
    }

    /** The first reason that counts: what would be lost comes before what only keeps the app awake. */
    Protection protectionOf(const Entry& entry) const
    {
        if (!entry.view) { return Protection::None; }
        if (isActive(entry)) { return Protection::Active; }
        if (const Protection lost = holds(entry); lost != Protection::None) { return lost; }
        if (pinned(entry)) { return Protection::KeepAlive; }
        if (entry.popups > 0) { return Protection::Popup; }
        return entry.view->isAudible() || entry.mediaUntil > clock() ? Protection::Media : Protection::None;
    }

    ServiceState stateOf(const Entry& entry) const
    {
        ServiceState state;
        state.protection = protectionOf(entry);
        state.error = entry.error;
        state.offline = entry.failure == Entry::Failure::Network;
        state.reason = entry.reason;
        state.givenUp = entry.failure != Entry::Failure::None && !entry.retryAt;
        state.manuallySlept = entry.manuallySlept;
        state.signedOut = entry.signedOutAt && !entry.loading;
        state.hasView = entry.view != nullptr;
        state.blank = entry.view && entry.blank;
        state.woken = entry.woken;
        if (entry.view)
        {
            state.canGoBack = entry.view->canGoBack();
            state.canGoForward = entry.view->canGoForward();
        }

        if (!entry.service.enabled) { state.status = ServiceStatus::Disabled; }
        else if (entry.failure != Entry::Failure::None) { state.status = ServiceStatus::Error; }
        else if (entry.serial == 0) { state.status = entry.visited ? ServiceStatus::Sleeping : ServiceStatus::Unloaded; }
        else if (!entry.view || entry.loading) { state.status = ServiceStatus::Loading; }
        else if (isActive(entry)) { state.status = ServiceStatus::Active; }
        else { state.status = state.protection == Protection::None ? ServiceStatus::Idle : ServiceStatus::Protected; }
        return state;
    }

    // ---- Decisions: these change entries only -----------------------------------------------------------------

    void clearFailure(Entry& entry)
    {
        entry.failure = Entry::Failure::None;
        entry.reason = LoadFailure::Other;
        entry.error.clear();
        entry.retryAt.reset();
    }

    void fail(Entry& entry, Entry::Failure kind, const QString& message)
    {
        entry.failure = kind;
        entry.reason = LoadFailure::Other;
        entry.error = message.isEmpty() ? u"The page could not be loaded."_s : message;
    }

    void forgetAnswers(Entry& entry)
    {
        entry.draft = false;
        entry.captures = 0;
        entry.vetoed = false;
    }

    void believe(Entry& entry, const GuestState& guest)
    {
        entry.draft = guest.draft;
        entry.captures = std::clamp(guest.captures, 0, MaxCaptures);
        entry.vetoed = guest.vetoesUnload;
    }

    void cancelQuestion(Entry& entry)
    {
        entry.question = 0;
        entry.questionEarly = false;
        entry.askDue = false;
        entry.answerBy.reset();
        entry.refusal.reset();
    }

    void ask(Entry& entry, bool manual, bool forced)
    {
        entry.question = ++lastSerial;
        entry.questionManual = manual;
        entry.questionForced = forced;
        entry.askDue = true;
        entry.sleepAt.reset();
        // Asking again because the page moved on does not buy it more time.
        if (!entry.answerBy) { entry.answerBy = clock() + AnswerTimeoutMs + AnswerBackstopMs; }
    }

    /** Nothing but its page's own objections stands between this app and sleep. */
    bool maySleep(const Entry& entry) const { return (sleepsWhenIdle(entry) || mayStartOver(entry)) && !held(entry); }

    /** Loaded, but neither in use nor meant to stay awake: what the computer can have back when it is short of memory. */
    bool isSpare(const Entry& entry) const { return entry.view && sleepsWhenIdle(entry) && !pinned(entry) && !held(entry); }

    /** When a page that has been unused for `unusedMs` by then may be asked. */
    static qint64 dueAt(const Entry& entry, qint64 unusedMs)
    {
        const qint64 signInOver = entry.signedOutAt ? *entry.signedOutAt + SignedOutGraceMs : 0;
        return std::max({ entry.askedAt.value_or(entry.inactiveSince) + unusedMs, entry.captureUntil, entry.mediaUntil, signInOver });
    }

    void schedule(Entry& entry)
    {
        entry.sleepAt.reset();
        if (!entry.view || entry.question != 0) { return; }
        if (!maySleep(entry))
        {
            // What it said when "Sleep now" was refused is shown to the user, so it is asked again, only to know.
            if (entry.askedAt && holds(entry) != Protection::None) { entry.sleepAt = *entry.askedAt + idleMs; }
            return;
        }
        entry.sleepAt = dueAt(entry, idleMs);
    }

    /** Takes the view away from its entry. settle() announces it and has it destroyed. */
    void dropView(Entry& entry)
    {
        entry.serial = 0;
        entry.createDue = false;
        entry.zoomDue = false;
        entry.checkDue = false;
        entry.check = 0;
        entry.navigation = Entry::Navigation::None;
        entry.loading = false;
        entry.blank = true;
        entry.committed = false;
        entry.landingOpen = false;
        entry.firstDue = false;
        entry.isFirst = false;
        entry.refusalRead = false;
        entry.unanswered = false;
        entry.askedAt.reset();
        entry.captureUntil = 0;
        entry.mediaUntil = 0;
        entry.sleepAt.reset();
        forgetAnswers(entry);
        cancelQuestion(entry);
        if (!entry.view) { return; }
        QObject::disconnect(entry.view.get(), nullptr, q, nullptr);
        ++leaving[entry.service.id];
        closing.push_back({ entry.service.id, std::move(entry.view), isLook(entry) });
    }

    void dropLook(Entry& entry)
    {
        if (!entry.look) { return; }
        dropView(*entry.look);
        entry.look.reset();
    }

    /** Whether `page` was that of a check. It is gone then, with all that was known of it. */
    bool breakLook(const Entry& page)
    {
        if (!isLook(page)) { return false; }
        Entry& entry = *find(page.service.id);
        entry.lookBroke = true;
        dropLook(entry);
        return true;
    }

    /** The page of a check goes on as the app's own, with sound and where it is. */
    void takeOver(Entry& entry)
    {
        // One that is not there yet is not worth more than the page that the user gets otherwise.
        if (!entry.look || !entry.look->view) { dropLook(entry); return; }
        Entry page = std::move(*std::exchange(entry.look, nullptr));
        // What belongs to the app and not to its page.
        page.service = entry.service;
        page.startedOver = entry.startedOver;
        page.popups = entry.popups;
        page.muteDue = false;
        entry = std::move(page);
    }

    /** The next page opens where this one was. */
    void closePage(Entry& entry)
    {
        const bool isRefused = entry.reason == LoadFailure::Refused;
        clearFailure(entry);
        dropView(entry);
        // Addresses of sign-in pages expire. The home address leads to a fresh one, or into the app.
        if (entry.signedOutAt || entry.signingIn || isRefused) { entry.lastUrl = entry.service.url; }
    }

    void putToSleep(Entry& entry, bool manual)
    {
        const bool startOver = mayStartOver(entry);
        closePage(entry);
        entry.manuallySlept = manual;
        entry.dozedOff = !manual;
        if (!startOver) { return; }
        entry.startedOver = true;
        entry.lastUrl = entry.service.url;
        // One that is kept loaded was only closed for this.
        if (wantsLoaded(entry)) { ensure(entry); }
    }

    void ensure(Entry& entry)
    {
        if (!entry.service.enabled || entry.serial != 0 || entry.locked) { return; }
        entry.woken = entry.visited && entry.failure == Entry::Failure::None;
        clearFailure(entry);
        // The addresses inside some apps hold the number of a session that may be over by now.
        const catalog::App* const app = catalog::rowOf(entry.service);
        if (!url::isWeb(entry.lastUrl) || (app && app->wakesAtHome)) { entry.lastUrl = homeOf(entry); }
        if (!url::isWeb(entry.lastUrl))
        {
            fail(entry, Entry::Failure::Load, u"The address must start with https:// or http://."_s);
            return;
        }
        entry.serial = ++lastSerial;
        entry.createDue = true;
    }

    /** Whoever still waits for the open app now waits only for its turn. */
    void endWait()
    {
        const qint64 now = clock();
        const auto waits = [now](const Entry& entry) { return entry.createDue && entry.createAt > now; };
        qint64 first = std::numeric_limits<qint64>::max();
        for (const auto& item : q->m_entries) { if (waits(*item.second)) { first = std::min(first, item.second->createAt); } }
        for (const auto& item : q->m_entries) { if (waits(*item.second)) { item.second->createAt -= first - now; } }
    }

    /** A page that hangs lets nobody go, be it for a reload or for home, so the app gets another one. */
    void checked(Entry& entry, const GuestState& guest, qint64 waited)
    {
        entry.check = 0;
        // One without our script, such as a PDF, has nothing to say either, but says so at once.
        if (guest.answered || waited < HangMs / 2) { return; }
        // It waits for the user, perhaps with "Leave this page?" because of this very call.
        if (guest.heldByBox) { return; }
        closePage(entry);
        ensure(entry);
        entry.woken = false; // Not that the user would know of.
    }

    /**
     * Forgets why the page is not there, before another attempt. True: it is there, but the site has refused the browser with it. It
     * came from no form, so a reload does no harm, and to load its address may be no more than a jump within it. Where the home address
     * has led to another one, only the home address can lead somewhere else the next time.
     */
    bool tryAgain(Entry& entry, bool byUser)
    {
        const bool isRefused = entry.reason == LoadFailure::Refused;
        clearFailure(entry);
        if (!isRefused) { return false; }
        const bool isHome = entry.lastUrl.matches(homeOf(entry), QUrl::RemoveFragment);
        entry.lastUrl = homeOf(entry);
        entry.firstDue = true;
        entry.refusalRead = entry.refusalRead || byUser;
        return isHome && entry.committed;
    }

    void retry(Entry& entry)
    {
        entry.retryAt.reset();
        if (!entry.service.enabled || entry.failure == Entry::Failure::None) { return; }
        if (entry.view)
        {
            // Seldom a reload: that would send a form again, such as a payment, and nobody has asked for it.
            entry.navigation = tryAgain(entry, false) ? Entry::Navigation::Reload : Entry::Navigation::Load;
        }
        else if (wantsLoaded(entry))
        {
            ensure(entry);
        }
    }

    /** Selecting an app wakes it, and gives a failed page a fresh start. */
    void activate(Entry& entry)
    {
        entry.manuallySlept = false;
        entry.unanswered = false;
        entry.askedAt.reset();
        entry.zoomDue = true;
        // The user is about to change whatever the page said.
        forgetAnswers(entry);
        cancelQuestion(entry);
        if (entry.failure == Entry::Failure::None) { return; }
        entry.retryAttempt = 0;
        entry.crashes.clear();
        retry(entry);
    }

    void expire(Entry& entry)
    {
        schedule(entry);
        // Only a page that is still due after everything was looked at again is asked.
        if (entry.sleepAt && *entry.sleepAt <= clock()) { ask(entry, false, false); }
    }

    void answered(Entry& entry, const GuestState& guest)
    {
        const qint64 now = clock();
        const bool manual = entry.questionManual;
        const bool forced = entry.questionForced;
        const bool isEarly = entry.questionEarly;
        cancelQuestion(entry);
        // One frame may hang, such as an advertisement, while the one beside it holds a mail.
        const bool heard = guest.answered || guest.holdsSomething();

        if (manual)
        {
            // What would be lost stops "Sleep now", and so does a window opened meanwhile. A hung page cannot object.
            // One that has gone silent since it spoke of a draft holds it still.
            if (heard) { believe(entry, guest); }
            const Protection lost = holds(entry);
            const Protection why = lost != Protection::None ? lost : entry.popups > 0 && !forced ? Protection::Popup : Protection::None;
            if (why == Protection::None) { putToSleep(entry, true); return; }
            if (lost != Protection::None) { entry.askedAt = now; }
            entry.refusal = why;
            schedule(entry);
            return;
        }

        // The app may have been pinned, or started a call or a sound, while the page was answering.
        const bool onlyToKnow = !maySleep(entry);
        if (onlyToKnow || entry.captureUntil > now || entry.mediaUntil > now)
        {
            if (onlyToKnow && entry.askedAt)
            {
                if (heard) { believe(entry, guest); }
                entry.askedAt = now;
            }
            schedule(entry);
            return;
        }
        if (isEarly && !guest.holdsSomething() && (!guest.answered || guest.watching))
        {
            // With too little memory a page that is well may take long to answer. Another one goes instead.
            entry.earlyFrom = now + EarlyAgainMs;
            schedule(entry);
            return;
        }
        if (!heard)
        {
            // What it said last still holds, however long it has been silent. Reload is the way out.
            if (entry.unanswered && holds(entry) == Protection::None) { putToSleep(entry, false); return; }
            entry.unanswered = true;
            entry.askedAt = now;
            schedule(entry);
            return;
        }

        const bool captured = entry.captures > 0;
        entry.unanswered = false;
        entry.askedAt.reset();
        believe(entry, guest);
        if (guest.holdsSomething())
        {
            entry.askedAt = now;
            schedule(entry);
        }
        else if (captured)
        {
            // The call ended at some point since the last question. It may be moving to another device.
            entry.captureUntil = now + CaptureGraceMs;
            schedule(entry);
        }
        else
        {
            putToSleep(entry, false);
        }
    }

    // ---- What a view reports ----------------------------------------------------------------------------------

    void addressChanged(Entry& entry, const QUrl& address)
    {
        if (!url::isWeb(address)) { return; }
        entry.lastUrl = address;
        if (!url::isSignInPage(address, entry.service)) { entry.signedOutAt.reset(); }
        else if (!entry.signedOutAt) { entry.signedOutAt = clock(); }
        // Only where the app itself is known can another site be told from it.
        const bool isElsewhere = !entry.landing.isEmpty() && !url::isOwned(address, entry.service, entry.landing);
        entry.signingIn = isElsewhere && (entry.signedOutAt || entry.signingIn);
        schedule(entry);
    }

    void documentReplaced(Entry& entry, const QUrl& address)
    {
        if (url::isWeb(address))
        {
            // Nothing had run in this view before, so only the server can have redirected the home address.
            if (entry.landingOpen && url::isLanding(address, entry.service, entry.openStep)) { entry.landing = address; }
            entry.landingOpen = false;
            entry.isFirst = std::exchange(entry.firstDue, false) && url::isOwned(address, entry.service, entry.landing);
            addressChanged(entry, address);
            // An engine's own blank or error page is no sign that the app is back, and there is nothing in it to reload.
            entry.committed = true;
            entry.blank = false;
            entry.retryAttempt = 0;
            clearFailure(entry);
        }
        entry.zoomDue = true;
        entry.check = 0;

        // A page that never answers cannot start over by reloading itself.
        if (!entry.unanswered) { entry.askedAt.reset(); }
        entry.captureUntil = 0;
        entry.mediaUntil = 0;
        forgetAnswers(entry);
        // The answer on its way is about the document that is gone.
        if (entry.question != 0) { ask(entry, entry.questionManual, entry.questionForced); }
        schedule(entry);
    }

    void loadFailed(Entry& entry, LoadFailure kind, const QString& message)
    {
        const bool network = kind == LoadFailure::Network;
        fail(entry, network ? Entry::Failure::Network : Entry::Failure::Load, message);
        entry.reason = kind;
        entry.blank = true;
        // That is the site's own word, and to ask every ten minutes does not change it.
        if (kind == LoadFailure::Refused) { entry.retryAt.reset(); return; }
        if (!network && kind != LoadFailure::InUse) { entry.retryAt = clock() + OtherRetryDelayMs; return; }
        const auto attempt = std::min<std::size_t>(static_cast<std::size_t>(entry.retryAttempt), NetworkRetryDelaysMs.size() - 1);
        entry.retryAt = clock() + NetworkRetryDelaysMs[attempt];
        entry.retryAttempt = static_cast<int>(attempt) + 1;
    }

    /**
     * An address that only starts a download ends without a document and without an error. The page is then shown as it is.
     * An error is reported after the end of loading, so this waits for it.
     */
    void endBlank(const Entry& entry)
    {
        QMetaObject::invokeMethod(q, [this, id = entry.service.id, serial = entry.serial]
        {
            Entry* const current = holderOf(id, serial);
            if (shutDown || !current || current->loading || current->failure != Entry::Failure::None) { return; }
            current->blank = false;
            settle();
        }, Qt::QueuedConnection);
    }

    void rendererGone(Entry& entry, const QString& reason)
    {
        const qint64 now = clock();
        entry.crashes.removeIf([now](qint64 at) { return now - at >= CrashWindowMs; });
        const auto earlier = static_cast<std::size_t>(entry.crashes.size());
        const bool recover = (isActive(entry) || pinned(entry)) && earlier < CrashRecoveryDelaysMs.size();
        entry.crashes.append(now);

        clearFailure(entry);
        dropView(entry);
        if (recover) { entry.retryAt = now + CrashRecoveryDelaysMs[earlier]; }
        const QString what = reason.isEmpty() ? u"The page stopped working."_s : u"The page stopped working (%1)."_s.arg(reason);
        fail(entry, Entry::Failure::Crash,
            what + (recover ? u" Reconnecting automatically."_s : u" Reload it to reconnect."_s));
    }

    /**
     * `handler` decides; settle() then acts. dropView() disconnects, so the serial can only differ if that is ever
     * forgotten: a report of an old view must not touch the new one.
     */
    template <typename... Args, typename Handler>
    void listen(const Entry& entry, void (WebView::*signal)(Args...), Handler handler)
    {
        // `q` is the context and outlives neither the views nor this object: ~ServiceManager disconnects first.
        QObject::connect(entry.view.get(), signal, q,
            [this, id = entry.service.id, serial = entry.serial, handler](Args... args)
            {
                Entry* const current = holderOf(id, serial);
                if (!current) { return; }
                handler(*current, args...); // May have been the end of it.
                settle();
            });
    }

    void listenTo(const Entry& entry)
    {
        listen(entry, &WebView::loadingChanged, [this](Entry& current, bool loading)
        {
            current.loading = loading;
            if (loading) { current.isFirst = false; return; }
            current.zoomDue = true;
            if (current.blank) { endBlank(current); }
            if (isActive(current)) { endWait(); }
        });
        listen(entry, &WebView::navigating, [](Entry& current, const QUrl& address)
        {
            if (current.landingOpen && current.openStep.isEmpty() && address.scheme() == "http"_L1) { current.openStep = address; }
            // Two loads can be told as one, without a new beginning and a new document, when the second begins before the end of the first.
            if (!current.firstDue) { current.isFirst = false; }
        });
        listen(entry, &WebView::urlChanged, [this](Entry& current, const QUrl& address) { addressChanged(current, address); });
        listen(entry, &WebView::historyChanged, [](Entry&) {});
        listen(entry, &WebView::navigationCommitted, [this](Entry& current, const QUrl& address) { documentReplaced(current, address); });
        listen(entry, &WebView::loadFailed, [this](Entry& current, LoadFailure kind, const QString& message)
        {
            if (breakLook(current)) { return; }
            // Without a page there is no document either, and the one before it has nothing to do with this.
            const bool isOther = kind == LoadFailure::Refused && !current.isFirst && !current.firstDue;
            loadFailed(current, isOther ? LoadFailure::Other : kind, message);
        });
        // Deeper in an app it is one page that the user may not see, and the site says so itself.
        listen(entry, &WebView::refused, [this](Entry& current)
        {
            if (!current.isFirst || current.refusalRead || breakLook(current)) { return; }
            loadFailed(current, LoadFailure::Refused, u"The site answered with error 403."_s);
        });
        listen(entry, &WebView::rendererGone, [this](Entry& current, const QString& reason)
        {
            if (!breakLook(current)) { rendererGone(current, reason); }
        });
        listen(entry, &WebView::audibleChanged, [this](Entry& current, bool audible)
        {
            current.mediaUntil = audible ? 0 : clock() + MediaGraceMs;
            schedule(current);
        });
    }

    // ---- Acting: nothing looked up before an outside call is used after it ------------------------------------

    void settle()
    {
        while (!shutDown && step()) {}
        arm();
    }

    /** Makes one outstanding call. False when nothing is left to do. */
    bool step()
    {
        for (const auto& item : q->m_entries)
        {
            if (!std::exchange(item.second->lookBroke, false)) { continue; }
            const QString id = item.first;
            emit q->lookBroke(id);
            return true;
        }
        if (!closing.empty()) { closeNext(); return true; }

        // The selected app is on screen before anything else starts: it is the one the user is waiting for.
        if (Entry* const active = find(activeId); active && act(*active)) { return true; }
        const Entry* const shown = showable();
        if (const quint64 serial = shown ? shown->serial : 0; serial != announcedActive)
        {
            announcedActive = serial;
            emit q->activeViewChanged(shown ? shown->view.get() : nullptr);
            return true;
        }
        for (const auto& item : q->m_entries)
        {
            if (act(*item.second) || (item.second->look && act(*item.second->look))) { return true; }
        }
        for (const auto& item : q->m_entries)
        {
            ServiceState state = stateOf(*item.second);
            if (state == item.second->announced) { continue; }
            item.second->announced = std::move(state);
            const QString id = item.first;
            emit q->stateChanged(id);
            return true;
        }
        for (const auto& item : q->m_entries)
        {
            const std::optional<Protection> why = std::exchange(item.second->refusal, {});
            if (!why) { continue; }
            const QString id = item.first;
            emit q->sleepRefused(id, *why);
            return true;
        }
        for (const auto& item : q->m_entries)
        {
            // One that only starts over is open again by now, or has no page because that failed. Or somebody has hidden it meanwhile.
            if (!std::exchange(item.second->dozedOff, false) || stateOf(*item.second).status != ServiceStatus::Sleeping) { continue; }
            const QString id = item.first;
            emit q->fellAsleep(id);
            return true;
        }
        const bool spare = std::ranges::any_of(q->m_entries, [this](const auto& item) { return isSpare(*item.second); });
        if (spare != announcedSpare)
        {
            announcedSpare = spare;
            emit q->spareAppsChanged(spare);
            return true;
        }
        return announceIdleProfile();
    }

    bool act(Entry& entry)
    {
        if (entry.createDue && (isActive(entry) || entry.createAt <= clock()))
        {
            entry.createDue = false;
            create(entry);
            return true;
        }
        if (!entry.view) { return false; }

        WebView& view = *entry.view;
        if (const std::optional<bool> mute = std::exchange(entry.muteDue, {}))
        {
            view.setMuted(*mute);
            return true;
        }
        // Popups and pages of one app share the zoom of a site, so only the page on screen may set it.
        if (entry.zoomDue && isActive(entry))
        {
            entry.zoomDue = false;
            view.setZoom(safeZoom(entry.service.zoom));
            return true;
        }
        if (entry.checkDue)
        {
            // Asked first: a page that is well answers at once, however long its server then takes.
            entry.checkDue = false;
            entry.check = ++lastSerial;
            view.queryGuestState(false, HangMs,
                [manager = QPointer<ServiceManager>(q), id = entry.service.id, check = entry.check, asked = clock()](const GuestState& guest)
                {
                    if (!manager || manager->d->shutDown) { return; }
                    Entry* const current = manager->d->find(id);
                    if (!current || current->check != check) { return; }
                    manager->d->checked(*current, guest, manager->d->clock() - asked);
                    manager->d->settle();
                });
            return true;
        }
        const QUrl target = entry.lastUrl;
        switch (std::exchange(entry.navigation, Entry::Navigation::None))
        {
        case Entry::Navigation::Load: view.load(target); return true;
        case Entry::Navigation::Reload: view.reload(false); return true;
        case Entry::Navigation::HardReload: view.reload(true); return true;
        case Entry::Navigation::None: break;
        }
        if (entry.askDue)
        {
            entry.askDue = false;
            view.queryGuestState(true, AnswerTimeoutMs,
                [manager = QPointer<ServiceManager>(q), id = entry.service.id, question = entry.question](const GuestState& guest)
                {
                    if (!manager || manager->d->shutDown) { return; }
                    Entry* const current = manager->d->find(id);
                    if (!current || current->question != question) { return; }
                    manager->d->answered(*current, guest);
                    manager->d->settle();
                });
            return true;
        }
        return false;
    }

    void create(const Entry& due)
    {
        const Service service = due.service;
        const quint64 serial = due.serial;
        std::unique_ptr<WebView> view = factory(service);

        if (view) { profiles.insert(service.id); }
        Entry* const entry = holderOf(service.id, serial);
        // Released or replaced while the factory ran. Nobody has seen this view, so it can simply go.
        if (!entry || entry->view) { return; }
        if (!view)
        {
            if (breakLook(*entry)) { return; }
            entry->serial = 0;
            fail(*entry, Entry::Failure::Load, u"The page could not be created. Reload it to try again."_s);
            return;
        }

        entry->view = std::move(view);
        entry->visited = true;
        entry->loading = true;
        entry->manuallySlept = false;
        entry->inactiveSince = clock();
        entry->zoomDue = true;
        if (isLook(*entry)) { entry->muteDue = true; }
        entry->navigation = Entry::Navigation::Load;
        entry->landingOpen = entry->lastUrl == homeOf(*entry);
        entry->firstDue = entry->landingOpen;
        entry->openStep.clear();
        listenTo(*entry);
        schedule(*entry);
        emit q->viewCreated(service.id, entry->view.get());
    }

    void closeNext()
    {
        const QString id = closing.front().id;
        const bool isLook = closing.front().isLook;
        WebView* const view = closing.front().view.release();
        view->setParent(q); // The manager still owns it, through the object tree.
        closing.pop_front();

        // Queued, so that nothing outside runs from within the view's destructor.
        QObject::connect(view, &QObject::destroyed, q, [this, id]
        {
            const auto it = leaving.find(id);
            if (it != leaving.end() && --it->second == 0) { leaving.erase(it); }
            settle();
        }, Qt::QueuedConnection);

        doomed.emplace_back(view);
        reaper.start(0);
        const WebView* const before = std::exchange(closingLook, isLook ? view : nullptr);
        emit q->viewClosing(id, view);
        closingLook = before;
    }

    /**
     * deleteLater() waits for the current event loop only. A save or permission dialog runs a nested one from inside a
     * callback of a view, and that view must survive until the callback returns. The others need not wait for it: such a
     * dialog can stay open for days.
     */
    void reap()
    {
        const bool nested = QThread::currentThread()->loopLevel() > 1;
        for (const QPointer<WebView>& view : std::exchange(doomed, {}))
        {
            if (!view) { continue; }
            if (nested && view->isInCall()) { doomed.push_back(view); }
            else { view->deleteLater(); }
        }
        if (!doomed.empty()) { reaper.start(NestedLoopRecheckMs); }
    }

    bool announceIdleProfile()
    {
        for (const QString& id : profiles)
        {
            const Entry* const entry = find(id);
            if (leaving.contains(id) || (entry && (entry->serial != 0 || entry->look || entry->retryAt))) { continue; }
            const QString idle = id;
            profiles.erase(idle);
            emit q->profileIdle(idle);
            return true;
        }
        return false;
    }

    void arm()
    {
        const qint64 now = clock();
        std::optional<qint64> next;
        const auto consider = [&next](const std::optional<qint64>& at)
        {
            if (at && (!next || *at < *next)) { next = at; }
        };
        for (const auto& item : q->m_entries)
        {
            const Entry& entry = *item.second;
            if (entry.createDue) { consider(entry.createAt); }
            consider(entry.sleepAt);
            consider(entry.retryAt);
            consider(entry.answerBy);
            // The end of a grace period changes what the rail shows even when nothing is due.
            if (entry.captureUntil > now) { consider(entry.captureUntil); }
            if (entry.mediaUntil > now) { consider(entry.mediaUntil); }
        }
        if (!next)
        {
            timer.stop();
            return;
        }
        timer.start(static_cast<int>(std::clamp<qint64>(*next - now, 0, std::numeric_limits<int>::max())));
    }

    ServiceManager* const q;
    const ViewFactory factory;
    const Clock clock;
    QTimer timer;
    QTimer reaper;

    QString activeId;
    bool saver = true;
    qint64 idleMs = DefaultIdleMs;
    quint64 lastSerial = 0;           ///< Never reused, unlike addresses, so it also names views in comparisons.
    quint64 announcedActive = 0;
    bool announcedSpare = false;
    bool shutDown = false;

    std::deque<Closing> closing;      ///< Taken from their entries, not announced yet.
    const WebView* closingLook = nullptr; ///< While viewClosing() tells of the page of a check.
    std::vector<QPointer<WebView>> doomed; ///< Announced; children of `q` until the event loop deletes them.
    std::map<QString, int> leaving;   ///< Views per app that were taken from their entry and still exist.
    std::set<QString> profiles;       ///< Apps whose browser profile may be in memory.
};

ServiceManager::ServiceManager(ViewFactory factory, Clock clock, QObject* parent)
    : QObject(parent), d(std::make_unique<Private>(this, std::move(factory), std::move(clock)))
{
    connect(&d->timer, &QTimer::timeout, this, &ServiceManager::tick);
    connect(&d->reaper, &QTimer::timeout, this, [this] { d->reap(); });
}

// Silent on purpose: whoever destroys the manager may be half destroyed itself, so no signal is sent from here.
ServiceManager::~ServiceManager()
{
    d->shutDown = true;
    d->timer.stop();
    d->reaper.stop();

    // Emptied first, so that a view that calls out while it dies finds a manager without apps.
    const auto entries = std::exchange(m_entries, {});
    for (const auto& item : entries)
    {
        for (const Entry* const page : { item.second.get(), item.second->look.get() })
        {
            if (page && page->view) { disconnect(page->view.get(), nullptr, this, nullptr); }
        }
    }
    qDeleteAll(findChildren<WebView*>(Qt::FindDirectChildrenOnly));
    d->closing.clear();
}

void ServiceManager::sync(const HubConfig& config)
{
    apply(config);
    d->settle();
}

void ServiceManager::syncAtStart(const HubConfig& config, const QStringList& locked)
{
    apply(config);
    close(locked);
    // Without a page to wait for they only wait for one another.
    const Entry* const open = d->find(d->activeId);
    qint64 turn = d->clock() + (open && open->createDue ? StartWaitMs : 0);
    for (const Service& service : config.services)
    {
        Entry* const entry = d->find(service.id);
        if (!entry || entry == open || !entry->createDue) { continue; }
        entry->createAt = turn;
        turn += StartStepMs;
    }
    d->settle();
}

void ServiceManager::apply(const HubConfig& config)
{
    std::map<QString, const Service*> wanted;
    for (const Service& service : config.services)
    {
        if (!service.id.isEmpty()) { wanted.try_emplace(service.id, &service); }
    }

    const QString previousActive = d->activeId;
    const auto selected = wanted.find(config.settings.activeServiceId);
    d->activeId = selected != wanted.end() && selected->second->enabled ? selected->first : QString();
    d->saver = config.settings.memorySaver;
    d->idleMs = config.settings.sleepAfterMinutes > 0 ? qint64(config.settings.sleepAfterMinutes) * 60'000 : DefaultIdleMs;

    for (auto it = m_entries.begin(); it != m_entries.end();)
    {
        if (wanted.contains(it->first)) { ++it; continue; }
        d->dropLook(*it->second);
        d->dropView(*it->second);
        it = m_entries.erase(it);
    }

    const qint64 now = d->clock();
    for (const auto& [id, service] : wanted)
    {
        std::unique_ptr<Entry>& slot = m_entries[id];
        if (!slot)
        {
            slot = std::make_unique<Entry>();
            slot->service = *service;
            slot->lastUrl = service->url;
            slot->inactiveSince = now;
        }
        Entry& entry = *slot;
        const Service old = std::exchange(entry.service, *service);
        const bool moved = old.url != service->url;
        if (moved || !service->enabled) { d->dropLook(entry); }
        if (entry.look && (id == d->activeId || service->keepAlive)) { d->takeOver(entry); }
        if (!catalog::checks(*service)) { d->dropLook(entry); }
        // Only the first document of a fresh page tells where the server sends an address.
        const bool replaced = moved && entry.serial != 0 && url::isWeb(service->url);

        if (moved || old.enabled != service->enabled) { d->clearFailure(entry); }
        if (moved)
        {
            entry.lastUrl = service->url;
            entry.landing.clear();
            entry.landingOpen = false;
            entry.startedOver = false;
            entry.signedOutAt.reset();
            if (replaced) { d->dropView(entry); }
        }
        if (old.zoom != service->zoom) { entry.zoomDue = true; }
        if (!service->enabled) { d->dropView(entry); }

        if (id == previousActive && id != d->activeId)
        {
            entry.inactiveSince = now;
            entry.askedAt.reset();
        }
        if (id != previousActive && id == d->activeId) { d->activate(entry); }

        const bool connected = id == d->activeId || (Private::pinned(entry) && !entry.manuallySlept) || replaced;
        // A failed page waits for its retry, a reload or a new address, not for the next settings change.
        if (connected && entry.failure == Entry::Failure::None) { d->ensure(entry); }
        d->schedule(entry);
    }
}

WebView* ServiceManager::activeView() const
{
    const Entry* const entry = d->showable();
    return entry ? entry->view.get() : nullptr;
}

WebView* ServiceManager::view(const QString& id) const
{
    const Entry* const entry = d->find(id);
    return entry ? entry->view.get() : nullptr;
}

QString ServiceManager::serviceIdFor(const WebView* view) const
{
    if (!view) { return {}; }
    for (const auto& item : m_entries)
    {
        const Entry& entry = *item.second;
        if (entry.view.get() == view || (entry.look && entry.look->view.get() == view)) { return item.first; }
    }
    return {};
}

ServiceState ServiceManager::state(const QString& id) const
{
    const Entry* const entry = d->find(id);
    return entry ? d->stateOf(*entry) : ServiceState {};
}

QStringList ServiceManager::loadedIds() const
{
    QStringList ids;
    for (const auto& item : m_entries)
    {
        if (item.second->view) { ids.append(item.first); }
    }
    return ids;
}

void ServiceManager::reloadActive(bool bypassCache)
{
    reload(d->activeId, bypassCache);
}

void ServiceManager::reload(const QString& id, bool bypassCache)
{
    Entry* const entry = d->find(id);
    if (!entry || (!entry->view && !d->isActive(*entry))) { return; }
    const bool isRefused = entry->reason == LoadFailure::Refused;
    const bool isThere = d->tryAgain(*entry, true);
    entry->retryAttempt = 0;
    entry->crashes.clear();
    if (!entry->view) { d->ensure(*entry); }
    else if (!entry->committed || (isRefused && !isThere)) { entry->navigation = Entry::Navigation::Load; }
    else
    {
        entry->navigation = bypassCache ? Entry::Navigation::HardReload : Entry::Navigation::Reload;
        entry->checkDue = entry->check == 0; // Pressing it again and again must not buy a page that hangs more time.
    }
    d->settle();
}

void ServiceManager::goHome()
{
    Entry* const entry = d->find(d->activeId);
    if (!entry || !url::isWeb(entry->service.url)) { return; }
    const bool isThere = d->tryAgain(*entry, true);
    entry->lastUrl = Private::homeOf(*entry);
    if (!entry->view) { d->ensure(*entry); }
    else
    {
        entry->navigation = isThere ? Entry::Navigation::Reload : Entry::Navigation::Load;
        entry->checkDue = entry->committed && entry->check == 0;
    }
    d->settle();
}

bool ServiceManager::sleep(const QString& id, bool force)
{
    Entry* const entry = d->find(id);
    if (!entry || !entry->view || d->isActive(*entry) || (entry->popups > 0 && !force)) { return false; }
    if (entry->question != 0)
    {
        // The page is being asked already, and the question is the same.
        entry->questionForced = force || (entry->questionManual && entry->questionForced);
        entry->questionManual = true;
        return true;
    }
    d->ask(*entry, true, force);
    d->settle();
    return true;
}

void ServiceManager::sleepOldest(qint64 unusedMs)
{
    const qint64 now = d->clock();
    Entry* oldest = nullptr;
    for (const auto& item : m_entries)
    {
        Entry& entry = *item.second;
        if (entry.question != 0) { return; }
        if (!d->isSpare(entry) || std::max(Private::dueAt(entry, unusedMs), entry.earlyFrom) > now) { continue; }
        if (!oldest || entry.inactiveSince < oldest->inactiveSince) { oldest = &entry; }
    }
    if (!oldest) { return; }
    d->ask(*oldest, false, false);
    oldest->questionEarly = true;
    d->settle();
}

void ServiceManager::retryFailed()
{
    const qint64 now = d->clock();
    for (const auto& item : m_entries)
    {
        Entry& entry = *item.second;
        // Only pages that could not be loaded. One that keeps crashing has none, and waits for the user.
        if (entry.failure == Entry::Failure::None || !entry.view) { continue; }
        if (now >= entry.hurryFrom)
        {
            entry.retryAttempt = 0;
            d->retry(entry);
        }
        else if (!entry.retryAt || *entry.retryAt > entry.hurryFrom) { entry.retryAt = entry.hurryFrom; }
        else { continue; } // It is tried again soon enough.
        entry.hurryFrom = std::max(now, entry.hurryFrom) + RetryAgainMs;
    }
    d->settle();
}

bool ServiceManager::reopenPages(const std::function<void()>& between)
{
    const qint64 now = d->clock();
    const auto busy = [now](const auto& item)
    {
        const Entry& entry = *item.second;
        return entry.popups > 0 || entry.captureUntil > now || entry.mediaUntil > now || entry.question != 0
            || (entry.view && entry.view->isAudible());
    };
    if (std::any_of(m_entries.cbegin(), m_entries.cend(), busy)) { return false; }

    QStringList ids;
    for (const auto& item : m_entries)
    {
        d->dropLook(*item.second);
        if (item.second->serial == 0) { continue; }
        ids.append(item.first);
        d->closePage(*item.second);
    }
    d->settle();
    between();
    for (const QString& id : std::as_const(ids))
    {
        if (Entry* const entry = d->find(id)) { d->ensure(*entry); }
    }
    d->settle();
    return true;
}

void ServiceManager::lock(const QStringList& ids)
{
    close(ids);
    d->settle();
}

void ServiceManager::close(const QStringList& ids)
{
    for (const QString& id : ids)
    {
        Entry* const entry = d->find(id);
        if (!entry) { continue; }
        d->dropLook(*entry);
        d->clearFailure(*entry);
        d->dropView(*entry);
        entry->locked = true;
        // As after a start. Nothing that belonged to the old sign-in is worth coming back to.
        entry->visited = false;
        entry->manuallySlept = false;
        entry->lastUrl = entry->service.url;
        entry->landing.clear();
        entry->startedOver = false;
        entry->signedOutAt.reset();
        entry->retryAttempt = 0;
        entry->crashes.clear();
    }
}

void ServiceManager::unlock(const QStringList& ids)
{
    for (const QString& id : ids)
    {
        Entry* const entry = d->find(id);
        if (!entry) { continue; }
        entry->locked = false;
        if (d->wantsLoaded(*entry)) { d->ensure(*entry); }
    }
    d->settle();
}

bool ServiceManager::canLook(const QString& id) const
{
    const Entry* const entry = d->find(id);
    if (!entry || !entry->service.enabled || !catalog::checks(entry->service) || entry->locked || entry->signedOutAt) { return false; }
    return !entry->look && entry->serial == 0 && entry->popups == 0 && !d->isActive(*entry) && !d->leaving.contains(id);
}

bool ServiceManager::look(const QString& id)
{
    if (!canLook(id)) { return false; }
    Entry* const entry = d->find(id);
    auto page = std::make_unique<Entry>();
    page->service = entry->service;
    page->visited = entry->visited;
    page->lastUrl = Private::homeOf(*entry);
    page->landing = entry->landing;
    d->ensure(*page);
    if (page->serial == 0) { return false; }
    entry->look = std::move(page);
    d->settle();
    return true;
}

void ServiceManager::endLook(const QString& id, LookEnd end)
{
    Entry* const entry = d->find(id);
    if (!entry || !entry->look) { return; }
    d->dropLook(*entry);
    if (end == LookEnd::ToHome) { entry->lastUrl = Private::homeOf(*entry); }
    if (end == LookEnd::SignedOut) { entry->signedOutAt = d->clock(); }
    d->settle();
}

bool ServiceManager::isLooking(const QString& id) const
{
    const Entry* const entry = d->find(id);
    return entry && entry->look;
}

bool ServiceManager::isLook(const WebView* view) const
{
    // No app has a page of its own beside that of a check.
    return view && (view == d->closingLook || isLooking(serviceIdFor(view)));
}

void ServiceManager::protectCapture(const QString& id)
{
    Entry* const entry = d->find(id);
    if (!entry || !entry->view) { return; }
    entry->captureUntil = d->clock() + CaptureGraceMs;
    d->schedule(*entry);
    d->settle();
}

void ServiceManager::popupOpened(const QString& id)
{
    Entry* const entry = d->find(id);
    if (!entry) { return; }
    ++entry->popups;
    d->schedule(*entry);
    d->settle();
}

void ServiceManager::popupClosed(const QString& id)
{
    Entry* const entry = d->find(id);
    if (!entry || entry->popups == 0) { return; }
    --entry->popups;
    d->schedule(*entry);
    d->settle();
}

QUrl ServiceManager::landingUrl(const QString& id) const
{
    const Entry* const entry = d->find(id);
    if (!entry) { return {}; }
    return entry->look ? entry->look->landing : entry->landing;
}

void ServiceManager::tick()
{
    const qint64 now = d->clock();
    const auto due = [now](const std::optional<qint64>& at) { return at && *at <= now; };
    for (const auto& item : m_entries)
    {
        Entry& entry = *item.second;
        if (due(entry.answerBy)) { d->answered(entry, GuestState {}); }
        if (due(entry.retryAt)) { d->retry(entry); }
        if (due(entry.sleepAt)) { d->expire(entry); }
    }
    d->settle();
}

} // namespace hub
