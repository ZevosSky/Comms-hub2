/**
 * @file Dpapi.h
 * @brief Windows keeps the key for the user's account. It lies in vault.json, and only this account can open it.
 */
#pragma once

#include "vault/KeyStore.h"

namespace hub
{

class Dpapi final : public KeyStore
{
public:
    bool keep(const QString& vault, SecretKey& key, QJsonObject& unlock) override;
    KeyAnswer fetch(const QString& vault, const QJsonObject& unlock, const KeyCheck& fits, SecretKey& key) override;
    bool forget(const QString&, const QJsonObject&) override { return true; } ///< It goes with what vault.json said.
};

} // namespace hub
