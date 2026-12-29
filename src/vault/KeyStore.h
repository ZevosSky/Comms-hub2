/**
 * @file KeyStore.h
 * @brief The places where the key is kept that opens vault.json.
 *
 * | "by"         | Class         | What else is in "unlock"                                        | Waits for                          |
 * | ------------ | ------------- | --------------------------------------------------------------- | ---------------------------------- |
 * | "file"       | KeyFile       | "file": where it was put. "trial": see VaultKeeper.h            | the disk                           |
 * | "keyring"    | SecretService | "service": "gnome", "kwallet" or "other"                        | the keyring, and for the user      |
 * | "windows"    | Dpapi         | "protected": the key as CryptProtectData gives it back          | Windows, mostly milliseconds       |
 * | "passphrase" | Passphrase    | "kdf", its numbers and "salt"                                   | the processor, 0.1 to 1 s          |
 *
 * So none of this belongs on the thread of the windows. Vault.h has what does.
 */
#pragma once

#include "vault/SecretKey.h"

#include <QJsonObject>
#include <QString>

#include <functional>

namespace hub
{

enum class KeyAnswer
{
    Here,
    NotThere,                                               ///< The place answers and does not have it.
    Wrong,                                                  ///< It has one that does not open this vault.
    NoAnswer,                                               ///< Silent, gone, or not on this system.
    Refused,                                                ///< The user has closed the question.
};

/** How long a keyring may keep us waiting. */
struct KeyringPatience
{
    int quickMs = 3000;                                     ///< For everything that asks nobody: as long as one connection may take.
    int appearMs = 20'000;                                  ///< When the key is needed: after signing in the keyring may still be on its way.
    int questionMs = 600'000;                               ///< For the user, when it is locked.
    /** The desktop's own window has come (true), or has gone again. On the thread that waits for it. */
    std::function<void(bool open)> onQuestion {};
};

/** Whether a key opens the vault. */
using KeyCheck = std::function<bool(const SecretKey&)>;

class KeyStore
{
public:
    virtual ~KeyStore() = default;

    /** Puts it there, and has read it again when it returns true. `unlock` becomes what fetch() needs. Asks nobody anything.
     *  A passphrase makes its own key, which is then in `key`. */
    virtual bool keep(const QString& vault, SecretKey& key, QJsonObject& unlock) = 0;
    virtual KeyAnswer fetch(const QString& vault, const QJsonObject& unlock, const KeyCheck& fits, SecretKey& key) = 0;
    /** True: it is surely gone. Asks nobody anything either. */
    virtual bool forget(const QString& vault, const QJsonObject& unlock) = 0;
};

} // namespace hub
