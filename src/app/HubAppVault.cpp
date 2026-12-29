/**
 * @file HubAppVault.cpp
 * @brief What HubApp says about the encrypted profiles, and the passphrase. What happens to them is ProfileVault's.
 */
#include "app/HubApp.h"

#include "app/ProfileVault.h"
#include "core/ConfigStore.h"
#include "ui/Words.h"
#include "ui/dialogs/PassphraseBox.h"
#include "vault/Passphrase.h"

#include <QDir>

#include <utility>

namespace hub
{

namespace
{

/** Until then the free parts of the disk are likely to be written over anyway, on most of them. */
constexpr qint64 TracesDays = 30;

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

DiskProtection HubApp::protection() const
{
    DiskProtection now;
    if (!m_options.vault) { return now; }
    const VaultState& vault = m_options.vault->state();
    using State = DiskProtection::State;
    switch (vault.inClear)
    {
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
    now.isChanging = m_keyStep.has_value();
    now.waiting = namesIn(vault.waiting);
    now.left = namesIn(vault.leftInClear);
    now.neededBytes = vault.neededBytes;
    now.atQuit = namesIn(vault.onlyAtEnd);
    now.unreadable = namesIn(vault.unreadable);
    now.hasTraces = vault.clearedAt.isValid() && vault.clearedAt.daysTo(QDateTime::currentDateTime()) < TracesDays;
    return now;
}

void HubApp::askForPassphrase(PassphraseStep step)
{
    ProfileVault* const vault = m_options.vault;
    if (!vault || m_keyStep) { return; }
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
