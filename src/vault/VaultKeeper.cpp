/**
 * @file VaultKeeper.cpp
 * @brief See VaultKeeper.h.
 */
#include "vault/VaultKeeper.h"

#include "vault/Crypto.h"
#include "vault/KeyFile.h"
#include "vault/Passphrase.h"
#include "vault/PrivateFile.h"
#ifdef Q_OS_WIN
#include "vault/Dpapi.h"
#elif defined(COMMSHUB_DBUS)
#include "vault/SecretService.h"
#endif

#include <QDate>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStorageInfo>

#include <algorithm>
#include <utility>

#ifndef Q_OS_WIN
#include <sys/stat.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr QLatin1StringView By { "by" };
constexpr QLatin1StringView File { "file" };
constexpr QLatin1StringView Keyring { "keyring" };
constexpr QLatin1StringView ByPassphrase { "passphrase" };
constexpr QLatin1StringView Service { "service" };
constexpr QLatin1StringView Instance { "instance" };        ///< Of the keyring that was given the key.
constexpr QLatin1StringView Trial { "trial" };              ///< What SecretService needs, while "by" is still the file.
constexpr QLatin1StringView Forgot { "forgot" };            ///< The keyring has lost the key once. It gets none again.
constexpr QLatin1StringView Old { "old" };                  ///< Places that may still have a key from before, each as "unlock" was, with its
constexpr QLatin1StringView Id { "id" };                    ///< vault.
/** Whoever turns it on and off again and again while his keyring is away. */
constexpr qsizetype MostOld = 16;

/** Then a keyring that never answers has gone for good. */
constexpr qint64 DissolvingDays = 30;

constexpr QLatin1StringView Path { "path" };
constexpr QLatin1StringView Number { "number" };            ///< The disk's own name for a folder. It stays the same when that is moved.

QJsonObject markOf(const QString& folder)
{
#ifdef Q_OS_WIN
    Q_UNUSED(folder);
    return {};                                              // The key is in the vault itself, and each copy has one.
#else
    struct stat found {};
    if (::stat(QFile::encodeName(folder).constData(), &found) != 0) { return {}; }
    return { { Path, QFileInfo(folder).canonicalFilePath() }, { Number, QString::number(qulonglong(found.st_ino)) } };
#endif
}

/** Of all the places that this system has. A later version may add one. */
bool knows(const QString& by)
{
#ifdef Q_OS_WIN
    return by == ByPassphrase || by == "windows"_L1;
#else
    return by == ByPassphrase || by == File || by == Keyring;
#endif
}

} // namespace

VaultPlaces VaultPlaces::standard(const QString& dataFolder)
{
    VaultPlaces places;
    places.folder = dataFolder + "/vault"_L1;
#ifndef Q_OS_WIN
    places.keyFile = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + "/comms-hub-native/"_L1;
#endif
    return places;
}

namespace
{

/** Only here, and not in standard(): who has nothing encrypted has nothing to do with it. */
VaultPlaces withTrialPlace(VaultPlaces places)
{
#ifndef Q_OS_WIN
    if (!places.trialKeyFile.isEmpty()) { return places; }
    // Stays when the computer is switched off, unlike /tmp. Where that is not so, it would go at the same moment as what a keyring has kept only
    // in memory.
    const QByteArray disk = QStorageInfo(u"/var/tmp"_s).fileSystemType();
    places.trialKeyFile = disk == "tmpfs" || disk == "ramfs" ? places.keyFile : u"/var/tmp/comms-hub-native-"_s;
#endif
    return places;
}

} // namespace

VaultKeeper::VaultKeeper(VaultPlaces places, const std::atomic<bool>& stop)
    : m_places(withTrialPlace(std::move(places))), m_stop(stop), m_files(m_places.folder, m_places.reached) {}

VaultKeeper::~VaultKeeper() = default;

KeyAnswer VaultKeeper::fetch(const VaultFile& file, const SecretText& passphrase, const KeyCheck& fits, SecretKey& key)
{
    m_hasNoPassword = false;
    if (file.by() == ByPassphrase) { return Passphrase(passphrase).fetch(file.id, file.unlock, fits, key); }
#ifdef Q_OS_WIN
    return knows(file.by()) ? Dpapi().fetch(file.id, file.unlock, fits, key) : KeyAnswer::NoAnswer;
#else
    if (!knows(file.by())) { return KeyAnswer::NoAnswer; }
    if (file.by() == File)
    {
        const KeyAnswer answer = KeyFile({ m_places.keyFile, m_places.trialKeyFile }).fetch(file.id, file.unlock, fits, key);
        if (answer == KeyAnswer::Here || !file.unlock.contains(Trial)) { return answer; }
    }
#ifdef COMMSHUB_DBUS
    SecretService keyring(m_stop, m_places.patience);
    const KeyAnswer answer = keyring.fetch(file.id, file.unlock, fits, key);
    m_hasNoPassword = keyring.hasNoPassword();
    if (answer == KeyAnswer::Here && file.by() == File)     // The file has gone, and the keyring is still on trial.
    {
        QJsonObject unlock;
        KeyFile({ m_places.trialKeyFile, m_places.keyFile }).keep(file.id, key, unlock);
    }
    return answer;
#else
    return KeyAnswer::NoAnswer;
#endif
#endif
}

VaultAnswer VaultKeeper::place() const
{
    VaultAnswer answer;
    answer.state = m_isOpen ? VaultAnswer::State::Open : VaultAnswer::State::NoKey;
    answer.hasNoPassword = m_hasNoPassword;
    const QString by = m_file.by();
    if (by == ByPassphrase) { answer.place = KeyPlace::Passphrase; }
    else if (by == "windows"_L1) { answer.place = KeyPlace::Windows; }
    else if (by == Keyring)
    {
        const QString service = m_file.unlock.value(Service).toString();
        answer.place = service == "gnome"_L1 ? KeyPlace::GnomeKeyring : service == "kwallet"_L1 ? KeyPlace::KWallet : KeyPlace::OtherKeyring;
    }
    else
    {
        answer.place = m_file.unlock.contains(Trial) ? KeyPlace::KeyFileOnTrial : KeyPlace::KeyFile;
        answer.file = m_file.unlock.value(File).toString();
    }
    return answer;
}

VaultAnswer VaultKeeper::open(const SecretText& passphrase)
{
    std::optional<VaultAnswer> found = openWhatIsThere(passphrase);
    return found ? std::move(*found) : make();
}

VaultAnswer VaultKeeper::makeNew()
{
    QJsonArray left;
    if (m_files.leaving() == VaultFiles::Leaving::Decided) { dissolve(&left); }
    VaultAnswer made;
    made.state = VaultAnswer::State::NotYet;
    // With that note still there, the next start would delete what is encrypted by then.
    if (m_files.leaving() == VaultFiles::Leaving::No)
    {
        std::optional<VaultAnswer> found = openWhatIsThere({});
        made = found ? std::move(*found) : make(left);
    }
    if (made.state == VaultAnswer::State::NotYet) { m_files.removeEmpty(); }
    return made;
}

std::optional<VaultAnswer> VaultKeeper::openWhatIsThere(const SecretText& passphrase)
{
    m_isOpen = false;
    const QList<VaultFile> copies = m_files.read();
    if (copies.isEmpty() && m_files.hasData())
    {
        VaultAnswer damaged;
        damaged.state = VaultAnswer::State::Damaged;
        damaged.isNewer = m_files.isNewer();
        return damaged;
    }

    VaultAnswer failed;
    for (const VaultFile& copy : copies)
    {
        MasterKeys masters;
        SecretKey key;
        const auto fits = [&](const SecretKey& found)
        {
            auto opened = copy.unwrap(found);
            if (opened) { masters = std::move(*opened); }
            return opened.has_value();
        };
        const KeyAnswer got = fetch(copy, passphrase, fits, key);
        const bool isFirst = &copy == &copies.first();
        if (got == KeyAnswer::Here || isFirst) { m_file = copy; }
        if (got == KeyAnswer::Here)
        {
            m_key = key;
            m_isOpen = true;
            if (!m_files.areEqual()) { m_files.write(copy, key); } // If that fails, the next start tries again.
            VaultAnswer answer = place();
            answer.keys = std::move(masters);
            return answer;
        }
        if (isFirst)
        {
            failed = place();
            failed.why = got;
            failed.isNewer = !knows(copy.by());
            const bool isToBeAsked = copy.by() == ByPassphrase && (got == KeyAnswer::NotThere || got == KeyAnswer::Wrong);
            if (isToBeAsked) { failed.state = VaultAnswer::State::NeedsPassphrase; }
        }
        if (got == KeyAnswer::Refused) { break; }           // Nobody is asked twice.
    }
    // A vault without anything in it is no loss, and no reason to keep anybody out.
    if (copies.isEmpty() || (failed.state == VaultAnswer::State::NoKey && !m_stop && !m_files.hasData())) { return std::nullopt; }
    return failed;
}

VaultAnswer VaultKeeper::make(const QJsonArray& old)
{
    MasterKeys masters(1);
    masters[0].id = 1;
    m_file = {};
    m_file.id = VaultFile::newId();
    makePrivateFolder(m_places.folder);
    m_file.folder = markOf(m_places.folder);
    const bool isMade = !m_file.id.isEmpty() && crypto::random(m_key.data(), SecretKey::Bytes) && crypto::random(masters[0].key.data(), SecretKey::Bytes)
        && keepOnThisComputer(m_file.id, m_key, m_file.unlock) && m_file.wrap(masters, m_key);
    if (!old.isEmpty()) { m_file.unlock.insert(Old, old); }
    if (!isMade || !m_files.write(m_file, m_key))
    {
        forgetKey(m_file.id, m_file.unlock);                // Or every start on a full disk would leave one more.
        VaultAnswer notYet;
        notYet.state = VaultAnswer::State::NotYet;
        return notYet;
    }
    m_isOpen = true;
    VaultAnswer answer = place();
    answer.keys = std::move(masters);
    return answer;
}

bool VaultKeeper::keepOnThisComputer(const QString& vault, SecretKey& key, QJsonObject& unlock)
{
#ifdef Q_OS_WIN
    return Dpapi().keep(vault, key, unlock);
#else
    QJsonObject lent;
#ifdef COMMSHUB_DBUS
    if (m_places.hasKeyring) { SecretService(m_stop, m_places.patience).keep(vault, key, lent); }
#endif
    QStringList places { m_places.keyFile };
    if (!lent.isEmpty()) { places.prepend(m_places.trialKeyFile); }
    if (!KeyFile(places).keep(vault, key, unlock)) { return false; }
    if (!lent.isEmpty()) { unlock.insert(Trial, lent); }
    return true;
#endif
}

bool VaultKeeper::moveTo(const MasterKeys& masters, const SecretKey& key, QJsonObject unlock, const QString& id)
{
    VaultFile next = m_file;
    next.unlock = std::move(unlock);
    if (!id.isEmpty())
    {
        next.id = id;
        next.folder = markOf(m_places.folder);
    }
    if (!next.wrap(masters, key) || !m_files.write(next, key)) { return false; }
    m_file = next;
    m_key = key;
    return true;
}

bool VaultKeeper::isCopy() const
{
    // Both have to be different. Some disks number their folders anew each time, and others may be reached by several paths.
    const QJsonObject now = markOf(m_places.folder);
    const auto isOther = [&](QLatin1StringView what) { return m_file.folder.contains(what) && now.contains(what) && m_file.folder.value(what) != now.value(what); };
    return isOther(Path) && isOther(Number);
}

/** The other one may still need the key that they share. Whoever gave one of them a passphrase would lock the other. */
bool VaultKeeper::becomeItsOwn()
{
    const auto masters = m_file.unwrap(m_key);
    const QString id = VaultFile::newId();
    if (!masters || id.isEmpty()) { return false; }
    if (m_file.by() == ByPassphrase)
    {
        QJsonObject unlock = m_file.unlock;
        unlock.remove(Old);
        return moveTo(*masters, m_key, unlock, id);
    }
    SecretKey key;
    QJsonObject unlock;
    return crypto::random(key.data(), SecretKey::Bytes) && keepOnThisComputer(id, key, unlock) && moveTo(*masters, key, unlock, id);
}

bool VaultKeeper::settle()
{
    if (!m_isOpen) { return false; }
    if (m_files.leaving() != VaultFiles::Leaving::No)       // No new place for a key that is about to go.
    {
        m_key = SecretKey();
        return false;
    }
    bool hasMoved = false;
#ifndef Q_OS_WIN
    if (isCopy()) { hasMoved = becomeItsOwn(); }
    else
    {
        forgetOld();
        // From a way back to this computer that ended early. Such a key opens nothing, once both copies are the same.
        const bool isAlone = m_file.by() == ByPassphrase && !m_file.unlock.contains(Old) && m_files.areEqual();
        if (isAlone) { KeyFile({ m_places.keyFile, m_places.trialKeyFile }).forget(m_file.id, {}); }
#ifdef COMMSHUB_DBUS
        if (m_file.by() != ByPassphrase && m_places.hasKeyring) { hasMoved = settleKeyring(); }
#endif
    }
#endif
    m_key = SecretKey();
    return hasMoved;
}

#ifdef COMMSHUB_DBUS
bool VaultKeeper::settleKeyring()
{
    KeyFile files({ m_places.keyFile, m_places.trialKeyFile });
    if (m_file.by() == Keyring)
    {
        files.forget(m_file.id, {});                        // Left there by a crash.
        return false;
    }
    const auto masters = m_file.unwrap(m_key);
    if (!masters || m_file.unlock.contains(Forgot)) { return false; }

    SecretService keyring(m_stop, m_places.patience);
    const QJsonObject trial = m_file.unlock.value(Trial).toObject();
    if (trial.isEmpty())
    {
        QJsonObject lent;
        if (!keyring.keep(m_file.id, m_key, lent)) { return false; }
        QJsonObject unlock = m_file.unlock;
        unlock.insert(Trial, lent);
        return moveTo(*masters, m_key, unlock);
    }

    const SecretService::Look now = keyring.look(m_file.id, [this](const SecretKey& found) { return found == m_key; });
    if (now.instance.isEmpty() || now.instance == trial.value(Instance).toString()) { return false; }
    if (now.answer == KeyAnswer::Here)
    {
        const QJsonObject before = m_file.unlock;
        QJsonObject unlock { { By, Keyring }, { Service, trial.value(Service) } };
        if (const QJsonArray old = oldOf(m_file, false); !old.isEmpty()) { unlock.insert(Old, old); }
        if (!moveTo(*masters, m_key, unlock)) { return false; }
        m_hasNoPassword = keyring.hasNoPassword();
        files.forget(m_file.id, before);
        return true;
    }
    if (now.answer != KeyAnswer::NotThere && now.answer != KeyAnswer::Wrong) { return false; }
    QJsonObject unlock;
    if (!KeyFile({ m_places.keyFile }).keep(m_file.id, m_key, unlock)) { return false; }
    unlock.insert(Forgot, true);
    if (const QJsonArray old = oldOf(m_file, false); !old.isEmpty()) { unlock.insert(Old, old); }
    if (!moveTo(*masters, m_key, unlock)) { return false; }
    if (m_places.trialKeyFile != m_places.keyFile) { KeyFile({ m_places.trialKeyFile }).forget(m_file.id, {}); }
    return true;
}
#endif

bool VaultKeeper::forgetKey(const QString& id, const QJsonObject& unlock)
{
#ifdef Q_OS_WIN
    Q_UNUSED(id);
    Q_UNUSED(unlock);
    return true;
#else
    if (!VaultFile::isId(id)) { return true; }              // Nothing that this wrote, and files are deleted by this name.
    bool isGone = KeyFile({ m_places.keyFile, m_places.trialKeyFile }).forget(id, unlock);
#ifdef COMMSHUB_DBUS
    if (unlock.value(By).toString() == Keyring || unlock.contains(Trial))
    {
        isGone = SecretService(m_stop, m_places.patience).forget(id, unlock) && isGone;
    }
#endif
    return isGone;
#endif
}

QJsonArray VaultKeeper::forgetKeys(const QJsonArray& all)
{
    QJsonArray left;
    for (const QJsonValue& one : all)
    {
        const QJsonObject unlock = one.toObject();
        if (!forgetKey(unlock.value(Id).toString(), unlock)) { left.append(unlock); }
    }
    return left;
}

QJsonArray VaultKeeper::oldOf(const VaultFile& file, bool isWithOwn)
{
    QJsonArray all;
    if (isWithOwn)
    {
        QJsonObject own = file.unlock;
        own.remove(Old);
        own.insert(Id, file.id);
        all.append(own);
    }
    for (const QJsonValue& one : file.unlock.value(Old).toArray())
    {
        // The same name as now: from before a passphrase that is no more. Whatever lies in that place is in use again.
        const bool isInUse = file.by() != ByPassphrase && one[Id].toString() == file.id;
        if (!isInUse && all.size() < MostOld) { all.append(one); }
    }
    return all;
}

void VaultKeeper::forgetOld()
{
    if (!m_file.unlock.contains(Old)) { return; }
    const QJsonArray old = oldOf(m_file, false);
    const QJsonArray left = forgetKeys(old);
    if (left == m_file.unlock.value(Old).toArray()) { return; }
    VaultFile next = m_file;
    next.unlock.remove(Old);
    if (!left.isEmpty()) { next.unlock.insert(Old, left); }
    if (m_files.write(next, m_key)) { m_file = next; }
}

VaultChange VaultKeeper::toChange(const std::optional<VaultAnswer>& now) const
{
    if (now && now->state == VaultAnswer::State::Open) { return VaultChange::Done; }
    return now && now->state == VaultAnswer::State::NeedsPassphrase ? VaultChange::WrongPassphrase : VaultChange::Failed;
}

VaultChange VaultKeeper::usePassphrase(const SecretText& passphrase, const SecretText& before)
{
    const std::optional<VaultAnswer> now = openWhatIsThere(before);
    if (const VaultChange opened = toChange(now); opened != VaultChange::Done) { return opened; }
    SecretKey key;
    QJsonObject unlock;
    if (!Passphrase(passphrase).keep(m_file.id, key, unlock)) { return VaultChange::Failed; }
    // Noted before anything is deleted. What Windows gave us is no place but the key itself: it only must not stay in the file.
    const QString by = m_file.by();
    const bool isShared = isCopy();                         // Then it is not ours to delete, see becomeItsOwn().
    if (const QJsonArray old = oldOf(m_file, by == File || by == Keyring); !isShared && !old.isEmpty()) { unlock.insert(Old, old); }
    if (!moveTo(now->keys, key, unlock, isShared ? VaultFile::newId() : QString())) { return VaultChange::Failed; }
    forgetOld();
    return VaultChange::Done;
}

VaultChange VaultKeeper::useThisComputer(const SecretText& before)
{
    const std::optional<VaultAnswer> now = openWhatIsThere(before);
    if (const VaultChange opened = toChange(now); opened != VaultChange::Done) { return opened; }
    if (m_file.by() != ByPassphrase) { return VaultChange::Done; }
    SecretKey key;
    QJsonObject unlock;
    const bool isShared = isCopy();
    const QString id = isShared ? VaultFile::newId() : m_file.id;
    if (!crypto::random(key.data(), SecretKey::Bytes) || !keepOnThisComputer(id, key, unlock)) { return VaultChange::Failed; }
    QJsonArray old = isShared ? QJsonArray() : oldOf(m_file, false);
    for (qsizetype i = old.size() - 1; i >= 0; --i) { if (old[i][Id].toString() == id) { old.removeAt(i); } } // Those places are in use again.
    if (!old.isEmpty()) { unlock.insert(Old, old); }
    return moveTo(now->keys, key, unlock, id) ? VaultChange::Done : VaultChange::Failed;
}

bool VaultKeeper::keepInFile(const MasterKeys& masters)
{
#ifdef Q_OS_WIN
    Q_UNUSED(masters);
    return true;                                            // Windows keeps nothing: the key is in vault.json, and only Windows opens it.
#else
    const QList<VaultFile> copies = m_files.read();
    if (copies.isEmpty() || masters.empty()) { return false; }
    m_file = copies.first();
    if (m_file.by() == ByPassphrase) { return true; }
    // Another name than before. Under the old one, whoever is interrupted here would find a new key for a vault.json from before.
    const QString id = VaultFile::newId();
    QStringList places { m_places.keyFile, m_places.trialKeyFile };
    if (m_file.by() == Keyring || m_file.unlock.contains(Trial)) { std::ranges::reverse(places); }
    SecretKey key;
    QJsonObject unlock;
    if (id.isEmpty() || !crypto::random(key.data(), SecretKey::Bytes) || !KeyFile(places).keep(id, key, unlock)) { return false; }
    if (m_file.unlock.contains(Forgot)) { unlock.insert(Forgot, true); }
    if (!isCopy()) { unlock.insert(Old, oldOf(m_file, true)); }
    const bool isKept = moveTo(masters, key, unlock, id);
    m_key = SecretKey();
    return isKept;
#endif
}

bool VaultKeeper::dissolve(QJsonArray* left)
{
    if (!m_files.clear()) { return false; }
    QJsonArray all;
    for (const VaultFile& copy : m_files.read())
    {
        m_file = copy;
        if (isCopy()) { continue; }                         // The other one needs the key.
        for (const QJsonValue& one : oldOf(copy, true)) { if (!all.contains(one)) { all.append(one); } }
        if (m_places.reached) { m_places.reached(); }
    }
    all = forgetKeys(all);
    if (left) { *left = all; }
    if (!all.isEmpty() && !left && m_files.leavingFor() <= DissolvingDays) { return false; }
    if (m_places.keyFile.endsWith(u'/')) { QDir().rmdir(QDir::cleanPath(m_places.keyFile)); } // Only when it is empty.
    return m_files.remove();
}

QString asidePlaceFor(const QString& folder)
{
    const QString name = folder + "-aside-"_L1 + QDate::currentDate().toString(Qt::ISODate);
    QString place = name;
    for (int number = 2; QFileInfo::exists(place); ++number) { place = name + u'-' + QString::number(number); }
    return place;
}

QString putVaultAside(const QString& folder)
{
    const QString place = asidePlaceFor(folder);
    return QDir().rename(folder, place) ? place : QString();
}

} // namespace hub
