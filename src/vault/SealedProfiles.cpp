/**
 * @file SealedProfiles.cpp
 * @brief See SealedProfiles.h.
 */
#include "vault/SealedProfiles.h"

#include "vault/PrivateFile.h"

#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QRegularExpression>

#include <algorithm>
#include <filesystem>
#include <system_error>
#include <thread>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** As for ProfileKeeper: names and numbers, never what is in a profile. */
Q_LOGGING_CATEGORY(signIns, "hub.signins", QtInfoMsg)

constexpr int QuickThreads = 2;                             ///< Each getBack() has eight of its own.
constexpr auto Pause = std::chrono::milliseconds(100);
constexpr int MostPauses = 30;                              ///< For a virus scanner that reads what is to be deleted.
constexpr auto LongPause = std::chrono::seconds(2);         ///< In end(), after one was written for nothing. The next one is twice that.
constexpr QLatin1StringView LeftName { "not-encrypted" };   ///< In the vault's folder, see leftAtEnd(). VaultFiles::hasData() knows it as well.
constexpr QLatin1StringView Elsewhere { " elsewhere" };     ///< In that file, behind the name of one that the browser keeps where we do not look.
constexpr qsizetype LongestList = 1024 * 1024;

const char* wordFor(ProfileStore::Task task)
{
    using Task = ProfileStore::Task;
    switch (task)
    {
    case Task::GetBack: return "got back:";
    case Task::PutAway: return "put away:";
    case Task::Settle: return "settled:";
    case Task::GoBack: return "went back:";
    case Task::Forget: return "forgotten:";
    }
    return "";
}

const char* wordFor(StoreResult::Outcome outcome)
{
    using Outcome = StoreResult::Outcome;
    switch (outcome)
    {
    case Outcome::Done: return "done";
    case Outcome::NotNow: return "not now";
    case Outcome::Stopped: return "stopped";
    case Outcome::NoRoom: return "no room";
    case Outcome::Damaged: return "damaged";
    case Outcome::NoKey: return "no key";
    case Outcome::Failed: return "failed";
    case Outcome::TooLarge: return "too large";
    }
    return "";
}

/** In the file of what is left. */
QByteArray linesFor(const QStringList& elsewhere)
{
    QByteArray lines;
    for (const QString& name : elsewhere) { lines += name.toUtf8() + Elsewhere.data() + '\n'; }
    return lines;
}

/** Into the list or out of it. Who is in it keeps his place, or two of them would change places at every try, and all that shows them. */
bool put(QStringList& names, const QString& name, bool isIn)
{
    if (names.contains(name) == isIn) { return false; }
    if (isIn) { names.append(name); } else { names.removeAll(name); }
    return true;
}

} // namespace

SealedProfiles::SealedProfiles(Places places, MasterKeys keys, Times times, QObject* parent)
    : QObject(parent), m_places(std::move(places)), m_keys(std::move(keys)), m_times(times)
{
    m_quick.setMaxThreadCount(QuickThreads);
    m_slow.setMaxThreadCount(1);
}

SealedProfiles::~SealedProfiles()
{
    m_isStopped = true;
    m_isOver = true;
    m_slow.clear();
    m_quick.waitForDone();
    m_slow.waitForDone();
}

bool SealedProfiles::isName(const QString& profile)
{
    static const QRegularExpression ours(u"\\A(?:app-[a-z0-9_-]{1,50}|id\\.[0-9a-f]{50})\\z"_s);
    return ours.match(profile).hasMatch();
}

std::shared_ptr<SealedProfiles::One> SealedProfiles::at(const QString& profile) const
{
    std::shared_ptr<One>& one = m_all[profile];
    if (!one)
    {
        one = std::make_shared<One>(placesOf(m_places, profile), m_keys);
        one->sealed.reached = reached;
    }
    return one;
}

SealedProfile::Places SealedProfiles::placesOf(const Places& places, const QString& profile)
{
    return { places.profiles + u'/' + places.prefix + profile, places.vault + u'/' + profile };
}

/** Of which there is anything, wherever it is. */
QStringList SealedProfiles::everyName(const Places& places)
{
    QSet<QString> names;
    const auto lookInTheVault = [&]
    {
        const QStringList kept = QDir(places.vault).entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
        for (const QString& name : kept) { names.insert(name.section(u'.', 0, -2)); }
    };
    // Twice: a worker may be moving one from here to there at this moment, or back.
    lookInTheVault();
    const QStringList folders = QDir(places.profiles).entryList({ places.prefix + u'*' }, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& folder : folders) { names.insert(folder.sliced(places.prefix.size())); }
    lookInTheVault();
    names.removeIf([](const QString& name) { return !isName(name); });
    QStringList sorted(names.cbegin(), names.cend());
    sorted.sort();
    return sorted;
}

QStringList SealedProfiles::inTheClear() const
{
    QStringList names = everyName(m_places);
    names.removeIf([this](const QString& name) { return at(name)->sealed.isSealed() && !at(name)->sealed.isUntidy(); });
    // Of one that was left at the end tidy() may have deleted the rest by now. Only its next Done takes that word back, so somebody has to ask.
    for (const QString& name : m_state.leftAtEnd) { put(names, name, true); }
    return names;
}

void SealedProfiles::makeTidy(One& one)
{
    if (one.isTidy) { return; }
    one.sealed.tidy();
    one.isTidy = true;
}

void SealedProfiles::tidy()
{
    for (const QString& name : everyName(m_places))
    {
        m_slow.start([this, one = at(name)]
        {
            const std::lock_guard turn(one->turn);
            if (!m_isOver) { makeTidy(*one); }
        }, -1);
    }
}

void SealedProfiles::start(QThreadPool& pool, int priority, const QString& profile, Work work, Answer answer)
{
    pool.start([this, one = at(profile), work = std::move(work), answer = std::move(answer)]
    {
        StoreResult result;
        {
            const std::lock_guard turn(one->turn);
            makeTidy(*one);
            result = work(*one);
        }
        QMetaObject::invokeMethod(this, [answer, result] { answer(result); }, Qt::QueuedConnection);
    }, priority);
}

void SealedProfiles::run(Task task, const QString& profile, Answer answer)
{
    if (task == Task::PutAway)
    {
        m_waiting.push_back({ profile, std::move(answer) });
        // Never an answer from inside the call.
        QMetaObject::invokeMethod(this, &SealedProfiles::putNext, Qt::QueuedConnection);
        return;
    }
    const Work work = [task](One& one) -> StoreResult
    {
        using Outcome = StoreResult::Outcome;
        switch (task)
        {
        case Task::GetBack: return one.sealed.getBack();
        case Task::Settle: one.sealed.settle(); return {};
        case Task::GoBack: return { one.sealed.goBack() };
        case Task::Forget: return { one.sealed.forget() ? Outcome::Done : Outcome::Failed };
        case Task::PutAway: break;
        }
        return { Outcome::Failed };
    };
    // Nobody waits for the third kind, but it is quick, and the profile is not to stand in a line with others.
    const int priority = task == Task::GetBack ? 1 : task == Task::Settle ? -1 : 0;
    start(m_quick, priority, profile, work, [this, task, profile, answer = std::move(answer)](const StoreResult& result)
    {
        note(profile, task, result);
        answer(result);
    });
}

void SealedProfiles::putNext()
{
    if (!m_putting.isEmpty() || m_waiting.empty() || m_isStopped) { return; }
    const Waiting next = std::move(m_waiting.front());
    m_waiting.pop_front();
    m_putting = next.profile;
    at(next.profile)->isWanted = false;
    const auto put = [this, isElsewhere = m_elsewhere.contains(next.profile), isPaused = m_isPaused](One& one) -> StoreResult
    {
        using Outcome = StoreResult::Outcome;
        const auto goOn = [&] { return !one.isWanted && !m_isStopped; };
        if (!goOn()) { return { Outcome::Stopped }; }
        // Before anybody looks: there may be nothing in the folder that we know.
        if (isElsewhere) { return { Outcome::Failed, 0, u"the browser keeps it in another folder"_s }; }
        if (!one.sealed.isUntidy()) { return {}; }
        if (isPaused) { return { Outcome::NotNow }; }
        if (one.sealed.isInTheClear() && one.sealed.isSlow()) { return { Outcome::TooLarge }; }
        StoreResult result = one.sealed.putAway(goOn);
        for (int n = 0; n < MostPauses && goOn() && result.isRestLeft; ++n)
        {
            std::this_thread::sleep_for(Pause);
            result.isRestLeft = one.sealed.clearAway(goOn);
        }
        return result;
    };
    start(m_slow, 0, next.profile, put, [this, next](const StoreResult& result)
    {
        m_putting.clear();
        note(next.profile, Task::PutAway, result);
        next.answer(result);
        putNext();
    });
}

void SealedProfiles::stop(const QString& profile)
{
    const auto waiting = std::ranges::find(m_waiting, profile, &Waiting::profile);
    if (waiting != m_waiting.end())
    {
        QMetaObject::invokeMethod(this, [answer = std::move(waiting->answer)] { answer({ StoreResult::Outcome::Stopped }); }, Qt::QueuedConnection);
        m_waiting.erase(waiting);
    }
    else if (m_putting == profile) { at(profile)->isWanted = true; }
}

bool SealedProfiles::canGoBack(const QString& profile) const
{
    const SealedProfile& sealed = at(profile)->sealed;
    return sealed.isInTheClear() && !sealed.isSettled();
}

void SealedProfiles::proved(const QString& profile) { at(profile)->sealed.proved(); }

void SealedProfiles::found(const QString& profile, const QString& folder)
{
    const QFileInfo there(QDir::fromNativeSeparators(folder));
    const QString name = there.fileName();
    const QFileInfo expected(placesOf(m_places, profile).folder);
    // Not by the text of the path, which can be written in several ways. But a folder of the same name can lie below another one.
    std::error_code error;
    const bool isAnother = there.exists()
        && (!expected.exists() || (!std::filesystem::equivalent(there.filesystemFilePath(), expected.filesystemFilePath(), error) && !error));
    const bool isElsewhere = isAnother || name.compare(m_places.prefix + profile, Qt::CaseInsensitive) != 0;
    if (isElsewhere && !m_elsewhere.contains(profile))
    {
        m_elsewhere.insert(profile);
        qCWarning(signIns).noquote() << profile << "is in another folder than expected and stays in the clear:" << name;
    }
    // Once it was elsewhere, some of it still is, until the browser has deleted it.
    if (put(m_state.elsewhere, profile, m_elsewhere.contains(profile) && !at(profile)->isForgotten)) { emit changed(); }
}

void SealedProfiles::remember(const LeftBehind& left)
{
    m_state.leftAtEnd = left.names;
    m_state.elsewhere = left.elsewhere;
}

bool SealedProfiles::setAside(const QString& profile)
{
    const auto one = at(profile);
    const std::unique_lock turn(one->turn, std::try_to_lock); // It has just failed, so nothing runs.
    return turn && one->sealed.setAside();
}

/** For the log, and for the settings. */
void SealedProfiles::note(const QString& profile, Task task, const StoreResult& result)
{
    using Outcome = StoreResult::Outcome;
    qCDebug(signIns).noquote() << profile << wordFor(task) << wordFor(result.outcome) << result.why;
    // If it could not be forgotten, a page may get it all the same.
    if (task == Task::Forget || task == Task::GetBack) { at(profile)->isForgotten = task == Task::Forget && result.outcome == Outcome::Done; }
    if (task == Task::Settle || task == Task::GoBack) { return; }

    const State before = m_state;
    const bool isPut = task == Task::PutAway;
    // For now only somebody else has it. Without a reason: paused. Whoever gets it back uses it himself.
    const bool isInUse = task != Task::GetBack && ((result.outcome == Outcome::NotNow && !result.why.isEmpty()) || result.isRestLeft);
    put(m_state.inUse, profile, isInUse);
    if (!isPut)
    {
        const bool isUnreadable = task == Task::GetBack && (result.outcome == Outcome::Damaged || result.outcome == Outcome::NoKey);
        put(m_state.unreadable, profile, isUnreadable);
    }
    if (task != Task::GetBack)
    {
        put(m_state.onlyAtEnd, profile, result.outcome == Outcome::TooLarge);
        const bool isElsewhere = m_elsewhere.contains(profile); // That is told already.
        const bool isNew = put(m_state.failed, profile, isPut && result.outcome == Outcome::Failed && !isElsewhere);
        if (isNew && m_state.failed.contains(profile)) { qCWarning(signIns).noquote() << profile << "is not encrypted:" << result.why; }
        if (result.outcome == Outcome::NoRoom) { m_needed.insert(profile, result.needed); } else { m_needed.remove(profile); }
        if (result.outcome == Outcome::Done && !result.isRestLeft) { put(m_state.leftAtEnd, profile, false); }
        if (at(profile)->isForgotten) { put(m_state.elsewhere, profile, false); }
    }
    m_state.noRoom = m_needed.keys();
    m_state.noRoom.sort();
    m_state.needed = m_needed.isEmpty() ? 0 : *std::ranges::max_element(m_needed);
    if (m_state != before) { emit changed(); }
}

// ------------------------------------------------------------------------------------------------------- without encryption again

std::uint64_t SealedProfiles::neededFor(const Places& places)
{
    std::uint64_t bytes = 0;
    for (const QString& name : everyName(places)) { bytes += SealedProfile(placesOf(places, name), {}).encryptedBytes(); }
    return bytes == 0 ? 0 : bytes + SealedProfile::SpareBytes;
}

std::uint64_t SealedProfiles::missingFor(const Places& places)
{
    const std::uint64_t bytes = neededFor(places);
    const disk::Path there = QFileInfo(QFileInfo::exists(places.profiles) ? places.profiles : places.vault).filesystemFilePath();
    return disk::freeBytes(there) >= bytes ? 0 : bytes;
}

QStringList SealedProfiles::damaged(const Places& places)
{
    QStringList names = everyName(places);
    names.removeIf([&](const QString& name) { return !QFileInfo::exists(places.vault + u'/' + name + ".damaged"_L1); });
    return names;
}

bool SealedProfiles::hasAny(const Places& places)
{
    return std::ranges::any_of(everyName(places), [&](const QString& name) { return SealedProfile(placesOf(places, name), {}).isOnlyHere(); });
}

void SealedProfiles::tidyNow(const Places& places)
{
    for (const QString& name : everyName(places)) { SealedProfile(placesOf(places, name), {}).tidy(); }
}

void SealedProfiles::giveBack(std::function<void(const Given& given)> done)
{
    std::vector<std::pair<QString, std::shared_ptr<One>>> all;
    for (const QString& name : everyName(m_places)) { all.emplace_back(name, at(name)); }
    m_slow.start([this, all = std::move(all), done = std::move(done)]
    {
        const Given given = giveAllBack(all);
        QMetaObject::invokeMethod(this, [done, given] { done(given); }, Qt::QueuedConnection);
    });
}

SealedProfiles::Given SealedProfiles::giveAllBack(const std::vector<std::pair<QString, std::shared_ptr<One>>>& all) const
{
    using Outcome = StoreResult::Outcome;
    if (const std::uint64_t needed = missingFor(m_places); needed > 0) { return { {}, { Outcome::NoRoom, needed } }; }
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_times.edgeTakesMs); // For all of them together.
    for (const auto& [name, one] : all)
    {
        const std::lock_guard turn(one->turn);
        makeTidy(*one);
        StoreResult result = one->sealed.giveBack();
        while (result.outcome == Outcome::NotNow && std::chrono::steady_clock::now() < until && !m_isStopped)
        {
            std::this_thread::sleep_for(Pause);
            result = one->sealed.giveBack();
        }
        if (m_isStopped) { return { {}, { Outcome::Stopped } }; }
        if (result.outcome == Outcome::Done) { continue; }
        qCWarning(signIns).noquote() << name << "can't be decrypted:" << wordFor(result.outcome) << result.why;
        for (const auto& given : all) { given.second->sealed.undoGiveBack(); if (given.second == one) { break; } }
        return { name, result };
    }
    const Given missed = notGiven(m_places);
    if (missed.result.outcome != Outcome::Done)
    {
        qCWarning(signIns).noquote() << "Not everything has been decrypted:" << missed.profile << missed.result.why;
        for (const auto& given : all) { given.second->sealed.undoGiveBack(); }
    }
    return missed;
}

/** After this everything here is deleted. To everyName() a folder that can't be read looks empty, and a file that can't be looked at counts as gone. */
SealedProfiles::Given SealedProfiles::notGiven(const Places& places)
{
    using Outcome = StoreResult::Outcome;
    std::error_code error;
    std::filesystem::directory_iterator entry(QFileInfo(places.vault).filesystemFilePath(), error);
    for (const std::filesystem::directory_iterator end; !error && entry != end; entry.increment(error))
    {
        const QString file = QString::fromStdU16String(entry->path().filename().u16string());
        const QString name = file.section(u'.', 0, -2);
        const bool isProfile = isName(name) && (file.endsWith(".sealed"_L1) || file.endsWith(".open"_L1));
        if (isProfile && !SealedProfile(placesOf(places, name), {}).isInTheClear()) { return { name, { Outcome::Failed, 0, u"it can't be looked at"_s } }; }
    }
    return error ? Given { {}, { Outcome::Failed, 0, u"the folder can't be read"_s } } : Given {};
}

// ------------------------------------------------------------------------------------------------------------------- at the end

void SealedProfiles::end(std::chrono::milliseconds within, std::function<void()> done)
{
    // Whatever waits for its turn is among them.
    m_waiting.clear();
    std::vector<std::pair<QString, std::shared_ptr<One>>> all;
    for (const QString& name : everyName(m_places))
    {
        if (const auto one = at(name); one->isForgotten || !m_elsewhere.contains(name)) { all.emplace_back(name, one); }
    }
    // Elsewhere are also those whose apps nobody has opened since the last time.
    m_slow.start([this, all = std::move(all), elsewhere = m_state.elsewhere, isPaused = m_isPaused,
                  until = std::chrono::steady_clock::now() + within, done = std::move(done)]
    {
        if (!m_keys.empty()) { putAllAway(all, elsewhere, isPaused, until); }
        QMetaObject::invokeMethod(this, [done] { done(); }, Qt::QueuedConnection);
    });
}

/** The browser may still be ending, and lets go of one profile after the other. */
void SealedProfiles::putAllAway(const std::vector<std::pair<QString, std::shared_ptr<One>>>& all, const QStringList& elsewhere, bool isPaused,
                                std::chrono::steady_clock::time_point until) const
{
    using Outcome = StoreResult::Outcome;
    using Clock = std::chrono::steady_clock;
    struct Left
    {
        QString name;
        std::shared_ptr<One> one;
        std::uint64_t bytes = 0;
        std::chrono::milliseconds pause = LongPause;
        Clock::time_point notBefore {};
    };
    const auto goOn = [&] { return !m_isStopped && Clock::now() < until; };
    const auto isToDo = [](const One& one) { return one.isForgotten ? one.sealed.hasFolder() : one.sealed.isUntidy(); };
    std::vector<Left> left;
    for (const auto& [name, one] : all)
    {
        const std::lock_guard turn(one->turn);
        makeTidy(*one);                                     // What was being encrypted when the program was ended lies in `.rest`, and in the clear.
        if (isToDo(*one)) { left.push_back({ name, one, one->sealed.bytes() }); }
    }
    const QString list = m_places.vault + u'/' + LeftName;
    if (left.empty() && elsewhere.isEmpty()) { deletePrivateFile(list); return; }
    std::ranges::sort(left, {}, &Left::bytes);
    // Before the first one: this program may be ended at any moment, and the PC may go off.
    QByteArray names;
    for (const Left& one : left) { names += one.name.toUtf8() + '\n'; }
    const QByteArray forGood = linesFor(elsewhere);
    if (!writePrivateFile(list, names + forGood)) { qCWarning(signIns).noquote() << LeftName << "can't be written: the next start will not say what stayed in the clear"; }
    if (isPaused) { return; }

    bool isAnyInTheClear = !elsewhere.isEmpty();
    const auto patience = std::chrono::milliseconds(m_times.giveUpAfterMs);
    for (auto giveUpAt = Clock::now() + patience; !left.empty() && goOn() && Clock::now() < giveUpAt;)
    {
        const std::size_t before = left.size();
        std::erase_if(left, [&](Left& next)
        {
            if (!goOn() || Clock::now() < next.notBefore) { return false; }
            const std::lock_guard turn(next.one->turn);
            if (next.one->isForgotten) { return next.one->sealed.erase(); } // The user wants it gone, and no page has had it since.
            const StoreResult result = next.one->sealed.putAway(goOn);
            if (result.hasWritten) { next.notBefore = Clock::now() + std::exchange(next.pause, next.pause * 2); }
            if (result.outcome == Outcome::NotNow || result.outcome == Outcome::Done) { return !next.one->sealed.isUntidy(); }
            // Nobody sees the settings any more, so the log has to say it.
            qCWarning(signIns).noquote() << next.name << "is not encrypted:" << wordFor(result.outcome) << result.why;
            isAnyInTheClear = true;
            return true;
        });
        if (left.size() < before) { giveUpAt = Clock::now() + patience; }
        if (!left.empty() && goOn()) { std::this_thread::sleep_for(Pause); }
    }
    // Whoever starts the program again at once knows that there was no time for it. For what is elsewhere there never is.
    if (m_isStopped && !forGood.isEmpty()) { writePrivateFile(list, forGood); return; }
    if (m_isStopped || (left.empty() && !isAnyInTheClear)) { deletePrivateFile(list); return; }
    for (const Left& one : left)
    {
        if (!one.one->isForgotten && !one.one->sealed.isReadable()) { continue; }
        qCWarning(signIns).noquote() << one.name << "is not encrypted: somebody has it open, or there was no time";
    }
}

SealedProfiles::LeftBehind SealedProfiles::leftAtEnd(const Places& places)
{
    const QString list = places.vault + u'/' + LeftName;
    SecretBytes text;
    if (readPrivateFile(list, LongestList, text) != FileReading::Ok) { return {}; }
    LeftBehind left;
    for (QString& name : QString::fromUtf8(text.data(), qsizetype(text.size())).split(u'\n', Qt::SkipEmptyParts))
    {
        const bool isElsewhere = name.endsWith(Elsewhere);
        if (isElsewhere) { name.chop(Elsewhere.size()); }
        if (!isName(name)) { continue; }
        const SealedProfile one(placesOf(places, name), {});
        if (isElsewhere) { left.elsewhere.append(name); }
        // It may have been done all the same. Of one that was to be deleted anything can be left.
        else if (one.isReadable() || one.hasFolder()) { left.names.append(name); }
    }
    // Not every run ends with end().
    if (left.elsewhere.isEmpty()) { deletePrivateFile(list); } else { writePrivateFile(list, linesFor(left.elsewhere)); }
    return left;
}

} // namespace hub
