/**
 * @file ProfileVault.cpp
 * @brief See ProfileVault.h.
 */
#include "app/ProfileVault.h"

#include "core/ConfigStore.h"
#include "ui/Words.h"

#ifdef Q_OS_LINUX
#include "vault/TakeOver.h"
#endif

#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSocketNotifier>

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
}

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
    case VaultState::Stage::NoMount: return words::obstacle(obstacleOf(m_state.mountProblem), m_state.mountDetail);
    }
    return {};
}

QString ProfileVault::noKey() const
{
    const VaultAnswer& key = m_state.key;
    if (key.place == KeyPlace::Windows)
    {
        return u"Windows does not give its key. That is so on another PC or in another account, and after somebody else has set the password of yours."_s;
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
        return u"Its key is in %1, which does not answer. If you have changed the desktop, go back to the old one."_s.arg(where);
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
    switch (m_vault.answer().state)
    {
    case VaultAnswer::State::Open: break;
    case VaultAnswer::State::NotYet:
#ifdef Q_OS_WIN
        makeStore({});                                      // One that was on its way when the program ended needs no key to get back.
#endif
        finish(VaultState::Stage::Ready, VaultState::InClear::NoKeyPlace);
        return;
    case VaultAnswer::State::NeedsPassphrase: finish(VaultState::Stage::NeedsPassphrase, VaultState::InClear::No); return;
    case VaultAnswer::State::NoKey: finish(VaultState::Stage::NoKey, VaultState::InClear::No); return;
    case VaultAnswer::State::Damaged: finish(VaultState::Stage::Damaged, VaultState::InClear::No); return;
    }
#ifdef Q_OS_LINUX
    m_worker.start([this, keys = m_vault.answer().keys]
    {
        const VaultMount::Result result = m_mount->start(m_places.folder, keys);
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
    makeStore(m_vault.answer().keys);
    finish(VaultState::Stage::Ready, VaultState::InClear::WhileAwake);
#endif
    m_vault.forgetKeys();
}

void ProfileVault::goOn()
{
    m_mayBegin = true;
    if (m_store) { m_store->pause(false); }
}

void ProfileVault::setAside(const QString& folder)
{
    if (m_store) { m_store->setAside(folder); }
}

void ProfileVault::end(std::chrono::milliseconds within)
{
    if (!m_store) { return; }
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
    m_state = {};
    if (!m_mount) { finish(VaultState::Stage::Ready, VaultState::InClear::NotHere); return; }
    if (!m_mayBegin && !VaultFiles(m_places.folder).hasData()) { finish(VaultState::Stage::Ready, VaultState::InClear::NextTime); return; }
    // Nobody is asked for a key that would be of no use.
    if (const VaultMount::Result result = VaultMount::foreseen(); result.problem != VaultMount::Problem::None) { withoutMount(result); return; }
    m_vault.open(passphrase);
}

void ProfileVault::withoutMount(const VaultMount::Result& result)
{
    m_state.mountProblem = result.problem;
    m_state.mountDetail = result.detail;
    const bool isInUse = VaultFiles(m_places.folder).hasData();
    finish(isInUse ? VaultState::Stage::NoMount : VaultState::Stage::Ready, isInUse ? VaultState::InClear::No : VaultState::InClear::NoMount);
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
    const TakeOver look({ m_plain, root(), {} }, {});
    const bool isPlain = m_state.leftInClear.contains(folder);
    if (m_state.inClear != VaultState::InClear::No || !look.hasMore(folder, isPlain)) { then(); return; }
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
    m_state = {};
    if (!m_mayBegin && !VaultFiles(m_places.folder).hasData())
    {
        makeStore({});
        finish(VaultState::Stage::Ready, VaultState::InClear::NextTime);
        return;
    }
    m_vault.open(passphrase);
}

/** Edge names the folder of a profile like this. The lab has asked, and should it ever change, SealedProfiles::found() hears of it. */
void ProfileVault::makeStore(MasterKeys keys)
{
    m_store = std::make_unique<SealedProfiles>(SealedProfiles::Places { m_plain + "/EBWebView"_L1, u"WV2Profile_"_s, m_places.folder },
                                               std::move(keys), m_times);
    m_store->reached = m_reached;
    m_store->pause(!m_mayBegin);
    connect(m_store.get(), &SealedProfiles::changed, this, [this]
    {
        const SealedProfiles::State& now = m_store->state();
        m_state.leftInClear = now.noRoom + now.failed;
        m_state.neededBytes = qint64(now.needed);
        m_state.onlyAtEnd = now.onlyAtEnd;
        m_state.unreadable = now.unreadable;
        emit changed();
    });
    m_store->tidy();
}
#else
void ProfileVault::open(const SecretText&) { finish(VaultState::Stage::Ready, VaultState::InClear::NotHere); }
#endif
void ProfileVault::takeOver(const QStringList&) {}
void ProfileVault::takeNext(const QString&) {}
void ProfileVault::forget(const QString&, std::function<void()> then) { then(); }
qint64 ProfileVault::helperProcess() const { return 0; }

#endif

} // namespace hub
