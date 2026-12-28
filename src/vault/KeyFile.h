/**
 * @file KeyFile.h
 * @brief The key in a file of its own, outside of the data folder, for systems without a keyring.
 */
#pragma once

#include "vault/KeyStore.h"

#include <QStringList>

namespace hub
{

class KeyFile final : public KeyStore
{
public:
    /** Each is what stands before "<id>.key". keep() writes to the first that can be written to. fetch() and forget() look at all
     *  of them, and first at the one in `unlock`. */
    explicit KeyFile(QStringList places) : m_places(std::move(places)) {}

    bool keep(const QString& vault, SecretKey& key, QJsonObject& unlock) override;
    KeyAnswer fetch(const QString& vault, const QJsonObject& unlock, const KeyCheck& fits, SecretKey& key) override;
    bool forget(const QString& vault, const QJsonObject& unlock) override;

private:
    QStringList filesOf(const QString& vault, const QJsonObject& unlock) const;

    QStringList m_places;
};

} // namespace hub
