/**
 * @file Passphrase.cpp
 * @brief See Passphrase.h.
 */
#include "vault/Passphrase.h"

#include "vault/Crypto.h"

#include <cstring>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr QLatin1StringView Argon2id { "argon2id" };
constexpr QLatin1StringView Pbkdf2 { "pbkdf2-sha512" };

QJsonObject toJson(const crypto::Stretching& how)
{
    QJsonObject json { { "by"_L1, "passphrase"_L1 } };
    if (how.kind == crypto::Stretching::Kind::Argon2id)
    {
        json.insert("kdf"_L1, Argon2id);
        json.insert("memoryKb"_L1, qint64(how.memoryKb));
        json.insert("passes"_L1, qint64(how.passes));
        json.insert("lanes"_L1, qint64(how.lanes));
    }
    else
    {
        json.insert("kdf"_L1, Pbkdf2);
        json.insert("rounds"_L1, qint64(how.passes));
    }
    json.insert("salt"_L1, QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(how.salt.data()), qsizetype(how.salt.size())).toBase64()));
    return json;
}

/** False: this is nothing that stretch() should be let loose on. */
bool fromJson(const QJsonObject& json, crypto::Stretching& how)
{
    const auto number = [&](QLatin1StringView name) { return std::uint32_t(qBound(qint64(0), json.value(name).toInteger(), qint64(0xffffffff))); };
    const QString kdf = json.value("kdf"_L1).toString();
    const QByteArray salt = QByteArray::fromBase64(json.value("salt"_L1).toString().toLatin1());
    if ((kdf != Argon2id && kdf != Pbkdf2) || std::size_t(salt.size()) != how.salt.size()) { return false; }
    how.kind = kdf == Argon2id ? crypto::Stretching::Kind::Argon2id : crypto::Stretching::Kind::Pbkdf2Sha512;
    how.memoryKb = number("memoryKb"_L1);
    how.passes = number(kdf == Argon2id ? "passes"_L1 : "rounds"_L1);
    how.lanes = number("lanes"_L1);
    std::memcpy(how.salt.data(), salt.constData(), how.salt.size());
    return crypto::isBearable(how);
}

/** What it shares with others is overwritten there, too, and nothing is copied for it. */
template <class Text>
void wipeText(const Text& text)
{
    using Letter = typename Text::value_type;
    wipe(const_cast<Letter*>(text.constData()), std::size_t(text.size()) * sizeof(Letter));
}

} // namespace

SecretText secretFrom(const QString& typed)
{
    return SecretText(reinterpret_cast<const char16_t*>(typed.utf16()), std::size_t(typed.size()));
}

Passphrase::Passphrase(const SecretText& text)
{
    if (text.empty()) { return; }
    const QString typed(reinterpret_cast<const QChar*>(text.data()), qsizetype(text.size()));
    const QString composed = typed.normalized(QString::NormalizationForm_KC);
    const QByteArray bytes = composed.toUtf8();
    m_text.assign(bytes.constData(), std::size_t(bytes.size()));
    wipeText(typed);
    wipeText(composed);
    wipeText(bytes);
}

bool Passphrase::keep(const QString&, SecretKey& key, QJsonObject& unlock)
{
    crypto::Stretching how;
    if (m_text.empty() || !crypto::newStretching(how) || !crypto::stretch(m_text, how, key)) { return false; }
    unlock = toJson(how);
    return true;
}

KeyAnswer Passphrase::fetch(const QString&, const QJsonObject& unlock, const KeyCheck& fits, SecretKey& key)
{
    crypto::Stretching how;
    if (m_text.empty()) { return KeyAnswer::NotThere; }
    SecretKey made;
    if (!fromJson(unlock, how) || !crypto::stretch(m_text, how, made)) { return KeyAnswer::NoAnswer; }
    if (!fits(made)) { return KeyAnswer::Wrong; }
    key = made;
    return KeyAnswer::Here;
}

} // namespace hub
