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
    names.removeIf([this](const QString& name) { const SealedProfile& one = at(name)->sealed; return one.isSealed() && !one.isReadable(); });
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
        if (!one.sealed.isReadable()) { return {}; }
        if (isPaused) { return { Outcome::NotNow }; }
        if (isElsewhere) { return { Outcome::Failed, 0, u"the browser keeps it in another folder"_s }; }
        if (one.sealed.isInTheClear() && one.sealed.isSlow()) { return { Outcome::TooLarge }; }
        StoreResult result = one.sealed.putAway(goOn);
        for (int n = 0; n < MostPauses && goOn() && result.isRestLeft; ++n)
        {
            std::this_thread::sleep_for(Pause);
            result.isRestLeft = one.sealed.clearAway(goOn) > 0;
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

void SealedProfiles::found(const QString& profile, const QString& folder)
{
    const QString name = QFileInfo(QDir::fromNativeSeparators(folder)).fileName();
    if (name.compare(m_places.prefix + profile, Qt::CaseInsensitive) == 0 || m_elsewhere.contains(profile)) { return; }
    m_elsewhere.insert(profile);
    qCWarning(signIns).noquote() << profile << "is in another folder than expected and stays in the clear:" << name;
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
    if (task == Task::Forget && result.outcome == Outcome::Done) { m_forgotten.insert(profile); }
    if (task == Task::GetBack) { m_forgotten.remove(profile); }
    if (task == Task::Settle || task == Task::GoBack) { return; }

    const State before = m_state;
    m_state.inUse.removeAll(profile);                       // Whoever gets it back uses it himself.
    if (task != Task::PutAway) { m_state.unreadable.removeAll(profile); }
    if (task == Task::GetBack)
    {
        if (result.outcome == Outcome::Damaged || result.outcome == Outcome::NoKey) { m_state.unreadable.append(profile); }
        if (m_state != before) { emit changed(); }
        return;
    }
    m_state.onlyAtEnd.removeAll(profile);
    m_state.failed.removeAll(profile);
    m_needed.remove(profile);
    if (result.outcome == Outcome::TooLarge) { m_state.onlyAtEnd.append(profile); }
    // Without a reason: paused.
    if ((result.outcome == Outcome::NotNow && !result.why.isEmpty()) || result.isRestLeft) { m_state.inUse.append(profile); }
    if (task == Task::PutAway && result.outcome == Outcome::Failed)
    {
        m_state.failed.append(profile);
        qCWarning(signIns).noquote() << profile << "is not encrypted:" << result.why;
    }
    if (result.outcome == Outcome::NoRoom) { m_needed.insert(profile, result.needed); }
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
    QStringList elsewhere;
    if (!m_keys.empty() && !m_isPaused)
    {
        for (const QString& name : everyName(m_places)) { if (!m_forgotten.contains(name) && !m_elsewhere.contains(name)) { all.emplace_back(name, at(name)); } }
        elsewhere = QSet<QString>(m_elsewhere).subtract(m_forgotten).values();
    }
    m_slow.start([this, all = std::move(all), elsewhere, until = std::chrono::steady_clock::now() + within, done = std::move(done)]
    {
        putAllAway(all, elsewhere, until);
        QMetaObject::invokeMethod(this, [done] { done(); }, Qt::QueuedConnection);
    });
}

/** The browser may still be ending, and lets go of one profile after the other. */
void SealedProfiles::putAllAway(const std::vector<std::pair<QString, std::shared_ptr<One>>>& all, const QStringList& elsewhere,
                                std::chrono::steady_clock::time_point until) const
{
    using Outcome = StoreResult::Outcome;
    using Clock = std::chrono::steady_clock;
    struct Left
    {
        QString name;
        std::shared_ptr<One> one;
        std::uint64_t bytes = 0;
    };
    const auto goOn = [&] { return !m_isStopped && Clock::now() < until; };
    std::vector<Left> left;
    for (const auto& [name, one] : all)
    {
        const std::lock_guard turn(one->turn);
        makeTidy(*one);                                     // What was being encrypted when somebody ended the program lies in `.rest`, and in the clear.
        if (one->sealed.isReadable()) { left.push_back({ name, one, one->sealed.bytes() }); }
    }
    if (left.empty() && elsewhere.isEmpty()) { return; }
    std::ranges::sort(left, {}, &Left::bytes);
    // Before the first one: this program may be ended at any moment, and the PC may go off.
    const QString list = m_places.vault + u'/' + LeftName;
    QByteArray names;
    for (const Left& one : left) { names += one.name.toUtf8() + '\n'; }
    for (const QString& name : elsewhere) { names += name.toUtf8() + Elsewhere.data() + '\n'; }
    if (!writePrivateFile(list, names)) { qCWarning(signIns).noquote() << LeftName << "can't be written: the next start will not say what stayed in the clear"; }

    bool isAnyInTheClear = !elsewhere.isEmpty();
    const auto patience = std::chrono::milliseconds(m_times.giveUpAfterMs);
    for (auto giveUpAt = Clock::now() + patience; !left.empty() && goOn() && Clock::now() < giveUpAt;)
    {
        const std::size_t before = left.size();
        std::erase_if(left, [&](const Left& next)
        {
            if (!goOn()) { return false; }
            const std::lock_guard turn(next.one->turn);
            const StoreResult result = next.one->sealed.putAway(goOn);
            if (result.outcome == Outcome::NotNow || result.isRestLeft) { return false; }
            // Nobody sees the settings any more, so the log has to say it.
            if (result.outcome != Outcome::Done)
            {
                qCWarning(signIns).noquote() << next.name << "is not encrypted:" << wordFor(result.outcome) << result.why;
                isAnyInTheClear = true;
            }
            return true;
        });
        if (left.size() < before) { giveUpAt = Clock::now() + patience; }
        if (!left.empty() && goOn()) { std::this_thread::sleep_for(Pause); }
    }
    // Whoever starts the program again at once knows that there was no time for it.
    if (m_isStopped || (left.empty() && !isAnyInTheClear)) { deletePrivateFile(list); return; }
    for (const Left& one : left) { qCWarning(signIns).noquote() << one.name << "is not encrypted: somebody has it open, or there was no time"; }
}

QStringList SealedProfiles::leftAtEnd(const Places& places)
{
    const QString list = places.vault + u'/' + LeftName;
    SecretBytes text;
    if (readPrivateFile(list, LongestList, text) != FileReading::Ok) { return {}; }
    deletePrivateFile(list);
    QStringList left;
    for (QString& name : QString::fromUtf8(text.data(), qsizetype(text.size())).split(u'\n', Qt::SkipEmptyParts))
    {
        const bool isElsewhere = name.endsWith(Elsewhere);
        if (isElsewhere) { name.chop(Elsewhere.size()); }
        // It may have been done all the same.
        if (isName(name) && (isElsewhere || SealedProfile(placesOf(places, name), {}).isReadable())) { left.append(name); }
    }
    return left;
}

} // namespace hub
