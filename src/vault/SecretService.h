/**
 * @file SecretService.h
 * @brief The key in the desktop's keyring (org.freedesktop.secrets): GNOME, KDE, KeePassXC.
 *
 * WHO IS ASKED. keep(), look() and forget() never bring up a question. fetch() may: when the keyring is locked, the desktop's own
 * window comes, once, and has as long as the user needs, up to KeyringPatience::questionMs. KWallet calls an open wallet locked
 * until a program has asked for it, so there its own interface is asked first whether anybody would see a window.
 *
 * Every call has a connection of its own to the bus, so what it reads does not come out of anybody's memory of what was written.
 * The session with the keyring is not encrypted: whoever may listen on this bus may also ask the keyring.
 */
#pragma once

#include "vault/KeyStore.h"

#include <atomic>

namespace hub
{

class SecretService final : public KeyStore
{
public:
    struct Look
    {
        KeyAnswer answer = KeyAnswer::NoAnswer;             ///< NoAnswer also when it is locked.
        QString instance;                                   ///< Another one after the keyring was started again. Empty: unknown.
    };

    /** `stop`: from then on nothing waits any longer. It has to outlive this. */
    explicit SecretService(const std::atomic<bool>& stop, KeyringPatience patience = {}) : m_stop(stop), m_patience(patience) {}

    /** Only in an unlocked default keyring that outlives the session. `unlock` also gets "instance", see Look. */
    bool keep(const QString& vault, SecretKey& key, QJsonObject& unlock) override;
    KeyAnswer fetch(const QString& vault, const QJsonObject& unlock, const KeyCheck& fits, SecretKey& key) override;
    bool forget(const QString& vault, const QJsonObject& unlock) override;
    Look look(const QString& vault, const KeyCheck& fits);

    /** Whether the keyring that the key was found in lies on the disk without a password. Only GNOME has that. */
    bool hasNoPassword() const { return m_hasNoPassword; }

private:
    const std::atomic<bool>& m_stop;
    const KeyringPatience m_patience;
    bool m_hasNoPassword = false;
};

} // namespace hub
