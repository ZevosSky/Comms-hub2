/**
 * @file Passphrase.h
 * @brief A key that is nowhere: it is made from what the user types.
 */
#pragma once

#include "vault/KeyStore.h"
#include "vault/PrivateFile.h"

namespace hub
{

/** From a field that somebody has typed in. What the field itself has copied cannot be overwritten. */
SecretText secretFrom(const QString& typed);

class Passphrase final : public KeyStore
{
public:
    /** The same text gives the same key however the keyboard puts its accents together. */
    explicit Passphrase(const SecretText& text);

    bool keep(const QString& vault, SecretKey& key, QJsonObject& unlock) override;
    KeyAnswer fetch(const QString& vault, const QJsonObject& unlock, const KeyCheck& fits, SecretKey& key) override;
    bool forget(const QString&, const QJsonObject&) override { return true; }

private:
    SecretBytes m_text;                                     ///< Empty: the user has not been asked yet.
};

} // namespace hub
