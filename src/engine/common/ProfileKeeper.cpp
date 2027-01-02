/**
 * @file ProfileKeeper.cpp
 * @brief See ProfileKeeper.h.
 *
 * Whatever is called outside may come back in here at once, or end this step. So a state is complete before such a call,
 * and after it everything is looked up again.
 */
#include "engine/common/ProfileKeeper.h"

#include <QFile>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QStringList>

#include <algorithm>
#include <array>
#include <utility>

namespace hub
{

namespace
{

using Text = std::u16string_view;

/** For finding out why an app was signed out: hub.signins.debug=true. Profiles and numbers, never a cookie or an address. */
Q_LOGGING_CATEGORY(signIns, "hub.signins", QtInfoMsg)

/** One line, and no work for it while nobody wants to see it. */
#define HUB_NOTE(name) qCDebug(signIns).noquote() << m_world.now() << (name)

const char* wordFor(CookieFile file)
{
    switch (file)
    {
    case CookieFile::Free: return "free";
    case CookieFile::Held: return "held";
    case CookieFile::Missing: return "missing";
    case CookieFile::Unknown: break;
    }
    return "unknown";
}

const char* wordsFor(LastBrowser last)
{
    switch (last)
    {
    case LastBrowser::Gone: break;
    case LastBrowser::There: return "waits for the last browser to end";
    case LastBrowser::Listed: return "waits until what the last browser had open is forgotten";
    }
    return "waits for the last browser no more";
}

/** After a page was made, also when it is closed at once. Edge may not have opened the file yet, and must not find us at it. */
constexpr int UnusedMs = 500;
/** A page that has not come by then never does. */
constexpr int NeverMs = 60'000;
/** Between two looks whether a page has come that nobody waits for. */
constexpr int ComingMs = 100;
/** Between two tries to empty a list. Each of them writes the whole file. */
constexpr qint64 ListAgainMs = 100;
/** After the encryption was turned on. */
constexpr int LookOnceMoreMs = 10'000;
/** Before each new try. Nothing says what kept Edge from the file, so it gets more time every time. */
constexpr std::array<int, ProfileKeeper::MaxTries> TryPausesMs { 250, 1'000, 2'000 };
constexpr qint64 MaxMarksBytes = 64 * 1024;

/**
 * Those of the page's own profile. Storage.getCookies and Storage.setCookies look alike, but from a page they always mean the
 * default profile of the browser, and say nothing about it: the list is empty, and what is set ends up there.
 */
constexpr auto ReadCookies = u"Network.getAllCookies";
constexpr auto FindCookies = u"Network.getCookies";
constexpr auto SetCookies = u"Network.setCookies";
constexpr auto DeleteCookies = u"Network.deleteCookies";
/** Edge writes all cookies out after it has deleted some, also when there were none to delete. No address ends in "invalid". */
constexpr auto WriteCookies = u"Storage.clearDataForOrigin";
const SecretText WriteParameters(u"{\"origin\":\"https://nothing.comms-hub.invalid\",\"storageTypes\":\"cookies\"}");
const SecretText NoParameters(u"{}");

qint64 lookAgainMs(qint64 waited)
{
    return waited < 1'000 ? 30 : waited < 3'000 ? 100 : 250;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------- the marks

ProfileMarks::ProfileMarks(QString file) : m_file(std::move(file))
{
    QFile saved(m_file);
    if (!saved.open(QIODevice::ReadOnly)) { return; }
    const QStringList lines = QString::fromUtf8(saved.read(MaxMarksBytes)).split(u'\n', Qt::SkipEmptyParts);
    m_profiles = QSet<QString>(lines.cbegin(), lines.cend());
}

void ProfileMarks::add(const QString& profile)
{
    if (m_profiles.contains(profile)) { return; }
    m_profiles.insert(profile);
    save();
}

void ProfileMarks::remove(const QString& profile)
{
    if (m_profiles.remove(profile)) { save(); }
}

void ProfileMarks::save() const
{
    QSaveFile file(m_file);
    if (!file.open(QIODevice::WriteOnly)) { return; }
    file.write(QStringList(m_profiles.cbegin(), m_profiles.cend()).join(u'\n').toUtf8() + '\n');
    file.commit();
}

// --------------------------------------------------------------------------------------------------------------- the wishes

ProfileKeeper::ProfileKeeper(World world) : m_world(std::move(world)), m_store(m_world.store), m_marks(m_world.marksFile), m_vault(m_world.cipher)
{
    if (m_store) { putAwayWhatIsNot(); }
}

void ProfileKeeper::putAwayWhatIsNot()
{
    for (const QString& name : m_store->inTheClear())
    {
        m_profiles[name].isInTheClear = true;
        rest(name);
    }
}

void ProfileKeeper::keepWith(ProfileStore& store)
{
    if (m_store) { return; }
    m_store = &store;
    for (auto& [name, profile] : m_profiles)
    {
        // The browser has it, or is about to.
        if (profile.pages.empty() && !profile.opening && profile.asked.empty()) { continue; }
        profile.isHere = true;
        profile.isInTheClear = true;
    }
    putAwayWhatIsNot();
    // Edge can still be making a folder at this moment, for a page that failed or that nobody waits for any more.
    later(LookOnceMoreMs, [this] { putAwayWhatIsNot(); });
}

ProfileKeeper::~ProfileKeeper()
{
    m_alive.reset();
    std::vector<std::shared_ptr<KeptPage>> pages;
    for (auto& [name, profile] : m_profiles)
    {
        if (profile.opening && profile.opening->page) { pages.push_back(profile.opening->page); }
        for (const Page& page : profile.pages) { pages.push_back(page.page); }
    }
    m_profiles.clear();
    for (const auto& page : pages) { page->close(); }
}

/** A timer may run out while the computer sleeps. Edge has slept as well, and has done nothing meanwhile. */
void ProfileKeeper::later(int ms, std::function<void()> then) const
{
    m_world.after(ms, [this, alive = std::weak_ptr<int>(m_alive), until = m_world.now() + ms, then = std::move(then)]
    {
        if (alive.expired()) { return; }
        const qint64 missing = until - m_world.now();
        if (missing > 0) { later(static_cast<int>(missing), then); }
        else { then(); }
    });
}

quint64 ProfileKeeper::open(Wish wish)
{
    const quint64 id = ++m_last;
    const QString name = wish.profile;
    HUB_NOTE(name) << "wanted by" << id;
    m_profiles[name].wishes.push_back({ id, std::move(wish) });
    settleSoon(name);
    return id;
}

bool ProfileKeeper::cancel(quint64 id)
{
    for (auto& [name, profile] : m_profiles)
    {
        if (std::erase_if(profile.wishes, [id](const Named& one) { return one.id == id; }) == 0) { continue; }
        settleSoon(name);
        if (profile.opening && profile.opening->askedFor == id) { later(GiveUpMs, [this, name] { settle(name); }); }
        return true;
    }
    return false;
}

void ProfileKeeper::close(quint64 id, End end)
{
    if (cancel(id)) { return; }
    for (auto& [name, profile] : m_profiles)
    {
        const auto page = std::ranges::find(profile.pages, id, &Page::id);
        if (page == profile.pages.end()) { continue; }
        page->lost = page->lost || end == End::Lost;
        HUB_NOTE(name) << "left by" << id << (end == End::Closed ? "" : end == End::Crashed ? "after a crash" : "with its browser");
        const bool isLast = std::ranges::none_of(profile.pages, [&](const Page& other)
        {
            return other.id != id && other.state == State::InUse && !other.lost && other.browser == page->browser;
        });
        if (page->lost || page->purpose == Purpose::Erasing)
        {
            closeFirst(name, [id](const Page& one) { return one.id == id; });
        }
        else
        {
            const bool waits = end == End::Crashed && isLast && !page->isForgotten;
            page->state = waits ? State::Crashed : State::Leaving;
            const auto held = page->page;
            held->refuseAll();
            if (waits)
            {
                later(CrashedMs, [this, name, id]
                {
                    for (Page& one : m_profiles[name].pages) { if (one.id == id && one.state == State::Crashed) { one.state = State::Leaving; } }
                    settle(name);
                });
            }
        }
        settle(name);
        return;
    }
}

void ProfileKeeper::forget(const QString& profile)
{
    drop(profile);
    Profile& known = m_profiles[profile];
    for (Page& page : known.pages) { page.isForgotten = true; }
    // Also when the page is gone that it was asked for beside: Edge may have kept the profile for it.
    for (auto& [step, asked] : known.asked) { asked.isForgotten = true; }
    if (std::optional<Opening>& opening = known.opening; opening && opening->page)
    {
        opening->isForgotten = opening->isForgotten || opening->isShared || opening->stage == Stage::Restoring;
    }
    settleSoon(profile);
}

void ProfileKeeper::emptied(const QString& profile)
{
    expectNoMark(profile);
    drop(profile);
}

void ProfileKeeper::lost(const void* browser)
{
    for (auto& [name, profile] : m_profiles)
    {
        for (Page& page : profile.pages) { page.lost = page.lost || page.browser == browser; }
        // Not from in here: a page reports this from an event, and Edge refuses to close any during one.
        later(0, [this, name, browser]
        {
            Profile& known = m_profiles[name];
            while (closeFirst(name, [](const Page& page) { return page.lost && page.state != State::InUse; })) {}
            // One that is still being made gets its answer from Edge.
            if (known.opening && known.opening->browser == browser && known.opening->page)
            {
                const Opening gone = *std::exchange(known.opening, std::nullopt);
                gone.page->close();
                fail(name, gone.askedFor, -1);
                return;
            }
            settle(name);
        });
    }
}

void ProfileKeeper::letCrashedGo()
{
    for (auto& [name, profile] : m_profiles)
    {
        for (Page& page : profile.pages) { if (page.state == State::Crashed) { page.state = State::Leaving; } }
        settleSoon(name);
    }
}

// ------------------------------------------------------------------------------------------------------------- a page opens

bool ProfileKeeper::hasPage(const QString& name, const void* browser) const
{
    return std::ranges::any_of(m_profiles.at(name).pages, [browser](const Page& page) { return !page.lost && page.browser == browser; });
}

const ProfileKeeper::Page* ProfileKeeper::oldPage(const Profile& profile, const void* browser)
{
    const auto found = std::ranges::find_if(profile.pages, [browser](const Page& page)
    {
        return page.state != State::InUse && !page.lost && page.browser == browser;
    });
    return found == profile.pages.end() ? nullptr : &*found;
}

bool ProfileKeeper::closeFirst(const QString& name, const std::function<bool(const Page& page)>& which)
{
    Profile& profile = m_profiles[name];
    const auto found = std::ranges::find_if(profile.pages, which);
    if (found == profile.pages.end()) { return false; }
    const auto page = std::move(found->page);
    const bool wasLost = found->lost;
    profile.notBefore = std::max(profile.notBefore, found->madeAt + UnusedMs);
    profile.pages.erase(found);
    if (wasLost) { page->close(); }                         // Nothing is left that could hear of it.
    else { closeNow(name, *page); }
    return true;
}

void ProfileKeeper::closeNow(const QString& name, KeptPage& page)
{
    m_lastClosed = name;
    m_lastClosedAt = m_world.now();
    page.close();
}

std::optional<ProfileKeeper::Closed> ProfileKeeper::lastClosed() const
{
    if (m_lastClosed.isEmpty()) { return std::nullopt; }
    return Closed { m_lastClosed, m_world.now() - m_lastClosedAt };
}

ProfileKeeper::Opening* ProfileKeeper::current(const QString& name, quint64 step)
{
    std::optional<Opening>& opening = m_profiles[name].opening;
    return opening && opening->step == step ? &*opening : nullptr;
}

quint64 ProfileKeeper::nextStep(Opening& opening)
{
    opening.step = ++m_last;
    return opening.step;
}

/** Opens a page for the first in the queue, unless one is on its way. */
void ProfileKeeper::serve(const QString& name)
{
    Profile& profile = m_profiles[name];
    bool mayStillCome = false;
    if (profile.opening && profile.opening->stage != Stage::Gate)
    {
        // A page that Edge still makes is for the next one, but not one that never comes.
        const Opening& known = *profile.opening;
        const bool isGivenUp = known.stage == Stage::Creating && m_world.now() - known.askedAt >= GiveUpMs
            && std::ranges::find(profile.wishes, known.askedFor, &Named::id) == profile.wishes.end();
        if (!isGivenUp || profile.wishes.empty()) { return; }
        mayStillCome = profile.wishes.front().wish.browser == known.browser;
        profile.opening.reset();
    }
    const bool isErased = std::ranges::any_of(profile.pages, [](const Page& page) { return page.purpose == Purpose::Erasing && !page.lost; });
    if (profile.wishes.empty()) { profile.waited = 0; }
    if (profile.wishes.empty() || isErased)
    {
        profile.opening.reset();
        return;
    }
    if (!isBack(name))
    {
        if (profile.opening) { nextStep(*profile.opening); } // What it waits meanwhile is not for the file.
        return;
    }
    const Wish& wish = profile.wishes.front().wish;
    if (!profile.opening)
    {
        profile.opening = Opening();                        // Clang takes no emplace() here.
        profile.opening->waited = std::exchange(profile.waited, 0);
    }
    Opening& opening = *profile.opening;
    opening.browser = wish.browser;
    // Edge may still open the file for one that was given up. The two share the profile, so there is nothing to wait for.
    if (!mayStillCome && !hasPage(name, wish.browser) && !passesGate(name, profile, opening)) { return; }

    opening.stage = Stage::Creating;
    opening.askedFor = profile.wishes.front().id;
    opening.askedAt = m_world.now();
    const quint64 step = nextStep(opening);
    // Also one that is still being made keeps what the profile had in memory.
    const auto isForgotten = [&opening](const Page& page) { return page.isForgotten && !page.lost && page.browser == opening.browser; };
    const auto hasForgotten = [&opening](const auto& one) { return one.second.isForgotten && one.second.browser == opening.browser; };
    std::erase_if(profile.asked, [&opening](const auto& one) { return opening.askedAt - one.second.at >= NeverMs; });
    profile.asked[step] = { opening.browser, opening.askedAt,
                            std::ranges::any_of(profile.pages, isForgotten) || std::ranges::any_of(profile.asked, hasForgotten) };
    const auto create = wish.create;
    // Should Edge drop them while it makes the page.
    const auto other = wish.purpose == Purpose::Page ? anyPage(name, wish.browser) : nullptr;
    if (other) { read(name, other.get(), [](bool) {}); }
    create([this, alive = std::weak_ptr<int>(m_alive), name, browser = opening.browser, step](long result, const std::shared_ptr<KeptPage>& page)
    {
        if (!alive.expired()) { created(name, browser, step, result, page); }
        else if (page) { page->close(); }
    });
}

/** Gone as well while any profile has a page, or one on its way: then the browser that is there is ours, and takes the next one as well. */
LastBrowser ProfileKeeper::lastBrowser() const
{
    if (!m_store || !m_world.last) { return LastBrowser::Gone; }
    const bool isOurs = std::ranges::any_of(m_profiles, [now = m_world.now()](const auto& entry)
    {
        const Profile& profile = entry.second;
        return !std::ranges::all_of(profile.pages, &Page::lost) || (profile.opening && profile.opening->page)
            || std::ranges::any_of(profile.asked, [now](const auto& one) { return now - one.second.at < NeverMs; });
    });
    return isOurs ? LastBrowser::Gone : m_world.last();
}

bool ProfileKeeper::passesGate(const QString& name, Profile& profile, Opening& opening)
{
    const qint64 now = m_world.now();
    // One was asked for in the place of a late one, and that came after all. The other one may still open the file.
    if (std::ranges::any_of(profile.asked, [now](const auto& one) { return now - one.second.at < GiveUpMs; }))
    {
        later(ComingMs, [this, name, step = nextStep(opening)] { if (current(name, step)) { serve(name); } });
        return false;
    }
    // A page of the browser that is being left has it open, and that one must not find us at the file either.
    const bool mayLook = now >= profile.notBefore && std::ranges::all_of(profile.pages, &Page::lost);
    const LastBrowser last = mayLook ? lastBrowser() : LastBrowser::Gone;
    if (mayLook && last != std::exchange(opening.last, last)) { HUB_NOTE(name) << wordsFor(last); }
    if (last == LastBrowser::Listed && !opening.listedAt) { opening.listedAt = now; }
    const qint64 listLeft = last == LastBrowser::Listed ? *opening.listedAt + ListMs - now : 0;
    opening.file = mayLook && last != LastBrowser::There && listLeft <= 0 ? m_world.look(name) : CookieFile::Held;
    const qint64 left = std::max({ std::min(GateMs - opening.waitedHere, RetryUntilMs - opening.waited), profile.notBefore - now, listLeft });
    if (last == LastBrowser::There && left <= 0)
    {
        refuse(name, LastThere);
        return false;
    }
    if (opening.file != CookieFile::Held || left <= 0)
    {
        HUB_NOTE(name) << "cookie file" << wordFor(opening.file) << "after" << opening.waitedHere << "ms, try" << opening.tries + 1;
        return true;
    }
    const qint64 again = std::max(lookAgainMs(opening.waitedHere), last == LastBrowser::Listed ? ListAgainMs : 0);
    const qint64 wait = std::min(std::max(profile.notBefore - now, again), left);
    later(static_cast<int>(wait), [this, name, wait, step = nextStep(opening)]
    {
        Opening* const waiting = current(name, step);
        if (!waiting) { return; }
        waiting->waitedHere += wait;
        waiting->waited += wait;
        serve(name);
    });
    return false;
}

void ProfileKeeper::created(const QString& name, const void* browser, quint64 step, long result, const std::shared_ptr<KeptPage>& page)
{
    Profile& profile = m_profiles[name];
    const auto asked = profile.asked.extract(step);
    Opening* opening = current(name, step);
    if (!opening && page && profile.opening && profile.opening->browser == browser && !profile.opening->page)
    {
        // It was given up and comes after all. Whichever comes first is the one, and the other one goes when it comes.
        opening = &*profile.opening;
        opening->stage = Stage::Creating;
        step = nextStep(*opening);
    }
    HUB_NOTE(name) << "made" << (page ? "a page" : "no page") << (opening ? "" : "for nobody");
    if (!opening)
    {
        profile.notBefore = m_world.now() + UnusedMs;
        // It has kept the profile as it was, or has the file by now.
        if (page && profile.opening && profile.opening->stage != Stage::Gate) { profile.opening->isBesideLate = true; }
        if (page && hasPage(name, browser)) { closeUnused(name, page, browser, !asked.empty() && asked.mapped().isForgotten); }
        else if (page) { page->close(); }
        return;
    }
    if (result < 0 || !page)
    {
        const quint64 askedFor = opening->askedFor;
        profile.opening.reset();
        profile.notBefore = m_world.now() + UnusedMs;
        fail(name, askedFor, result < 0 ? result : -1);
        return;
    }
    opening->page = page;
    opening->madeAt = m_world.now();
    const bool isShared = hasPage(name, opening->browser); // Now, not when it was asked for: the other one may have gone since.
    opening->isShared = isShared;
    opening->isForgotten = !asked.empty() && asked.mapped().isForgotten;
    if (isShared) { change(name); }
    else if (profile.wishes.empty() || profile.wishes.front().wish.browser != opening->browser) { ready(name); }
    // The file of the entries can be lost, and our cookie in a profile that is empty by now would make it look like the right one.
    // While somebody has the file, only a mark can tell that Edge has it too, also if none is expected: it may not have been noted in time.
    else if (m_marks.contains(name) || profile.hasOurs || opening->file == CookieFile::Held) { knock(name); }
    else
    {
        // A new profile, or one from before there were marks. A slow Edge may need seconds to answer, and the answer tells nothing.
        mark(name);
        restore(name);
    }
}

/** Whoever has gone meanwhile hears nothing, and the next one was not refused anything yet. */
void ProfileKeeper::fail(const QString& name, quint64 askedFor, long result)
{
    std::deque<Named>& wishes = m_profiles[name].wishes;
    if (!wishes.empty() && wishes.front().id == askedFor)
    {
        Named first = std::move(wishes.front());
        wishes.pop_front();
        // Its owner may want to give the browser up, and checks whether anybody else still holds it.
        first.wish.create = nullptr;
        first.wish.opened(result, nullptr);
    }
    settle(name);
}

/** For everybody who waits for this profile, or each of them would wait as long again. */
void ProfileKeeper::refuse(const QString& name, long result)
{
    Profile& profile = m_profiles[name];
    HUB_NOTE(name) << (result == LastThere ? "refused, the last browser is still there" : "refused, somebody else has the file");
    profile.notBefore = m_world.now() + UnusedMs;
    const auto page = std::exchange(profile.opening, std::nullopt)->page;
    if (page) { closeNow(name, *page); }
    refuseAll(name, result);
    settle(name);
}

void ProfileKeeper::refuseAll(const QString& name, long result)
{
    // Whoever hears of it may already want the next one.
    const quint64 last = m_last;
    std::deque<Named>& wishes = m_profiles[name].wishes;
    while (!wishes.empty() && wishes.front().id <= last)
    {
        Named first = std::move(wishes.front());
        wishes.pop_front();
        first.wish.create = nullptr;
        first.wish.opened(result, nullptr);
    }
}

void ProfileKeeper::knock(const QString& name)
{
    Opening& opening = *m_profiles[name].opening;
    opening.stage = Stage::Knocking;
    opening.knockedAt = m_world.now();
    const quint64 step = opening.knock = nextStep(opening);
    later(KnockMs, [this, name, step] { knocked(name, step, std::nullopt); });
    const auto page = opening.page;
    page->findMark([this, name, step](std::optional<bool> found) { knocked(name, step, found); });
}

void ProfileKeeper::knocked(const QString& name, quint64 knock, std::optional<bool> found)
{
    std::optional<Opening>& opening = m_profiles[name].opening;
    if (!opening || opening->knock != knock) { return; }
    const bool isInTime = opening->stage == Stage::Knocking;
    if (!found && !isInTime) { return; }
    HUB_NOTE(name) << "mark" << (!found ? "not told" : *found ? "found" : "missing") << (isInTime ? "" : "after all");
    opening->waited += m_world.now() - std::exchange(opening->knockedAt, m_world.now());
    if (!found)
    {
        // Edge may be waiting for the file as well, and whoever got this page would sign in to it for nothing.
        if (opening->file == CookieFile::Held) { refuse(name); }
        else { restore(name); }
        return;
    }
    opening->knock = 0;
    if (!*found)
    {
        // Without it the file was not opened. Other lasting cookies prove nothing: Edge listed some while every sign-in was gone.
        const bool isLastTry = opening->tries >= MaxTries || opening->waited >= RetryUntilMs;
        // A page that Edge still makes from before may have kept a profile without the file all the time.
        const std::map<quint64, Asked>& asked = m_profiles[name].asked;
        const bool mayBeOld = opening->isBesideLate
            || std::ranges::any_of(asked, [&opening](const auto& one) { return one.second.browser == opening->browser; });
        if (!isLastTry || opening->file == CookieFile::Held || mayBeOld)
        {
            if (isLastTry) { refuse(name); }
            else { beginAgain(name, TryPausesMs.at(static_cast<std::size_t>(opening->tries++))); }
            return;
        }
        Profile& profile = m_profiles[name];
        // Also if it was there earlier in this run. Only the file can tell which of the two is the newer one, and the store looks into it.
        if (m_store && !profile.hasGoneBack && m_store->canGoBack(name))
        {
            const bool isOpen = !std::ranges::all_of(profile.pages, &Page::lost)
                || std::ranges::any_of(asked, [now = m_world.now()](const auto& one) { return now - one.second.at < NeverMs; });
            if (isOpen)
            {
                refuse(name);                               // Another browser may still have it, or get it.
                return;
            }
            profile.waited = opening->waited;
            const auto page = std::exchange(opening, std::nullopt)->page;
            closeNow(name, *page);
            goBack(name, m_world.now() + GoBackMs);
            return;
        }
        expectNoMark(name);                                 // Should our cookie alone be gone, it costs these tries only once.
    }
    else { proved(name); }
    mark(name);
    if (isInTime) { restore(name); }
}

void ProfileKeeper::beginAgain(const QString& name, int pauseMs)
{
    Profile& profile = m_profiles[name];
    Opening& opening = *profile.opening;
    profile.notBefore = m_world.now() + pauseMs;
    opening.stage = Stage::Gate;
    opening.waitedHere = 0;
    opening.knock = 0;
    opening.isBesideLate = false;
    nextStep(opening);
    closeNow(name, *std::exchange(opening.page, nullptr));
    serve(name);
    rest(name);                                             // Nobody may be waiting any more.
}

void ProfileKeeper::mark(const QString& name)
{
    const Profile& profile = m_profiles[name];
    if (!profile.wishes.empty() && profile.wishes.front().wish.purpose == Purpose::Erasing) { return; }
    const auto page = profile.opening->page;
    page->setMark();
    // While somebody has the file, Edge may keep it in memory only. Then it proves nothing.
    if (m_marks.contains(name) || profile.opening->file == CookieFile::Held) { return; }
    // It is expected only from when Edge has shown it and has written it. So a browser that is killed now costs the next
    // start nothing, nor does one that refuses such a cookie. The page is held by nobody here: closed, it answers no more.
    page->findMark([this, name, asked = page.get()](std::optional<bool> found)
    {
        if (!found.value_or(false)) { return; }
        asked->devTools(WriteCookies, WriteParameters, [this, name](bool ok, Text)
        {
            if (!ok) { return; }
            m_marks.add(name);
            m_profiles[name].isMarked = true;
        });
    });
}

void ProfileKeeper::restore(const QString& name)
{
    const Profile& profile = m_profiles[name];
    const Wish* const wish = profile.wishes.empty() ? nullptr : &profile.wishes.front().wish;
    const bool isForPage = wish && wish->purpose == Purpose::Page && wish->browser == profile.opening->browser;
    std::optional<SessionCookies> kept = isForPage ? m_vault.get(name) : std::nullopt;
    if (!kept || kept->isEmpty())
    {
        ready(name);
        return;
    }
    const auto cookies = std::make_shared<const SessionCookies>(std::move(*kept));
    HUB_NOTE(name) << "gets" << cookies->count() << "session cookies back";
    Opening& opening = *m_profiles[name].opening;
    opening.stage = Stage::Restoring;
    const quint64 step = nextStep(opening);
    later(RestoreMs, [this, name, step] { if (current(name, step)) { ready(name); } });
    const auto page = opening.page;
    give(page.get(), cookies, [this, name, step] { return current(name, step) != nullptr; }, [this, name, step, cookies] { compare(name, step, cookies); });
}

void ProfileKeeper::compare(const QString& name, quint64 step, const std::shared_ptr<const SessionCookies>& cookies)
{
    const Opening* const opening = current(name, step);
    if (!opening) { return; }
    const auto page = opening->page;
    page->devTools(ReadCookies, NoParameters, [this, name, step, cookies, asked = page.get()](bool ok, Text answer)
    {
        if (!current(name, step)) { return; }
        const std::optional<SessionCookies> now = ok ? SessionCookies::from(answer) : std::nullopt;
        const std::vector<SecretText> wrong = now ? cookies->toDelete(*now) : std::vector<SecretText> {};
        HUB_NOTE(name) << "has" << (now ? now->count() : 0) << "of them," << wrong.size() << "wrong";
        if (wrong.empty())
        {
            ready(name);
            return;
        }
        const auto missing = std::make_shared<std::size_t>(wrong.size());
        for (const SecretText& one : wrong)
        {
            asked->devTools(DeleteCookies, one, [this, name, step, missing](bool, Text)
                            { if (--*missing == 0 && current(name, step)) { ready(name); } });
        }
    });
}

/**
 * New before old: the page is there, so those can go that nobody has any more. Also those that are being read, for the new one shares
 * what they had. They are read once more, for they have run until now.
 */
void ProfileKeeper::change(const QString& name)
{
    Profile& profile = m_profiles[name];
    Opening& opening = *profile.opening;
    opening.stage = Stage::Changing;
    const quint64 step = nextStep(opening);
    const Wish* const wish = profile.wishes.empty() ? nullptr : &profile.wishes.front().wish;
    if (!wish || wish->browser != opening.browser)
    {
        ready(name);
        return;
    }
    const Page* const old = oldPage(profile, opening.browser);
    if (!old || wish->purpose == Purpose::Erasing || opening.isForgotten)
    {
        changed(name);
        return;
    }
    const auto goOn = [this, name, step] { if (current(name, step)) { changed(name); } };
    later(ChangeMs, goOn);
    // One whose process has crashed may not answer.
    const auto page = old->state == State::Crashed ? opening.page : old->page;
    // From inside an answer, Edge would close them only after THE SECOND LOOK.
    read(name, page.get(), [this, goOn](bool) { later(0, goOn); });
}

void ProfileKeeper::changed(const QString& name)
{
    Profile& profile = m_profiles[name];
    const quint64 step = nextStep(*profile.opening);
    const void* const browser = profile.opening->browser;
    while (closeFirst(name, [browser](const Page& old) { return old.state != State::InUse && old.browser == browser; })) {}
    if (!current(name, step)) { return; }
    const std::deque<Named>& wishes = profile.wishes;
    if (profile.opening->isForgotten || wishes.empty() || wishes.front().wish.purpose == Purpose::Erasing)
    {
        ready(name);
        return;
    }
    lookAgain(name, browser);
    const auto goOn = [this, name, step] { if (current(name, step)) { ready(name); } };
    later(ChangeMs, goOn);
    const auto page = profile.opening->page;
    lookAfter(name, page.get(), goOn);
}

/** Like any other page that closes beside others. They may even have gone meanwhile, and then what they had is in here alone. */
void ProfileKeeper::closeUnused(const QString& name, const std::shared_ptr<KeptPage>& page, const void* browser, bool isForgotten)
{
    Page unused { .id = ++m_last, .page = page, .browser = browser, .state = State::Leaving, .madeAt = m_world.now() };
    unused.isForgotten = isForgotten;
    m_profiles[name].pages.push_back(std::move(unused));
    page->refuseAll();
    lookAgain(name, browser);                               // It may stay for a while, and Edge may have dropped them as it was made.
    settleSoon(name);
}

/** The page is as it should be. */
void ProfileKeeper::ready(const QString& name)
{
    Profile& profile = m_profiles[name];
    Opening& opening = *profile.opening;
    const bool isWanted = !profile.wishes.empty() && profile.wishes.front().wish.browser == opening.browser;
    const bool isShared = hasPage(name, opening.browser);
    if (isWanted && oldPage(profile, opening.browser))
    {
        change(name);                                       // Somebody has left one meanwhile.
        return;
    }
    if (isWanted && opening.isForgotten && !isShared && opening.renewals < MaxRenewals && opening.waited < RetryUntilMs)
    {
        ++opening.renewals;
        beginAgain(name, UnusedMs);
        return;
    }
    const Opening opened = *std::exchange(profile.opening, std::nullopt);
    if (!isWanted)
    {
        profile.notBefore = m_world.now() + UnusedMs;
        if (opened.isShared) { closeUnused(name, opened.page, opened.browser, opened.isForgotten); }
        else { closeNow(name, *opened.page); }
        settle(name);
        return;
    }
    Named first = std::move(profile.wishes.front());
    profile.wishes.pop_front();
    HUB_NOTE(name) << "handed to" << first.id;
    Page page { .id = first.id, .page = opened.page, .browser = opened.browser, .purpose = first.wish.purpose, .madeAt = opened.madeAt };
    page.isForgotten = opened.isForgotten && std::ranges::any_of(profile.pages, [&](const Page& one) { return one.isForgotten && one.browser == opened.browser; });
    profile.pages.push_back(std::move(page));
    if (first.wish.purpose == Purpose::Page)
    {
        if (!opened.isShared)
        {
            // It has them now. They stay in here for a moment, should Edge still drop them for a page that went as this one was made.
            // Then it is asked for what its site has made of them, should Edge end before the first copy.
            if (profile.keptAt)
            {
                profile.keptAt = m_world.now();
                profile.keptFrom = opened.browser;
                later(FreshMs, [this, name, at = profile.keptAt] { if (m_profiles[name].keptAt == at) { drop(name); copy(name); } });
            }
            opened.page->devTools(SetCookies, SessionCookies::ours().toSet(), [](bool, Text) {});
            lookAgain(name, opened.browser);
        }
        copyAgain(name, first.id);
    }
    first.wish.create = nullptr;
    first.wish.opened(0, opened.page.get());
    settle(name);
}

// ------------------------------------------------------------------------------------------------------------ a page closes

/** Owners call from inside an event of their page, and Edge refuses to close another one during it. */
void ProfileKeeper::settleSoon(const QString& name)
{
    later(0, [this, name] { settle(name); });
}

/** Lets those pages go that nobody will come after, and opens one if somebody waits. */
void ProfileKeeper::settle(const QString& name)
{
    Profile& profile = m_profiles[name];
    const std::optional<Opening>& opening = profile.opening;
    const bool isWanted = opening && !profile.wishes.empty() && profile.wishes.front().wish.browser == opening->browser;
    if (opening && opening->stage == Stage::Changing && !isWanted)
    {
        ready(name);                                        // Its answers are for nobody now.
        return;
    }
    const auto mayGo = [&profile](const Page& page)
    {
        return page.state == State::Leaving
            && std::ranges::none_of(profile.wishes, [&page](const Named& one) { return one.wish.browser == page.browser; })
            && std::ranges::none_of(profile.pages, [&page](const Page& one) { return one.state == State::Reading && one.browser == page.browser; });
    };
    // Also when somebody waits: the next one is not to go on with it.
    while (closeFirst(name, [](const Page& page) { return page.state != State::InUse && page.isForgotten; })) { drop(name); }
    serve(name);
    const auto last = std::ranges::find_if(profile.pages, mayGo);
    if (last == profile.pages.end())
    {
        rest(name);
        return;
    }

    last->state = State::Reading;
    last->reading = ++m_last;
    const auto page = last->page;
    const quint64 reading = last->reading;
    later(ReadMs, [this, name, reading] { haveRead(name, reading, false, true); });
    read(name, page.get(), [this, name, reading](bool ok) { haveRead(name, reading, ok, false); });
}

void ProfileKeeper::haveRead(const QString& name, quint64 reading, bool ok, bool isLate)
{
    Profile& profile = m_profiles[name];
    const auto isThis = [reading](const Page& page) { return page.reading == reading && page.state == State::Reading; };
    const auto page = std::ranges::find_if(profile.pages, isThis);
    if (page == profile.pages.end()) { return; }
    page->reading = 0;                                      // Only once.
    const quint64 id = page->id;
    HUB_NOTE(name) << (ok ? "read" : "not read") << id;
    const bool isLast = std::ranges::none_of(profile.pages, [&page](const Page& one) { return one.state == State::InUse && one.browser == page->browser; });
    if (!ok && (isLast || !isFresh(name, page->browser))) { drop(name); }
    // The next page, in another browser, may be getting older ones at this moment.
    if (ok && profile.opening && profile.opening->stage == Stage::Restoring) { restore(name); }
    // From inside an answer, Edge would close it only after THE SECOND LOOK.
    later(0, [this, name, id, isForAll = ok || isLate]
    {
        Profile& known = m_profiles[name];
        const auto isRead = [id](const Page& one) { return one.id == id && one.state == State::Reading; };
        const auto done = std::ranges::find_if(known.pages, isRead);
        if (done == known.pages.end()) { return; }
        const void* const browser = done->browser;
        // Somebody may have come meanwhile. Then it stays until the new page is there.
        const bool isAwaited = std::ranges::any_of(known.wishes, [browser](const Named& one) { return one.wish.browser == browser; });
        if (isAwaited) { done->state = State::Leaving; }
        else
        {
            // What one has, all have. And when Edge does not answer one of them, it does not answer the next one either.
            const auto isDone = [&](const Page& one)
            {
                return isRead(one) || (isForAll && one.browser == browser && (one.state == State::Leaving || one.state == State::Reading));
            };
            while (closeFirst(name, isDone)) {}
            lookAfterOthers(name, browser);
            lookAgain(name, browser);
        }
        settle(name);
    });
}

/** For the next page, should the browser end before this one closes. */
void ProfileKeeper::copy(const QString& name)
{
    const auto isOpen = [](const Page& page)
    {
        return page.state == State::InUse && page.purpose == Purpose::Page && !page.lost && !page.isForgotten;
    };
    const std::vector<Page>& pages = m_profiles[name].pages;
    const auto page = std::ranges::find_if(pages, isOpen);
    if (page == pages.end()) { return; }
    const auto held = page->page;
    read(name, held.get(), [](bool) {});
}

void ProfileKeeper::copyAgain(const QString& name, quint64 id)
{
    later(CopyMs, [this, name, id]
    {
        const std::vector<Page>& pages = m_profiles[name].pages;
        if (std::ranges::find(pages, id, &Page::id) == pages.end()) { return; }
        copy(name);
        copyAgain(name, id);
    });
}

// ----------------------------------------------------------------------------------------------------- nobody has the profile

/** Whether the browser may have it now. If not, that is seen to, and settle() comes again. */
bool ProfileKeeper::isBack(const QString& name)
{
    if (!m_store) { return true; }
    Profile& profile = m_profiles[name];
    const Named& first = profile.wishes.front();
    const bool isErasing = first.wish.purpose == Purpose::Erasing;
    const bool isReady = isErasing ? first.id <= profile.forgotten : profile.isHere;
    // Settling touches nothing that a page has.
    if (isReady && (!profile.task || *profile.task == Task::Settle)) { return true; }
    if (!profile.task) { start(name, isErasing || profile.isToForget ? Task::Forget : Task::GetBack); }
    else if (*profile.task == Task::PutAway) { m_store->stop(name); }
    return false;
}

void ProfileKeeper::start(const QString& name, Task task)
{
    Profile& profile = m_profiles[name];
    profile.task = task;
    if (task == Task::PutAway) { profile.isHere = false; }
    m_store->run(task, name, [this, alive = std::weak_ptr<int>(m_alive), name, task](const StoreResult& result)
    {
        if (alive.expired()) { return; }
        m_profiles[name].task.reset();
        done(name, task, result);
        settle(name);
    });
}

void ProfileKeeper::done(const QString& name, Task task, const StoreResult& result)
{
    using Outcome = StoreResult::Outcome;
    Profile& profile = m_profiles[name];
    const bool isDone = result.outcome == Outcome::Done;
    switch (task)
    {
    case Task::GetBack:
        profile.trouble = result;
        profile.isInTheClear = true;                        // Also if that did not work: what came out of the file may still lie there.
        profile.hasOurs = result.hasOurs;
        if (isDone) { profile.isHere = true; }
        else { refuseAll(name, NotBack); }
        return;
    case Task::PutAway:
        // One that is too large waits for "Quit".
        profile.isInTheClear = (!isDone && result.outcome != Outcome::TooLarge) || result.isRestLeft;
        // Somebody lets go of a file in a moment. Whatever else kept it from being put away does not go so soon, and one that has been written
        // for nothing would be written all day long: these wait as long as after their last page.
        if ((result.outcome == Outcome::NotNow && !result.hasWritten) || result.isRestLeft) { profile.putAwayAt = m_world.now() + PutAwayAgainMs; }
        else if (result.outcome != Outcome::Stopped) { profile.putAwayAt.reset(); }
        if (isDone)
        {
            ++profile.away;
            if (profile.isMarked) { profile.hasGoneBack = false; } // What is encrypted now has our cookie, and may be needed.
            profile.isMarked = profile.willSettle = false;
        }
        return;
    case Task::Forget:
        profile.isToForget = false;
        if (isDone)
        {
            profile.forgotten = m_last;
            profile.isHere = false;
            profile.isInTheClear = false;
        }
        else if (!profile.wishes.empty() && profile.wishes.front().wish.purpose == Purpose::Page)
        {
            profile.isHere = true;                          // What the browser makes now counts more than what could not be deleted.
            profile.isInTheClear = true;
        }
        else
        {
            profile.isToForget = true;
            if (!profile.wishes.empty()) { fail(name, profile.wishes.front().id, NotBack); }
        }
        return;
    case Task::Settle:
    case Task::GoBack: return;
    }
}

void ProfileKeeper::expectNoMark(const QString& name)
{
    m_marks.remove(name);
    m_profiles[name].hasOurs = false;
}

/** Our cookie is there, so the profile is what it was. */
void ProfileKeeper::proved(const QString& name)
{
    Profile& profile = m_profiles[name];
    if (!m_store || !profile.isHere) { return; }
    profile.hasGoneBack = false;
    m_store->proved(name);
    if (std::exchange(profile.willSettle, true)) { return; }
    later(m_store->settleAfterMs(), [this, name, away = profile.away]
    {
        Profile& known = m_profiles[name];
        if (known.away != away) { return; }                 // That has got rid of it as well.
        known.willSettle = false;
        settleIfGood(name);
    });
}

/** The browser can have lost everything since, and then what the profile was made of is all there is. Nobody else may look into the file while
 *  a page has it. Without a page, or an answer, nothing is settled: the next PutAway looks into the file before it gets rid of anything. */
void ProfileKeeper::settleIfGood(const QString& name)
{
    const std::vector<Page>& pages = m_profiles[name].pages;
    const auto isOne = [](const Page& page) { return page.purpose == Purpose::Page && !page.lost && page.state != State::Crashed; };
    const auto open = std::ranges::find_if(pages, isOne);
    if (open == pages.end()) { return; }
    const auto page = open->page;
    page->findMark([this, name, away = m_profiles[name].away](std::optional<bool> found)
    {
        const Profile& profile = m_profiles[name];
        if (found.value_or(false) && profile.isHere && !profile.task && profile.away == away) { start(name, Task::Settle); }
    });
}

/** The browser lets go of it a moment after its page. */
void ProfileKeeper::goBack(const QString& name, qint64 until)
{
    Profile& profile = m_profiles[name];
    HUB_NOTE(name) << "does not work any more";
    profile.task = Task::GoBack;
    profile.isHere = false;
    m_store->run(Task::GoBack, name, [this, alive = std::weak_ptr<int>(m_alive), name, until](const StoreResult& result)
    {
        if (alive.expired()) { return; }
        if (result.outcome == StoreResult::Outcome::NotNow && m_world.now() < until)
        {
            later(GoBackAgainMs, [this, name, until] { goBack(name, until); });
            return;
        }
        Profile& known = m_profiles[name];
        known.task.reset();
        if (result.outcome == StoreResult::Outcome::NotNow)
        {
            // As often as it takes: whoever got a page now would sign in to an empty profile, while the old sign-in is safe on the disk.
            known.waited = 0;
            refuseAll(name, InUse);
        }
        else
        {
            known.hasGoneBack = true;
            if (result.outcome != StoreResult::Outcome::Done) { expectNoMark(name); } // It is as if there had been nothing to go back to.
        }
        settle(name);
    });
}

/** Has it put away once it was left alone for long enough. */
void ProfileKeeper::rest(const QString& name)
{
    Profile& profile = m_profiles[name];
    const bool isUsed = !profile.pages.empty() || !profile.wishes.empty() || profile.opening || profile.task;
    if (isUsed || !profile.isInTheClear)
    {
        profile.putAwayAt.reset();
        return;
    }
    const qint64 now = m_world.now();
    if (!profile.putAwayAt) { profile.putAwayAt = now + m_store->putAwayAfterMs(); }
    qint64 at = std::max(*profile.putAwayAt, profile.notBefore);
    // One that the browser still makes opens the profile, though nobody waits for it any more.
    for (const auto& [step, asked] : profile.asked) { at = std::max(at, asked.at + NeverMs); }
    if (at <= now)
    {
        start(name, Task::PutAway);
        return;
    }
    if (std::exchange(profile.isResting, true)) { return; }
    later(static_cast<int>(at - now), [this, name]
    {
        m_profiles[name].isResting = false;
        rest(name);
    });
}

bool ProfileKeeper::isWithStore(const QString& profile) const
{
    const auto known = m_profiles.find(profile);
    return known != m_profiles.end() && known->second.task && *known->second.task != Task::Settle;
}

StoreResult ProfileKeeper::trouble(const QString& profile) const
{
    const auto known = m_profiles.find(profile);
    return known == m_profiles.end() ? StoreResult() : known->second.trouble;
}

// ---------------------------------------------------------------------------------------------------------- the second look

/** Gives them to the page, all at once. */
void ProfileKeeper::give(KeptPage* page, const std::shared_ptr<const SessionCookies>& cookies, const std::function<bool()>& mayGoOn,
                         const std::function<void()>& then)
{
    page->devTools(SetCookies, cookies->toSet(), [page, cookies, mayGoOn, then](bool ok, Text)
    {
        if (ok || cookies->isEmpty() || !mayGoOn())
        {
            then();
            return;
        }
        // Edge refuses all of them because of one. Waiting for each answer could take longer than there is time.
        const auto missing = std::make_shared<std::size_t>(cookies->count() + (cookies->hasOurs() ? 1 : 0));
        const auto done = [missing, then](bool, Text) { if (--*missing == 0) { then(); } };
        for (std::size_t index = 0; index < cookies->count(); ++index) { page->devTools(SetCookies, cookies->toSet(index), done); }
        if (cookies->hasOurs()) { page->devTools(SetCookies, SessionCookies::ours().toSet(), done); }
    });
}

bool ProfileKeeper::isFresh(const QString& name, const void* browser) const
{
    const Profile& profile = m_profiles.at(name);
    return profile.keptAt && profile.keptFrom == browser && m_world.now() - *profile.keptAt <= FreshMs;
}

void ProfileKeeper::drop(const QString& name)
{
    m_vault.drop(name);
    m_profiles[name].keptAt.reset();
}

/** In which browser this page is, if what it has is for the next one. */
std::optional<const void*> ProfileKeeper::browserOf(const QString& name, const KeptPage* page) const
{
    const Profile& profile = m_profiles.at(name);
    if (const auto& opening = profile.opening; opening && opening->page.get() == page)
    {
        return opening->isForgotten ? std::nullopt : std::optional(opening->browser);
    }
    const auto found = std::ranges::find_if(profile.pages, [page](const Page& one) { return one.page.get() == page; });
    return found == profile.pages.end() || found->isForgotten || found->lost ? std::nullopt : std::optional(found->browser);
}

void ProfileKeeper::keep(const QString& name, const void* browser, const SessionCookies& cookies)
{
    m_vault.put(name, cookies);
    m_profiles[name].keptFrom = browser;
    m_profiles[name].keptAt = m_world.now();
}

/** Into the vault. */
void ProfileKeeper::read(const QString& name, KeptPage* page, const std::function<void(bool ok)>& then, int given)
{
    page->devTools(ReadCookies, NoParameters, [this, name, page, then, given, askedAt = m_world.now()](bool ok, Text answer)
    {
        const auto cookies = ok ? SessionCookies::from(answer) : std::nullopt;
        const auto browser = browserOf(name, page);
        if (!cookies || !browser) { then(false); }
        else if (cookies->hasOurs())
        {
            HUB_NOTE(name) << cookies->count() << "session cookies are there";
            keep(name, *browser, *cookies);
            then(true);
        }
        else if (given >= MaxGivesBack) { then(true); }     // What is in the vault is as good as it gets.
        // They were being put back already. Twice could be over what a site has set in between.
        else if (m_profiles[name].gaveAt >= askedAt) { read(name, page, then, given); }
        // Edge has just dropped them, or has never had ours. The page may close after this, and its site has gone on meanwhile.
        else { giveBack(name, page, *browser, *cookies, [this, name, page, then, given] { read(name, page, then, given + 1); }); }
    });
}

/** Shows no cookie but ours, so it costs next to nothing. */
void ProfileKeeper::lookAfter(const QString& name, KeptPage* page, const std::function<void()>& then)
{
    page->devTools(FindCookies, SessionCookies::toFindOurs(), [this, name, page, then](bool ok, Text answer)
    {
        const auto found = ok ? SessionCookies::from(answer) : std::nullopt;
        if (!found || found->hasOurs()) { then(); }
        else { read(name, page, [then](bool) { then(); }); }
    });
}

/** Only what is missing. Whatever is there `now` is newer, so there is nothing to compare either. */
void ProfileKeeper::giveBack(const QString& name, KeptPage* page, const void* browser, const SessionCookies& now, const std::function<void()>& then)
{
    const auto before = isFresh(name, browser) ? m_vault.get(name) : std::nullopt;
    // Ours in one breath with them: were it set later, Edge could drop them in between, and nobody would notice.
    const auto missing = std::make_shared<SessionCookies>(before ? before->missingIn(now) : SessionCookies());
    missing->add(SessionCookies::ours());
    m_profiles[name].gaveAt = m_world.now();
    HUB_NOTE(name) << "Edge has dropped the session cookies," << now.count() << "are there," << missing->count() << "go back";
    SessionCookies all = now;
    all.add(*missing);
    keep(name, browser, all);
    give(page, missing, [this, name, page] { return browserOf(name, page).has_value(); }, then);
}

/** One that answers for all of them. Rather not one that is going, and least of all one whose process has crashed. */
std::shared_ptr<KeptPage> ProfileKeeper::anyPage(const QString& name, const void* browser) const
{
    std::shared_ptr<KeptPage> best;
    for (const State state : { State::Crashed, State::Reading, State::Leaving, State::InUse })
    {
        for (const Page& page : m_profiles.at(name).pages)
        {
            const bool isOne = page.state == state && page.purpose == Purpose::Page && page.browser == browser;
            if (isOne && !page.lost && !page.isForgotten) { best = page.page; }
        }
    }
    return best;
}

void ProfileKeeper::lookAfterOthers(const QString& name, const void* browser)
{
    if (const auto page = anyPage(name, browser)) { lookAfter(name, page.get(), [] {}); }
}

/** Should Edge take its time to drop them. */
void ProfileKeeper::lookAgain(const QString& name, const void* browser)
{
    for (const int ms : { LookSoonMs, LookAgainMs }) { later(ms, [this, name, browser] { lookAfterOthers(name, browser); }); }
}

// ------------------------------------------------------------------------------------------------------- written in good time

void ProfileKeeper::write(const QString& name, std::function<void()> done)
{
    // One page for each browser: while Edge is exchanged there may be two of them.
    std::map<const void*, std::shared_ptr<KeptPage>> writers;
    const Profile& profile = m_profiles[name];
    for (const Page& page : profile.pages) { if (!page.lost) { writers.emplace(page.browser, page.page); } }
    // The old ones may have gone already.
    if (const auto& opening = profile.opening; opening && opening->stage == Stage::Changing) { writers.emplace(opening->browser, opening->page); }
    if (writers.empty())
    {
        done();
        return;
    }
    const auto missing = std::make_shared<std::size_t>(writers.size());
    for (const auto& writer : writers)
    {
        writer.second->devTools(WriteCookies, WriteParameters, [done, missing](bool, Text) { if (--*missing == 0) { done(); } });
    }
}

void ProfileKeeper::writeAll(std::function<void()> done)
{
    struct Round
    {
        std::size_t missing = 1;                            // One for this function, so that nothing ends before it does.
        std::function<void()> done;
    };
    const auto round = std::make_shared<Round>();
    round->done = std::move(done);
    const auto finish = [round] { if (const auto run = std::exchange(round->done, nullptr)) { run(); } };
    const auto oneLess = [round, finish] { if (--round->missing == 0) { finish(); } };

    QStringList names;
    for (const auto& item : m_profiles) { names.append(item.first); }
    for (const QString& name : std::as_const(names))
    {
        ++round->missing;
        write(name, oneLess);
        copy(name);                                         // The browser may not outlast the standby.
    }
    const qint64 now = m_world.now();
    const bool isTooSlow = m_slowSince && now - *m_slowSince < WriteAgainMs;
    if (isTooSlow) { finish(); }
    else if (round->missing > 1)
    {
        later(WriteMs, [this, round, finish]
        {
            if (!round->done) { return; }
            m_slowSince = m_world.now();
            finish();
        });
    }
    oneLess();
}

void ProfileKeeper::signInLeft(const QString& profile)
{
    const quint64 turn = ++m_last;
    m_profiles[profile].signIn = turn;
    later(SignedInMs, [this, profile, turn]
    {
        if (m_profiles[profile].signIn != turn) { return; }
        write(profile, [] {});
        copy(profile);
    });
}

} // namespace hub
