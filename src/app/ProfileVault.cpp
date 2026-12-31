/**
 * @file ProfileVault.cpp
 * @brief See ProfileVault.h.
 */
#include "app/ProfileVault.h"

#include "core/ConfigStore.h"
#include "ui/Words.h"

#ifdef Q_OS_LINUX
#include "vault/GiveBack.h"
#include "vault/TakeOver.h"
#endif

#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSocketNotifier>
#include <QThread>

#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

Q_LOGGING_CATEGORY(lcVault, "commshub.vault", QtInfoMsg)

QString nameOf(KeyPlace place)
{
    switch (place)
    {
    case KeyPlace::KeyFile: return u"a file"_s;
    case KeyPlace::KeyFileOnTrial: return u"a file, and on trial in the keyring"_s;
    case KeyPlace::GnomeKeyring: return u"the GNOME keyring"_s;
    case KeyPlace::KWallet: return u"KWallet"_s;
    case KeyPlace::OtherKeyring: return u"the keyring"_s;
    case KeyPlace::Windows: return u"Windows' protection for the account"_s;
    case KeyPlace::Passphrase: return u"your passphrase"_s;
    }
    return {};
}

} // namespace

DiskProtection::Obstacle obstacleOf(VaultMount::Problem problem)
{
    using Problem = VaultMount::Problem;
    using Obstacle = DiskProtection::Obstacle;
    switch (problem)
    {
    case Problem::None: return Obstacle::None;
    case Problem::NoHelper: return Obstacle::NoHelper;
    case Problem::NoFuse: return Obstacle::NoDevice;
    case Problem::NoFusermount: return Obstacle::NoPackage;
    case Problem::Refused: return Obstacle::Refused;
    case Problem::InUse: return Obstacle::StillUsed;
    case Problem::OldKernel: return Obstacle::OldKernel;
    case Problem::BadFolder:
    case Problem::HelperFailed: break;
    }
    return Obstacle::Other;
}

QString ProfileVault::folderOf(const QString& serviceId)
{
#ifdef Q_OS_WIN
    return profileNameFor(profileOf(serviceId));
#else
    return profileFolderOf(serviceId);
#endif
}

ProfileVault::ProfileVault(const QString& plain, VaultPlaces places, VaultMount* mount, QObject* parent)
    : QObject(parent), m_plain(plain), m_places(std::move(places)), m_mount(mount), m_vault(m_places)
{
    m_worker.setMaxThreadCount(1);
    m_looker.setMaxThreadCount(1);
    m_state.stage = VaultState::Stage::Ready;
    VaultFiles(m_places.folder).removeRemains();
#ifdef Q_OS_LINUX
    m_state.inClear = mount ? VaultState::InClear::Off : VaultState::InClear::NotHere;
#elif defined(Q_OS_WIN)
    m_state.inClear = VaultState::InClear::Off;
#endif
    connect(&m_vault, &Vault::opened, this, &ProfileVault::keyCame);
    connect(&m_vault, &Vault::moved, this, [this]
    {
        m_state.key = m_vault.answer();
        m_state.key.keys.clear();
        emit changed();
    });
    connect(&m_vault, &Vault::changed, this, [this](VaultChange result)
    {
        if (result == VaultChange::Done)
        {
            m_state.key = m_vault.answer();
            m_state.key.keys.clear();
            qCInfo(lcVault).noquote() << "The key is now in" << nameOf(m_state.key.place) + u'.';
        }
        emit keyChanged(result);
        emit changed();
    });
    connect(&m_vault, &Vault::kept, this, [this](bool isDone)
    {
        m_isTurningOff = false;
        m_state.key = m_vault.answer();
        m_state.key.keys.clear();
        emit turnedOff(isDone && leave());
    });
    connect(&m_vault, &Vault::asking, this, [this](bool open)
    {
        if (m_state.stage != VaultState::Stage::Opening) { return; }
        m_state.waits = open ? VaultState::Waits::ForUser : VaultState::Waits::ForKey;
        emit changed();
    });
}

ProfileVault::~ProfileVault()
{
    m_stop = true;
    m_worker.clear();
    m_worker.waitForDone();
    m_looker.waitForDone();
}

bool ProfileVault::isThere() const { return isPossible() && VaultFiles(m_places.folder).isThere(); }

QString ProfileVault::reason(VaultMount::Problem problem, const QString& detail)
{
    using Problem = VaultMount::Problem;
    switch (problem)
    {
    case Problem::None: return {};
    case Problem::NoHelper: return u"comms-hub-vault is missing"_s;
    case Problem::NoFuse: return u"there is no /dev/fuse"_s;
    case Problem::NoFusermount: return u"fusermount3 is missing"_s;
    case Problem::Refused: return detail.isEmpty() ? u"fusermount3 has refused"_s : detail;
    case Problem::InUse: return u"another copy still uses it"_s;
    case Problem::BadFolder: return u"the folder can't be used"_s;
    case Problem::OldKernel: return u"the kernel is too old"_s;
    case Problem::HelperFailed: return u"comms-hub-vault has failed"_s;
    }
    return {};
}

void ProfileVault::usePassphrase(const SecretText& passphrase, const SecretText& before) { m_vault.usePassphrase(passphrase, before); }
void ProfileVault::useThisComputer(const SecretText& before) { m_vault.useThisComputer(before); }

QString ProfileVault::problem() const
{
    if (m_state.key.isNewer) { return u"A newer Comms Hub has encrypted it, and only that one can open it. Install it again."_s; }
    switch (m_state.stage)
    {
    case VaultState::Stage::Opening:
    case VaultState::Stage::Ready:
    case VaultState::Stage::NeedsPassphrase: break;         // No problem, only a question.
    case VaultState::Stage::NoKey: return noKey();
    case VaultState::Stage::Damaged:
        return u"Neither %1 nor the copy beside it can be read. If you have a backup, put it back there."_s
            .arg(QDir::toNativeSeparators(m_places.folder + "/vault.json"_L1));
    case VaultState::Stage::NoMount: return words::notOpened(obstacleOf(m_state.mountProblem), m_state.mountDetail);
    }
    return {};
}

QString ProfileVault::noKey() const
{
    const VaultAnswer& key = m_state.key;
    if (key.place == KeyPlace::Windows)
    {
        return u"Windows no longer opens it. That happens on another PC, in another account, or after somebody else has reset your Windows password. "
                "Then you can only start afresh."_s;
    }
    if (key.place == KeyPlace::KeyFile || key.place == KeyPlace::KeyFileOnTrial)
    {
        const QString file = QDir::toNativeSeparators(key.file);
        return key.why == KeyAnswer::Wrong ? u"The key in %1 belongs to other data. If you have a backup of the right one, put it back there."_s.arg(file)
                                           : u"Its key was in %1, and that file can't be read. If you have a backup of it, put it back there."_s.arg(file);
    }
    const QString where = nameOf(key.place);
    if (key.why == KeyAnswer::Refused) { return u"Its key is in %1, which is still locked. Try again and type its password."_s.arg(where); }
    if (key.why == KeyAnswer::NoAnswer)
    {
        return u"Its key is in %1, which does not answer. If you use another desktop now, log in to the old one once and set a passphrase there. "
                "It opens your apps on any desktop."_s.arg(where);
    }
    return u"Its key was in %1, which does not have it any more. If you have reset the keyring and have a backup, put that back."_s.arg(where);
}

void ProfileVault::finish(VaultState::Stage stage, VaultState::InClear inClear)
{
    m_state.stage = stage;
    m_state.inClear = inClear;
    using InClear = VaultState::InClear;
    if (stage == VaultState::Stage::NeedsPassphrase) { qCInfo(lcVault) << "The profiles are encrypted, and wait for the passphrase."; }
    else if (stage != VaultState::Stage::Ready) { qCWarning(lcVault).noquote() << "Your apps' data can't be opened." << problem(); }
    else if (inClear == InClear::No) { qCInfo(lcVault).noquote() << "The profiles are encrypted. The key is in" << nameOf(m_state.key.place) + u'.'; }
    else if (inClear == InClear::NoMount) { qCInfo(lcVault).noquote() << "The profiles are not encrypted:" << reason(m_state.mountProblem, m_state.mountDetail) + u'.'; }
    else if (inClear == InClear::WhileAwake) { qCInfo(lcVault) << "The profiles are encrypted while their apps sleep."; }
    else if (inClear == InClear::NoKeyPlace) { qCInfo(lcVault) << "The profiles are not encrypted: there is no place for a key."; }
    else if (inClear == InClear::NextTime) { qCInfo(lcVault) << "The profiles are not encrypted yet: this version first has to show that it runs."; }
    else if (inClear == InClear::Off && m_state.hasLeft) { qCInfo(lcVault) << "The profiles are not encrypted any more."; }
    // Never from inside open(): the caller may not wait for it yet.
    QMetaObject::invokeMethod(this, &ProfileVault::opened, Qt::QueuedConnection);
}

QString ProfileVault::root() const
{
#ifdef Q_OS_LINUX
    if (m_state.inClear == VaultState::InClear::No) { return m_mount->path(); }
#endif
    return m_plain;
}

QString ProfileVault::rootOf(const QString& folder) const
{
    return m_state.leftInClear.contains(folder) ? m_plain : root();
}

void ProfileVault::keyCame()
{
    m_state.key = m_vault.answer();
    m_state.key.keys.clear();
    if (std::exchange(m_isTurningOn, false))
    {
        const bool isDone = m_vault.answer().state == VaultAnswer::State::Open;
        if (isDone)
        {
            qCInfo(lcVault).noquote() << "From now on the profiles are encrypted. The key is in" << nameOf(m_state.key.place) + u'.';
            m_state.inClear = VaultState::InClear::NextTime;
#ifdef Q_OS_WIN
            makeStore(m_vault.answer().keys);
            m_state.inClear = VaultState::InClear::WhileAwake;
#endif
        }
        m_vault.forgetKeys();
        emit turnedOn(isDone);
        emit changed();
        return;
    }
    switch (m_vault.answer().state)
    {
    case VaultAnswer::State::Open: break;
    case VaultAnswer::State::NotYet:
#ifdef Q_OS_WIN
        makeStore({});                                      // One that was on its way when the program ended needs no key to get back.
        if (m_state.isLeaving && m_mayBegin && giveBack()) { return; }
#else
        if (m_state.isLeaving && m_mayBegin && decide()) { left(true); return; }
#endif
        finish(VaultState::Stage::Ready, VaultState::InClear::NoKeyPlace);
        return;
    case VaultAnswer::State::NeedsPassphrase: finish(VaultState::Stage::NeedsPassphrase, VaultState::InClear::No); return;
    case VaultAnswer::State::NoKey: finish(VaultState::Stage::NoKey, VaultState::InClear::No); return;
    case VaultAnswer::State::Damaged: finish(VaultState::Stage::Damaged, VaultState::InClear::No); return;
    }
#ifdef Q_OS_LINUX
    m_worker.start([this, keys = m_vault.answer().keys, isLeaving = m_state.isLeaving && m_mayBegin]
    {
        VaultMount::Result result = m_mount->start(m_places.folder, keys);
        if (result.problem == VaultMount::Problem::None && isLeaving)
        {
            if (giveBack()) { return; }
            // Its helper has gone meanwhile. All are still encrypted, and the user can go on with them.
            if (!m_mount->isServing()) { result = m_mount->start(m_places.folder, keys); }
        }
        else { GiveBack({ m_plain, {}, {} }, {}).undo(); }  // Copies in the clear, from a time when somebody has ended both of us.
        QStringList waiting;
        QStringList counting;
        if (result.problem == VaultMount::Problem::None)
        {
            const TakeOver look({ m_plain, m_mount->path(), {} }, {});
            waiting = look.waiting();
            for (const QString& folder : std::as_const(waiting)) { if (look.wouldCount(folder)) { counting.append(folder); } }
        }
        QMetaObject::invokeMethod(this, [this, result, waiting, counting]
        {
            if (result.problem == VaultMount::Problem::None) { mounted(waiting, counting); }
            else { withoutMount(result); }
        }, Qt::QueuedConnection);
    });
    m_state.waits = VaultState::Waits::ForMount;
    emit changed();
#elif defined(Q_OS_WIN)
    const SealedProfiles::LeftBehind left = SealedProfiles::leftAtEnd(sealedPlaces());
    makeStore(m_vault.answer().keys);
    m_store->remember(left);
    m_state.leftAtEnd = left.names;
    m_state.elsewhere = left.elsewhere;
    if (!m_state.isLeaving || !m_mayBegin || !giveBack()) { finish(VaultState::Stage::Ready, VaultState::InClear::WhileAwake); }
#endif
    m_vault.forgetKeys();
}

// --------------------------------------------------------------------------------------------------------------- on and off

QString ProfileVault::putAside()
{
    const bool isToEncrypt = isToEncryptAfresh();
#ifdef Q_OS_WIN
    // One that was on its way when the program ended is in there in the clear. It needs no key, and nobody would ever clear it away there.
    SealedProfiles::tidyNow(sealedPlaces());
#endif
    const QString place = putVaultAside(m_places.folder);
    m_isToMake = !place.isEmpty() && isToEncrypt;
    return place;
}

bool ProfileVault::isToEncryptAfresh() const
{
    return m_state.stage != VaultState::Stage::NoMount && VaultFiles(m_places.folder).leaving() == VaultFiles::Leaving::No;
}

void ProfileVault::turnOn()
{
    if (m_state.inClear != VaultState::InClear::Off || !m_mayBegin || m_isTurningOn) { return; }
    m_isTurningOn = true;
    m_vault.makeNew();
}

void ProfileVault::turnOff()
{
    if (m_isTurningOff) { return; }
    const auto answer = [this](bool needsStart) { QMetaObject::invokeMethod(this, [this, needsStart] { emit turnedOff(needsStart); }, Qt::QueuedConnection); };
    if (!m_mayBegin || m_state.inClear == VaultState::InClear::Off || !isPossible()) { answer(false); return; }
#ifdef Q_OS_LINUX
    // Nothing is in it yet, and nobody uses it.
    if (m_state.inClear != VaultState::InClear::No && !VaultFiles(m_places.folder).hasData())
    {
        if (decide()) { left(true); }
        answer(false);
        return;
    }
    if (m_state.inClear == VaultState::InClear::No)
    {
        m_isTurningOff = true;
        m_vault.keepInFile(m_mount->keys());                // Then turnedOff() comes from there.
        return;
    }
#endif
    answer(leave());
}

/** From now on the next start brings all profiles back. False: that could not be written down. */
bool ProfileVault::leave()
{
    if (!VaultFiles(m_places.folder, m_places.reached).setLeaving(VaultFiles::Leaving::Wanted)) { return false; }
    m_state.isLeaving = true;
    if (m_store) { m_store->pause(true); }
    emit changed();
    return true;
}

/** From here on what lies in the clear counts, and the vault is only to be deleted. False: that could not be written down. */
bool ProfileVault::decide()
{
    using Leaving = VaultFiles::Leaving;
    const VaultFiles files(m_places.folder, m_places.reached);
    if (files.setLeaving(Leaving::Decided)) { return true; }
    // The note may be there and not surely on the disk. It counts all the same if it can't be taken back.
    files.setLeaving(Leaving::No);
    return files.leaving() == Leaving::Decided;
}

/** Everything anew but the news for the user: a passphrase may have to be asked for in between. */
void ProfileVault::begin()
{
    VaultState anew;
    anew.notGiven = m_state.notGiven;
    m_state = anew;
}

/** The note goes, and all is as before the user asked for it. */
void ProfileVault::notGivenBack(const VaultState::NotGiven& why)
{
    m_state.notGiven = why;
    m_state.isLeaving = false;
    qCWarning(lcVault).noquote() << "The profiles stay encrypted:" << (why.folder.isEmpty() ? u"all"_s : why.folder) << (why.neededBytes ? u"not enough room"_s : why.why) + u'.';
}

/** `isNews`: the user is to hear of it. */
void ProfileVault::left(bool isNews)
{
    m_state = {};
    m_state.hasLeft = isNews;
    finish(VaultState::Stage::Ready, VaultState::InClear::Off);
    emit changed();
    dissolve();
}

void ProfileVault::goOn()
{
    m_mayBegin = true;
    if (m_store) { m_store->pause(m_state.isLeaving); }
    emit changed();
}

void ProfileVault::setAside(const QString& folder)
{
    if (m_store) { m_store->setAside(folder); }
}

void ProfileVault::end(std::chrono::milliseconds within)
{
    if (!m_store || m_state.isLeaving) { return; }          // The user wants it to stay in the clear, so nobody has to hear of it.
    QEventLoop waiting;
    m_store->end(within, [&waiting] { waiting.quit(); });
    waiting.exec();
}

void ProfileVault::stopEnd()
{
    if (m_store) { m_store->stopEnd(); }
}

#ifdef Q_OS_LINUX

void ProfileVault::open(const SecretText& passphrase)
{
    begin();
    const VaultFiles files(m_places.folder);
    if (!m_mount) { finish(VaultState::Stage::Ready, VaultState::InClear::NotHere); return; }
    if (!files.isThere() && !std::exchange(m_isToMake, false)) { finish(VaultState::Stage::Ready, VaultState::InClear::Off); return; }
    if (files.leaving() == VaultFiles::Leaving::Decided) { finishLeaving(); return; }
    m_state.isLeaving = files.leaving() == VaultFiles::Leaving::Wanted;
    if (!m_mayBegin && !files.hasData()) { finish(VaultState::Stage::Ready, VaultState::InClear::NextTime); return; }
    // Nobody is asked for a key that would be of no use.
    if (const VaultMount::Result result = VaultMount::foreseen(); result.problem != VaultMount::Problem::None) { withoutMount(result); return; }
    m_vault.open(passphrase);
}

void ProfileVault::withoutMount(const VaultMount::Result& result)
{
    m_state.mountProblem = result.problem;
    m_state.mountDetail = result.detail;
    const bool isInUse = VaultFiles(m_places.folder).hasData();
    if (!isInUse && m_state.isLeaving && m_mayBegin && decide()) { left(true); return; }
    finish(isInUse ? VaultState::Stage::NoMount : VaultState::Stage::Ready, isInUse ? VaultState::InClear::No : VaultState::InClear::NoMount);
}

VaultMount::Result ProfileVault::obstacle() const { return VaultMount::foreseen(); }

bool ProfileVault::hasStopped() const { return isMounted() && !m_mount->isServing(); }

void ProfileVault::lookForRoom()
{
    m_looker.start([this, shown = root()]
    {
        const qint64 missing = shown == m_plain ? 0 : GiveBack({ m_plain, shown, m_places.folder + "/profiles"_L1 }, {}).missing();
        QMetaObject::invokeMethod(this, [this, missing] { emit roomFound(missing, {}); }, Qt::QueuedConnection);
    });
}

/** On the worker, while the folder is shown. False: that did not work, and what is encrypted counts as before. */
bool ProfileVault::giveBack()
{
    using Outcome = GiveBack::Result::Outcome;
    QMetaObject::invokeMethod(this, [this] { m_state.waits = VaultState::Waits::ToGiveBack; emit changed(); }, Qt::QueuedConnection);
    GiveBack back({ m_plain, m_mount->path(), m_places.folder + "/profiles"_L1 }, [this] { return !m_stop; });
    back.reached = [this](GiveBack::Step) { if (m_places.reached) { m_places.reached(); } return true; };
    GiveBack::Result result = back.copyAll();
    if (result.outcome == Outcome::Stopped) { return true; } // The program ends, and the next start begins anew.
    if (result.outcome == Outcome::Done && decide() && back.finish())
    {
        m_mount->end();
        QMetaObject::invokeMethod(this, [this] { left(true); }, Qt::QueuedConnection);
        return true;
    }
    if (result.outcome == Outcome::Done) { result = { .outcome = Outcome::Failed, .why = u"the folder can't be written"_s }; }
    else if (!m_mount->isServing()) { result = { .outcome = Outcome::Failed, .why = u"comms-hub-vault has stopped"_s }; } // No profile is to blame.
    const VaultFiles files(m_places.folder, m_places.reached);
    // Before the note goes: whoever is ended in between begins anew. But once it is decided only the copies count, until that is taken back.
    if (files.leaving() != VaultFiles::Leaving::Decided) { back.undo(); }
    files.setLeaving(VaultFiles::Leaving::No);
    if (files.leaving() == VaultFiles::Leaving::Decided)    // This disk takes nothing any more. What is written now, the next start would delete.
    {
        m_mount->end();
        QMetaObject::invokeMethod(this, [this] { withoutMount({ VaultMount::Problem::BadFolder, {} }); }, Qt::QueuedConnection);
        return true;
    }
    back.undo();
    QMetaObject::invokeMethod(this, [this, result] { notGivenBack({ result.profile, result.needed, result.why }); }, Qt::QueuedConnection);
    return false;
}

/** It was decided, and somebody has ended the program right after that. No key is needed for the rest. */
void ProfileVault::finishLeaving()
{
    m_state.waits = VaultState::Waits::ToGiveBack;
    m_worker.start([this]
    {
        GiveBack back({ m_plain, {}, {} }, {});
        back.reached = [this](GiveBack::Step) { if (m_places.reached) { m_places.reached(); } return true; };
        const bool isNews = back.isToFinish();
        const bool isDone = back.finish();
        if (!isDone)                                        // Nothing encrypted has been deleted before all have their names.
        {
            const VaultFiles files(m_places.folder);
            files.setLeaving(VaultFiles::Leaving::No);
            if (files.leaving() == VaultFiles::Leaving::Decided)
            {
                QMetaObject::invokeMethod(this, [this] { withoutMount({ VaultMount::Problem::BadFolder, {} }); }, Qt::QueuedConnection);
                return;
            }
            back.undo();
        }
        QMetaObject::invokeMethod(this, [this, isNews, isDone]
        {
            if (isDone) { left(isNews); return; }
            notGivenBack({ {}, 0, u"the folder can't be written"_s });
            m_vault.open();
        }, Qt::QueuedConnection);
    });
}

/** Nobody waits for it. The helper first has to be gone. */
void ProfileVault::dissolve()
{
    m_worker.start([this]
    {
        while (!m_stop && !m_mount->waitForEnd(100)) {}
        // One that was killed can have left a helper that is still writing.
        for (int i = 0; i < 100 && !m_stop && !VaultMount::removePlaces(m_places.folder); ++i) { QThread::msleep(100); }
        if (m_stop) { return; }
        QMetaObject::invokeMethod(this, [this] { m_vault.dissolve(); }, Qt::QueuedConnection);
    });
}

/** `counting`: those of the waiting that hold the sign-ins, and not an encrypted one of the same name. */
void ProfileVault::mounted(const QStringList& waiting, const QStringList& counting)
{
    // Each can be used where it is as well, and there the version from before finds it again.
    if (m_mayBegin) { m_state.waiting = waiting; }
    else { m_state.leftInClear = counting; }
    // An older Comms Hub makes the folder anew, and its time is that of the last change in it.
    if (const QFileInfo plain(m_plain); plain.isDir()) { m_state.clearedAt = plain.lastModified(); }
    auto* const watch = new QSocketNotifier(m_mount->socket(), QSocketNotifier::Read, this);
    connect(watch, &QSocketNotifier::activated, this, [this, watch]
    {
        if (!m_mount->hasEnded()) { return; }
        watch->setEnabled(false);
        qCWarning(lcVault) << "comms-hub-vault has stopped.";
        emit stopped();
    });
    finish(VaultState::Stage::Ready, VaultState::InClear::No);
}

void ProfileVault::takeOver(const QStringList& first)
{
    if (m_state.inClear != VaultState::InClear::No || !m_mayBegin) { return; }
    const auto isWaiting = [this](const QString& folder) { return m_state.waiting.contains(folder); };
    QStringList order;
    for (const QString& folder : first) { if (isWaiting(folder) && !order.contains(folder)) { order.append(folder); } }
    for (const QString& folder : std::as_const(m_state.waiting)) { if (!order.contains(folder)) { order.append(folder); } }
    m_state.waiting = order;
    startNext();
    // Last, because nobody waits for it.
    m_worker.start([this] { TakeOver({ m_plain, m_mount->path(), {} }, [this] { return !m_stop; }).clearAway(); }, -1);
}

void ProfileVault::takeNext(const QString& folder)
{
    if (m_state.waiting.contains(folder)) { m_next = folder; }
}

void ProfileVault::startNext()
{
    if (!m_running.isEmpty() || m_state.waiting.isEmpty()) { return; }
    m_running = m_state.waiting.contains(m_next) ? m_next : m_state.waiting.first();
    m_skip = false;
    m_worker.start([this, folder = m_running]
    {
        TakeOver one({ m_plain, m_mount->path(), m_places.folder + "/profiles"_L1 }, [this] { return !m_stop && !m_skip; });
        const TakeOver::Result result = one.take(folder);
        QMetaObject::invokeMethod(this, [this, folder, result] { taken(folder, int(result.outcome), result.needed, result.why); }, Qt::QueuedConnection);
    });
}

void ProfileVault::taken(const QString& folder, int outcome, qint64 needed, const QString& why)
{
    m_running.clear();
    // Not there: it has been forgotten meanwhile, and forget() sees to the rest.
    if (m_state.waiting.removeOne(folder))
    {
        if (outcome == int(TakeOver::Outcome::Done))
        {
            m_state.clearedAt = QDateTime::currentDateTime();
            qCInfo(lcVault).noquote() << "Encrypted the profile" << folder + u'.';
        }
        else if (outcome == int(TakeOver::Outcome::Kept))
        {
            qCWarning(lcVault).noquote() << "The profile" << folder << "is encrypted. What an older Comms Hub has left of it in the clear is still there:"
                                         << (needed ? u"not enough room"_s : why) + u'.';
        }
        else
        {
            m_state.leftInClear.append(folder);
            m_state.neededBytes = std::max(m_state.neededBytes, needed);
            qCWarning(lcVault).noquote() << "The profile" << folder << "stays as it is:" << (needed ? u"not enough room"_s : why) + u'.';
        }
        emit ready(folder);
    }
    startNext();
}

void ProfileVault::forget(const QString& folder, std::function<void()> then)
{
    if (m_state.inClear != VaultState::InClear::No) { then(); return; }
    const TakeOver look({ m_plain, root(), {} }, {});
    const bool isPlain = m_state.leftInClear.contains(folder);
    if (!look.hasMore(folder, isPlain)) { then(); return; }
    look.markForDeletion(folder);
    m_state.waiting.removeOne(folder);
    if (m_running == folder) { m_skip = true; }
    // Behind the one that is running, and that has seen by then that it is to stop.
    m_worker.start([this, folder, isPlain, then = std::move(then)]
    {
        TakeOver({ m_plain, m_mount->path(), {} }, {}).forget(folder, isPlain);
        QMetaObject::invokeMethod(this, [this, folder, then] { then(); emit ready(folder); }, Qt::QueuedConnection);
    }, 1);
}

qint64 ProfileVault::helperProcess() const
{
    return m_mount && m_mount->isOpen() ? m_mount->helper() : 0;
}

#else

#ifdef Q_OS_WIN
void ProfileVault::open(const SecretText& passphrase)
{
    begin();
    m_store.reset();
    const VaultFiles files(m_places.folder);
    if (!files.isThere() && !std::exchange(m_isToMake, false)) { finish(VaultState::Stage::Ready, VaultState::InClear::Off); return; }
    if (files.leaving() == VaultFiles::Leaving::Decided) { finishLeaving(); return; }
    m_state.isLeaving = files.leaving() == VaultFiles::Leaving::Wanted;
    if (!m_mayBegin && !files.hasData())
    {
        makeStore({});
        finish(VaultState::Stage::Ready, VaultState::InClear::NextTime);
        return;
    }
    m_vault.open(passphrase);
}

VaultMount::Result ProfileVault::obstacle() const { return {}; }

void ProfileVault::lookForRoom()
{
    m_looker.start([this]
    {
        const auto missing = qint64(SealedProfiles::missingFor(sealedPlaces()));
        const QStringList damaged = SealedProfiles::damaged(sealedPlaces());
        QMetaObject::invokeMethod(this, [this, missing, damaged] { emit roomFound(missing, damaged); }, Qt::QueuedConnection);
    });
}

/** Before there is an engine. True: left() or finish() comes later. */
bool ProfileVault::giveBack()
{
    using Outcome = StoreResult::Outcome;
    m_state.waits = VaultState::Waits::ToGiveBack;
    emit changed();
    m_store->giveBack([this](const SealedProfiles::Given& given)
    {
        // Not from inside a call of the one that goes.
        QMetaObject::invokeMethod(this, [this, given]
        {
            const bool isDone = given.result.outcome == Outcome::Done;
            if (isDone && decide())
            {
                m_store.reset();
                left(true);
                return;
            }
            VaultFiles(m_places.folder).setLeaving(VaultFiles::Leaving::No);
            QString why = given.result.why;
            if (isDone) { why = u"the folder can't be written"_s; }
            else if (given.result.outcome == Outcome::Damaged) { why = u"it is damaged"_s; }
            else if (given.result.outcome == Outcome::NoKey) { why = u"its key is not here"_s; }
            notGivenBack({ given.profile, qint64(given.result.needed), why, given.result.outcome == Outcome::NotNow });
            m_store->pause(!m_mayBegin);
            finish(VaultState::Stage::Ready, m_state.key.state == VaultAnswer::State::NotYet ? VaultState::InClear::NoKeyPlace : VaultState::InClear::WhileAwake);
        }, Qt::QueuedConnection);
    });
    return true;
}

/** It was decided, and the vault could not be deleted so far. */
void ProfileVault::finishLeaving()
{
    if (!SealedProfiles::hasAny(sealedPlaces())) { left(false); return; }
    // Nobody can have decided that: something lies only here.
    qCWarning(lcVault) << "The vault was to be deleted and still has a profile that is nowhere else.";
    VaultFiles(m_places.folder).setLeaving(VaultFiles::Leaving::No);
    m_vault.open();
}

void ProfileVault::dissolve() { m_vault.dissolve(); }

/** Edge names the folder of a profile like this. The lab has asked, and should it ever change, SealedProfiles::found() hears of it. */
SealedProfiles::Places ProfileVault::sealedPlaces() const { return { m_plain + "/EBWebView"_L1, u"WV2Profile_"_s, m_places.folder }; }

void ProfileVault::makeStore(MasterKeys keys)
{
    m_store = std::make_unique<SealedProfiles>(sealedPlaces(), std::move(keys), m_times);
    m_store->reached = m_reached;
    m_store->pause(!m_mayBegin || m_state.isLeaving);
    connect(m_store.get(), &SealedProfiles::changed, this, [this]
    {
        const SealedProfiles::State& now = m_store->state();
        m_state.leftInClear = now.noRoom + now.failed + now.inUse;
        m_state.neededBytes = qint64(now.needed);
        m_state.onlyAtEnd = now.onlyAtEnd;
        m_state.unreadable = now.unreadable;
        m_state.leftAtEnd = now.leftAtEnd;
        m_state.elsewhere = now.elsewhere;
        emit changed();
    });
    m_store->tidy();
}
#else
void ProfileVault::open(const SecretText&) { finish(VaultState::Stage::Ready, VaultState::InClear::NotHere); }
VaultMount::Result ProfileVault::obstacle() const { return {}; }
void ProfileVault::lookForRoom() {}
bool ProfileVault::giveBack() { return false; }
void ProfileVault::finishLeaving() {}
void ProfileVault::dissolve() {}
#endif
bool ProfileVault::hasStopped() const { return false; }
void ProfileVault::takeOver(const QStringList&) {}
void ProfileVault::takeNext(const QString&) {}
void ProfileVault::forget(const QString&, std::function<void()> then) { then(); }
qint64 ProfileVault::helperProcess() const { return 0; }

#endif

} // namespace hub
