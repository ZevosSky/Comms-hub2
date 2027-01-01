/**
 * @file HubAppVault.cpp
 * @brief What HubApp says about the encrypted profiles, and the passphrase. What happens to them is ProfileVault's.
 */
#include "app/HubApp.h"

#include "app/ProfileVault.h"
#include "core/ConfigStore.h"
#include "engine/Engine.h"
#include "ui/Words.h"
#include "ui/dialogs/PassphraseBox.h"
#include "vault/Passphrase.h"

#include <QDir>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Until then the free parts of the disk are likely to be written over anyway, on most of them. */
constexpr qint64 TracesDays = 30;
/** Nobody has written anything new meanwhile. After a longer wait, for a keyring that wants its password, somebody may have. */
constexpr qint64 AtOnceMs = 1500;

DiskProtection::Key keyOf(const VaultAnswer& key)
{
    using Key = DiskProtection::Key;
    switch (key.place)
    {
    case KeyPlace::KeyFile: return Key::File;
    case KeyPlace::KeyFileOnTrial: return key.file.startsWith(QDir::homePath() + u'/') ? Key::File : Key::FileForNow;
    case KeyPlace::GnomeKeyring:
    case KeyPlace::KWallet:
    case KeyPlace::OtherKeyring: return key.hasNoPassword ? Key::OpenKeyring : Key::Keyring;
    case KeyPlace::Windows: return Key::Account;
    case KeyPlace::Passphrase: return Key::Passphrase;
    }
    return Key::File;
}

} // namespace

QStringList HubApp::namesIn(const QStringList& folders) const
{
    const QStringList ids = appsIn(folders);
    QStringList names;
    for (const Service& service : m_config->config().services) { if (ids.contains(service.id)) { names.append(service.name); } }
    return names;
}

QStringList HubApp::everyNameIn(const QStringList& folders) const
{
    QStringList names = namesIn(folders);
    if (std::ranges::any_of(folders, [this](const QString& folder) { return appsIn({ folder }).isEmpty(); })) { names.append(words::removedApp()); }
    return names;
}

DiskProtection HubApp::protection() const
{
    DiskProtection now;
    if (!m_options.vault) { return now; }
    const VaultState& vault = m_options.vault->state();
    using State = DiskProtection::State;
    now.hindrance = m_vaultHindrance;
    if (!vault.leftAtEnd.isEmpty()) { now.hindrance = (words::leftAtQuit(everyNameIn(vault.leftAtEnd)) + u' ' + m_vaultHindrance).trimmed(); }
    now.isLeaving = vault.isLeaving;
    now.isOnTrial = !m_options.vault->mayChange();
    now.isChanging = m_keyStep.has_value() || m_vaultAsked.isValid() || vault.isLeaving;
    using Doing = DiskProtection::Doing;
    now.doing = m_keyStep ? Doing::ChangesPassphrase : !m_vaultAsked.isValid() ? Doing::Nothing : m_isSavingKey ? Doing::SavesKey : Doing::LooksForRoom;
    switch (vault.inClear)
    {
    case VaultState::InClear::Off: now.state = State::Off; return now;
    case VaultState::InClear::No: now.state = State::Encrypted; break;
    case VaultState::InClear::WhileAwake: now.state = State::WhileAsleep; break;
    case VaultState::InClear::NotHere: now.state = State::NotHere; return now;
    case VaultState::InClear::NoMount:
        now.state = State::NoMount;
        now.obstacle = obstacleOf(vault.mountProblem);
        now.detail = vault.mountDetail;
        return now;
    case VaultState::InClear::NoKeyPlace: now.state = State::NoKeyPlace; return now;
    case VaultState::InClear::NextTime: now.state = State::NextTime; return now;
    }
    now.key = keyOf(vault.key);
    now.waiting = namesIn(vault.waiting);
    now.left = everyNameIn(vault.leftInClear);
    now.neededBytes = vault.neededBytes;
    QStringList atEnd = vault.onlyAtEnd;
    if (now.state == State::WhileAsleep)
    {
        // Between two checks there is not enough time for it.
        for (const Service& service : m_config->config().services) { if (isChecked(service)) { atEnd.append(ProfileVault::folderOf(service.id)); } }
        atEnd.removeDuplicates();
    }
    now.atQuit = everyNameIn(atEnd);
    now.elsewhere = everyNameIn(vault.elsewhere);
    now.unreadable = namesIn(vault.unreadable);
    now.hasTraces = vault.clearedAt.isValid() && vault.clearedAt.daysTo(QDateTime::currentDateTime()) < TracesDays;
    return now;
}

// --------------------------------------------------------------------------------------------------------------- on and off

void HubApp::tellOfVault()
{
    if (!m_options.vault) { return; }
    const VaultState& vault = m_options.vault->state();
    if (vault.hasLeft) { showStatus(words::decrypted()); }
    // Which ones stands in the settings, for as long as it is so.
    if (!vault.leftAtEnd.isEmpty() || !vault.elsewhere.isEmpty()) { showStatus(words::leftAtQuitBriefly(), Tone::Error); }
    if (!vault.notGiven) { return; }
    const VaultState::NotGiven& why = *vault.notGiven;
    if (why.neededBytes > 0) { tellHindrance(words::noRoomBriefly(), words::roomToDecrypt(why.neededBytes)); return; }
    const QStringList ids = appsIn({ why.folder });
    const QStringList names = namesIn({ why.folder });
    const Service* const app = ids.isEmpty() ? nullptr : service(ids.constFirst());
    tellHindrance(words::notDecryptedBriefly(), names.isEmpty() ? words::notDecrypted(why.folder.isEmpty() ? why.why : u"the data of a removed app can't be decrypted ("_s + why.folder + u')')
                                                : why.isInUse  ? words::inUse(names)
                                                               : words::notReadable(names, app && !app->builtIn));
}

void HubApp::tellHindrance(const QString& briefly, const QString& text)
{
    m_vaultHindrance = text;
    showStatus(briefly, Tone::Error);
    scheduleRender();
}

void HubApp::encryptSignIns(bool on)
{
    ProfileVault* const vault = m_options.vault;
    if (!vault || !vault->mayChange() || protection().isChanging || on == protection().isWanted()) { return; }
    m_vaultHindrance.clear();
    scheduleRender();
    if (!on)
    {
        if (!protection().isOn()) { stopEncrypting(); return; } // There is nothing to say about what never came to be.
        m_vaultAsked.start();
        m_isSavingKey = false;
        vault->lookForRoom();
        scheduleRender();
        return;
    }
    const VaultMount::Result obstacle = vault->obstacle();
    if (const DiskProtection::Obstacle what = obstacleOf(obstacle.problem); what != DiskProtection::Obstacle::None)
    {
        tellHindrance(words::obstacleBriefly(what), (words::obstacle(what, obstacle.detail) + u' ' + words::whatHelps(what, true)).trimmed());
        return;
    }
    Leaving wish { .question = u"Encrypt your sign-ins?"_s, .button = u"Encrypt"_s, .details = words::beforeEncrypting() };
#ifndef Q_OS_WIN
    wish.pages = everyPage();
    wish.downloads = m_running.size();
#endif
    wish.then = [this, vault]
    {
        if (!vault->mayChange() || protection().isChanging || protection().isWanted()) { return; }
        m_vaultAsked.start();
        m_isSavingKey = true;
        vault->turnOn();
        scheduleRender();
    };
    askIfBusy(wish);
}

void HubApp::onEncrypted(bool isDone)
{
    const bool wasQuick = m_vaultAsked.isValid() && !m_vaultAsked.hasExpired(AtOnceMs);
    m_vaultAsked.invalidate();
    scheduleRender();
    if (!isDone) { tellHindrance(words::notEncryptedBriefly(), words::notEncrypted()); return; }
#ifdef Q_OS_WIN
    Q_UNUSED(wasQuick)
    if (ProfileStore* const store = m_options.vault->store()) { m_engine->keepWith(*store); }
#else
    restartForVault(wasQuick);
#endif
}

void HubApp::onRoomFound(qint64 missing, const QStringList& damaged)
{
    if (!m_vaultAsked.isValid()) { return; }
    m_vaultAsked.invalidate();
    scheduleRender();
    if (missing > 0) { tellHindrance(words::noRoomBriefly(), words::roomToDecrypt(missing)); return; }
    askIfBusy({ .question = u"Stop encrypting your sign-ins?"_s, .button = u"Stop encrypting"_s,
                .details = words::beforeDecrypting(protection().key == DiskProtection::Key::Passphrase, namesIn(damaged)), .pages = everyPage(), .downloads = m_running.size(),
                .then = [this] { stopEncrypting(); } });
}

void HubApp::stopEncrypting()
{
    ProfileVault* const vault = m_options.vault;
    if (!vault->mayChange() || protection().isChanging || !protection().isWanted()) { return; }
    m_wasAskedToStop = protection().isOn();                 // There is nothing to say about what never came to be.
    m_vaultAsked.start();
    m_isSavingKey = true;
    vault->turnOff();
    scheduleRender();
}

void HubApp::onDecrypting(bool needsStart)
{
    const bool wasQuick = m_vaultAsked.isValid() && !m_vaultAsked.hasExpired(AtOnceMs);
    m_vaultAsked.invalidate();
    scheduleRender();
    if (needsStart) { restartForVault(wasQuick && m_wasAskedToStop); }
    else if (protection().isWanted()) { tellHindrance(words::notDecryptedBriefly(), words::notDecrypted(u"the folder can't be written"_s)); }
}

/** `isAsked`: just now, whether anything would be lost. */
void HubApp::restartForVault(bool isAsked)
{
    const bool isHidden = dockMode() ? !m_dock : !m_main || !m_main->isVisible();
    const auto restart = [this, isHidden] { leaveNow([this, isHidden] { emit restartRequested(isHidden); }); };
    if (isAsked) { restart(); return; }
    askIfBusy({ .question = u"Restart Comms Hub?"_s, .button = u"Restart"_s,
                .details = { m_options.vault->state().isLeaving ? u"Then it decrypts your sign-ins."_s : u"Then it encrypts your sign-ins."_s },
                .pages = everyPage(), .downloads = m_running.size(), .then = restart });
}

// --------------------------------------------------------------------------------------------------------------- passphrase

void HubApp::askForPassphrase(PassphraseStep step)
{
    ProfileVault* const vault = m_options.vault;
    if (!vault || !vault->mayChange() || m_keyStep || m_vaultAsked.isValid() || vault->state().isLeaving) { return; }
    if (m_passphraseBox && m_passphraseBox->isVisible())    // One that was closed just now is about to go.
    {
        m_passphraseBox->raise();
        m_passphraseBox->activateWindow();
        return;
    }
    m_passphraseBox = new PassphraseBox(step, hostWindow());
    m_passphraseBox->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_passphraseBox, &PassphraseBox::entered, this, [this, vault, step](const QString& now, const QString& next)
    {
        m_keyStep = step;
        if (step == PassphraseStep::Remove) { vault->useThisComputer(secretFrom(now)); }
        else { vault->usePassphrase(secretFrom(next), secretFrom(now)); }
        scheduleRender();
    });
    m_passphraseBox->open();
}

void HubApp::onKeyChanged(VaultChange result)
{
    if (!m_keyStep) { return; }
    const PassphraseStep step = *std::exchange(m_keyStep, std::nullopt);
    scheduleRender();
    const bool isDone = result == VaultChange::Done;
    const QString text = isDone ? words::keyChanged(step) : words::keyNotChanged(step, result == VaultChange::WrongPassphrase);
    if (m_passphraseBox && !isDone) { m_passphraseBox->refuse(text); return; }
    if (m_passphraseBox) { m_passphraseBox->succeed(); }
    showStatus(text, isDone ? Tone::Info : Tone::Error);
}

} // namespace hub
