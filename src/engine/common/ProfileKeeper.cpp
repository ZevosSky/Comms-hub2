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

/** After a page that nobody used. Edge may not have opened the file yet, and must not find us at it. */
constexpr int UnusedMs = 500;
/** Before each new try. Nothing says what kept Edge from the file, so it gets more time every time. */
constexpr std::array<int, ProfileKeeper::MaxTries> TryPausesMs { 250, 1'000, 2'000 };
constexpr qint64 MaxMarksBytes = 64 * 1024;

/**
 * Those of the page's own profile. Storage.getCookies and Storage.setCookies look alike, but from a page they always mean the
 * default profile of the browser, and say nothing about it: the list is empty, and what is set ends up there.
 */
constexpr auto ReadCookies = u"Network.getAllCookies";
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

/** Takes the first of these pages out of the list and closes it. */
template <class Pages, class Which>
bool closeFirst(Pages& pages, Which which)
{
    const auto found = std::ranges::find_if(pages, which);
    if (found == pages.end()) { return false; }
    const auto page = std::move(found->page);
    pages.erase(found);
    page->close();
    return true;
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

ProfileKeeper::ProfileKeeper(World world) : m_world(std::move(world)), m_marks(m_world.marksFile), m_vault(m_world.cipher)
{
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

void ProfileKeeper::later(int ms, std::function<void()> then) const
{
    m_world.after(ms, [alive = std::weak_ptr<int>(m_alive), then = std::move(then)] { if (!alive.expired()) { then(); } });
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
        if (page->lost || !isLast || page->purpose == Purpose::Erasing)
        {
            closeFirst(profile.pages, [id](const Page& one) { return one.id == id; });
        }
        else
        {
            const bool waits = end == End::Crashed && profile.keepsSession;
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
    m_vault.drop(profile);
    Profile& known = m_profiles[profile];
    known.keepsSession = false;
    for (Page& page : known.pages) { if (page.state != State::InUse) { page.state = State::Leaving; } }
    settleSoon(profile);
}

void ProfileKeeper::emptied(const QString& profile)
{
    m_marks.remove(profile);
    m_vault.drop(profile);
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
            while (closeFirst(known.pages, [](const Page& page) { return page.lost && page.state != State::InUse; })) {}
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
    if (profile.wishes.empty() || isErased)
    {
        profile.opening.reset();
        return;
    }
    const Wish& wish = profile.wishes.front().wish;
    if (!profile.opening) { profile.opening = Opening(); }  // Clang takes no emplace() here.
    Opening& opening = *profile.opening;
    opening.browser = wish.browser;
    // Edge may still open the file for one that was given up. The two share the profile, so there is nothing to wait for.
    if (!mayStillCome && !hasPage(name, wish.browser) && !passesGate(name, profile, opening)) { return; }

    opening.stage = Stage::Creating;
    opening.askedFor = profile.wishes.front().id;
    opening.askedAt = m_world.now();
    const quint64 step = nextStep(opening);
    const auto create = wish.create;
    create([this, alive = std::weak_ptr<int>(m_alive), name, browser = opening.browser, step](long result, const std::shared_ptr<KeptPage>& page)
    {
        if (!alive.expired()) { created(name, browser, step, result, page); }
        else if (page) { page->close(); }
    });
}

bool ProfileKeeper::passesGate(const QString& name, Profile& profile, Opening& opening)
{
    const qint64 now = m_world.now();
    // A page of the browser that is being left has it open, and that one must not find us at the file either.
    const bool mayLook = now >= profile.notBefore && std::ranges::all_of(profile.pages, &Page::lost);
    const CookieFile file = mayLook ? m_world.look(name) : CookieFile::Held;
    if (file != CookieFile::Held || opening.waitedHere >= GateMs)
    {
        HUB_NOTE(name) << "cookie file" << wordFor(file) << "after" << opening.waitedHere << "ms, try" << opening.tries + 1;
        return true;
    }
    const qint64 wait = std::min(std::max(profile.notBefore - now, lookAgainMs(opening.waitedHere)), GateMs - opening.waitedHere);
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
        if (page) { page->close(); }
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
    const bool isShared = hasPage(name, opening->browser); // Now, not when it was asked for: the other one may have gone since.
    // New before old. Also those that are being read: the new one shares what they had.
    const auto isWaitingForThis = [browser = opening->browser](const Page& old) { return old.state != State::InUse && old.browser == browser; };
    const bool isWanted = !profile.wishes.empty() && profile.wishes.front().wish.browser == opening->browser;
    while (isWanted && closeFirst(profile.pages, isWaitingForThis)) {}
    if (!current(name, step)) { return; }
    if (isShared || !isWanted) { ready(name); }
    else { knock(name); }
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

void ProfileKeeper::knock(const QString& name)
{
    Opening& opening = *m_profiles[name].opening;
    opening.stage = Stage::Knocking;
    const quint64 step = nextStep(opening);
    later(KnockMs, [this, name, step] { knocked(name, step, std::nullopt); });
    const auto page = opening.page;
    page->findMark([this, name, step](std::optional<bool> found) { knocked(name, step, found); });
}

void ProfileKeeper::knocked(const QString& name, quint64 step, std::optional<bool> found)
{
    Opening* const opening = current(name, step);
    if (!opening) { return; }
    HUB_NOTE(name) << "mark" << (!found ? "not told" : *found ? "found" : "missing") << (m_marks.contains(name) ? "" : "and not expected");
    if (!found.has_value())
    {
        restore(name);
        return;
    }
    if (*found || !m_marks.contains(name)) // Not expected: a new profile, or one from before there were marks.
    {
        mark(name);
        restore(name);
        return;
    }
    // It is gone. So is everything else if the file was not opened. If anything is there, it was, and only our cookie is
    // missing, such as after a browser that was killed.
    const quint64 next = nextStep(*opening);
    later(KnockMs, [this, name, next] { judged(name, next, true); });
    const auto page = opening->page;
    page->devTools(ReadCookies, NoParameters,
                   [this, name, next](bool ok, Text answer) { judged(name, next, !ok || SessionCookies::hasLasting(answer)); });
}

void ProfileKeeper::judged(const QString& name, quint64 step, bool isOpen)
{
    Opening* const opening = current(name, step);
    if (!opening) { return; }
    HUB_NOTE(name) << (isOpen ? "has other lasting cookies" : "has no lasting cookies") << "after" << opening->waited << "ms at the gate";
    if (isOpen || opening->tries >= MaxTries || opening->waited >= RetryUntilMs)
    {
        mark(name);
        restore(name);
        return;
    }
    m_profiles[name].notBefore = m_world.now() + TryPausesMs.at(static_cast<std::size_t>(opening->tries));
    ++opening->tries;
    opening->stage = Stage::Gate;
    opening->waitedHere = 0;
    nextStep(*opening);
    std::exchange(opening->page, nullptr)->close();
    serve(name);
}

void ProfileKeeper::mark(const QString& name)
{
    const Profile& profile = m_profiles[name];
    if (!profile.wishes.empty() && profile.wishes.front().wish.purpose == Purpose::Erasing) { return; }
    const auto page = profile.opening->page;
    page->setMark();
    if (m_marks.contains(name)) { return; }
    // It is expected only from when Edge has shown it and has written it. So a browser that is killed now costs the next
    // start nothing, nor does one that refuses such a cookie. The page is held by nobody here: closed, it answers no more.
    page->findMark([this, name, asked = page.get()](std::optional<bool> found)
    {
        if (!found.value_or(false)) { return; }
        asked->devTools(WriteCookies, WriteParameters, [this, name](bool ok, Text) { if (ok) { m_marks.add(name); } });
    });
}

void ProfileKeeper::restore(const QString& name)
{
    const Profile& profile = m_profiles[name];
    const bool isPage = !profile.wishes.empty() && profile.wishes.front().wish.purpose == Purpose::Page;
    std::optional<SessionCookies> kept = isPage ? m_vault.get(name) : std::nullopt;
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
    page->devTools(SetCookies, cookies->toSet(), [this, name, step, cookies](bool ok, Text)
    {
        // Edge refuses all of them because of one.
        if (ok) { compare(name, step, cookies); }
        else { restoreEach(name, step, cookies); }
    });
}

/** All at once, for waiting for each answer could take longer than there is time. */
void ProfileKeeper::restoreEach(const QString& name, quint64 step, const std::shared_ptr<const SessionCookies>& cookies)
{
    const Opening* const opening = current(name, step);
    if (!opening) { return; }
    const auto page = opening->page;
    const auto missing = std::make_shared<std::size_t>(cookies->count());
    for (std::size_t index = 0; index < cookies->count(); ++index)
    {
        page->devTools(SetCookies, cookies->toSet(index),
                       [this, name, step, cookies, missing](bool, Text) { if (--*missing == 0) { compare(name, step, cookies); } });
    }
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

/** The page is as it should be. */
void ProfileKeeper::ready(const QString& name)
{
    Profile& profile = m_profiles[name];
    const Opening opened = *std::exchange(profile.opening, std::nullopt);
    if (profile.wishes.empty() || profile.wishes.front().wish.browser != opened.browser)
    {
        // Nobody waits for it any more.
        profile.notBefore = m_world.now() + UnusedMs;
        opened.page->close();
        settle(name);
        return;
    }
    Named first = std::move(profile.wishes.front());
    profile.wishes.pop_front();
    HUB_NOTE(name) << "handed to" << first.id;
    profile.pages.push_back({ first.id, opened.page, opened.browser, first.wish.purpose });
    if (first.wish.purpose == Purpose::Page)
    {
        m_vault.drop(name);
        profile.keepsSession = true;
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
    const auto mayGo = [&profile](const Page& page)
    {
        return page.state == State::Leaving
            && std::ranges::none_of(profile.wishes, [&page](const Named& one) { return one.wish.browser == page.browser; });
    };
    while (!profile.keepsSession && closeFirst(profile.pages, mayGo)) {}
    serve(name);
    const auto last = std::ranges::find_if(profile.pages, mayGo);
    if (last == profile.pages.end()) { return; }

    last->state = State::Reading;
    last->reading = ++m_last;
    m_vault.drop(name); // The page may have been read before, and has run since.
    const auto page = last->page;
    const quint64 reading = last->reading;
    later(ReadMs, [this, name, reading] { haveRead(name, reading, false, {}); });
    page->devTools(ReadCookies, NoParameters, [this, name, reading](bool ok, Text answer) { haveRead(name, reading, ok, answer); });
}

void ProfileKeeper::haveRead(const QString& name, quint64 reading, bool ok, std::u16string_view answer)
{
    Profile& profile = m_profiles[name];
    const auto isThis = [reading](const Page& page) { return page.reading == reading && page.state == State::Reading; };
    const auto page = std::ranges::find_if(profile.pages, isThis);
    if (page == profile.pages.end()) { return; }
    if (ok)
    {
        if (const auto cookies = SessionCookies::from(answer)) { m_vault.put(name, *cookies); }
    }
    HUB_NOTE(name) << (ok ? "read" : "not read") << (ok && SessionCookies::hasLasting(answer) ? "with" : "without") << "lasting cookies";
    // Somebody may have come meanwhile. Then it stays until the new page is there.
    const bool isAwaited = std::ranges::any_of(profile.wishes, [&](const Named& one) { return one.wish.browser == page->browser; });
    if (isAwaited) { page->state = State::Leaving; }
    else { closeFirst(profile.pages, isThis); }
    settle(name);
}

// ------------------------------------------------------------------------------------------------------- written in good time

void ProfileKeeper::write(const QString& name, std::function<void()> done)
{
    const Profile& profile = m_profiles[name];
    const auto page = std::ranges::find(profile.pages, false, &Page::lost);
    if (page == profile.pages.end())
    {
        done();
        return;
    }
    const auto held = page->page;
    held->devTools(WriteCookies, WriteParameters, [done = std::move(done)](bool, Text) { done(); });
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
    later(SignedInMs, [this, profile, turn] { if (m_profiles[profile].signIn == turn) { write(profile, [] {}); } });
}

} // namespace hub
