/**
 * @file Dpapi.cpp
 * @brief See Dpapi.h.
 */
#include "vault/Dpapi.h"

#include <qt_windows.h>

#include <dpapi.h>

#include <cstring>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Tells our data from that of other programs. No secret. */
DATA_BLOB purpose()
{
    static BYTE text[] = "Comms Hub vault 1";
    return { sizeof text - 1, text };
}

bool unprotect(const QByteArray& guarded, SecretKey& key)
{
    DATA_BLOB in { DWORD(guarded.size()), reinterpret_cast<BYTE*>(const_cast<char*>(guarded.constData())) };
    DATA_BLOB with = purpose();
    DATA_BLOB out {};
    if (guarded.isEmpty() || !CryptUnprotectData(&in, nullptr, &with, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) { return false; }
    const bool isKey = out.cbData == SecretKey::Bytes;
    if (isKey) { std::memcpy(key.data(), out.pbData, SecretKey::Bytes); }
    wipe(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return isKey;
}

} // namespace

bool Dpapi::keep(const QString&, SecretKey& key, QJsonObject& unlock)
{
    DATA_BLOB in { DWORD(SecretKey::Bytes), key.data() };
    DATA_BLOB with = purpose();
    DATA_BLOB out {};
    if (!CryptProtectData(&in, nullptr, &with, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) { return false; }
    const QByteArray guarded(reinterpret_cast<const char*>(out.pbData), qsizetype(out.cbData));
    LocalFree(out.pbData);
    SecretKey again;
    if (!unprotect(guarded, again) || !(again == key)) { return false; }
    unlock = { { "by"_L1, "windows"_L1 }, { "protected"_L1, QString::fromLatin1(guarded.toBase64()) } };
    return true;
}

KeyAnswer Dpapi::fetch(const QString&, const QJsonObject& unlock, const KeyCheck& fits, SecretKey& key)
{
    SecretKey found;
    if (!unprotect(QByteArray::fromBase64(unlock.value("protected"_L1).toString().toLatin1()), found)) { return KeyAnswer::NotThere; }
    if (!fits(found)) { return KeyAnswer::Wrong; }
    key = found;
    return KeyAnswer::Here;
}

} // namespace hub
