/**
 * @file CryptoCng.cpp
 * @brief See Crypto.h. Windows' own cryptography. There is no Argon2id in it.
 */
#include "vault/Crypto.h"

#include <windows.h>

#include <bcrypt.h>

#include <cstring>

namespace hub::crypto
{

namespace
{

constexpr std::size_t MostAtOnce = std::size_t(1) << 30;

/** Opening one takes longer than what it is used for, so each stays open as long as the program runs. */
BCRYPT_ALG_HANDLE algorithm(LPCWSTR name, ULONG flags, bool isGcm = false)
{
    BCRYPT_ALG_HANDLE handle = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&handle, name, nullptr, flags))) { return nullptr; }
    if (isGcm && !BCRYPT_SUCCESS(BCryptSetProperty(handle, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<LPWSTR>(BCRYPT_CHAIN_MODE_GCM)),
                                                   sizeof(BCRYPT_CHAIN_MODE_GCM), 0)))
    {
        BCryptCloseAlgorithmProvider(handle, 0);
        return nullptr;
    }
    return handle;
}

BCRYPT_ALG_HANDLE hmac(LPCWSTR hash) { return algorithm(hash, BCRYPT_ALG_HANDLE_HMAC_FLAG); }

/** The functions take no const, although they change nothing. */
template <class T>
PUCHAR input(const T* data) { return const_cast<PUCHAR>(reinterpret_cast<const UCHAR*>(data)); }

bool gcm(bool encrypt, const SecretKey& key, const Nonce& nonce, std::string_view with, const std::uint8_t* from, std::size_t bytes, std::uint8_t* out,
         std::uint8_t* tag)
{
    static const BCRYPT_ALG_HANDLE aes = algorithm(BCRYPT_AES_ALGORITHM, 0, true);
    BCRYPT_KEY_HANDLE handle = nullptr;
    if (!aes || !BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(aes, &handle, nullptr, 0, input(key.data()), ULONG(SecretKey::Bytes), 0))) { return false; }
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = input(nonce.data());
    info.cbNonce = ULONG(nonce.size());
    info.pbAuthData = input(with.data());
    info.cbAuthData = ULONG(with.size());
    info.pbTag = tag;
    info.cbTag = ULONG(TagBytes);
    ULONG done = 0;
    const NTSTATUS result = encrypt ? BCryptEncrypt(handle, input(from), ULONG(bytes), &info, nullptr, 0, out, ULONG(bytes), &done, 0)
                                    : BCryptDecrypt(handle, input(from), ULONG(bytes), &info, nullptr, 0, out, ULONG(bytes), &done, 0);
    BCryptDestroyKey(handle);
    return BCRYPT_SUCCESS(result) && done == bytes;
}

} // namespace

bool random(void* out, std::size_t bytes)
{
    return bytes <= MostAtOnce && BCRYPT_SUCCESS(BCryptGenRandom(nullptr, static_cast<PUCHAR>(out), ULONG(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

bool fileKey(const SecretKey& master, const FileSalt& salt, std::uint8_t number, SecretKey& out)
{
    static const BCRYPT_ALG_HANDLE sha256 = hmac(BCRYPT_SHA256_ALGORITHM);
    std::array<std::uint8_t, FileSaltBytes + 1> text {};
    std::memcpy(text.data(), salt.data(), salt.size());
    text.back() = number;
    return sha256 && BCRYPT_SUCCESS(BCryptHash(sha256, input(master.data()), ULONG(SecretKey::Bytes), text.data(), ULONG(text.size()), out.data(),
                                               ULONG(SecretKey::Bytes)));
}

bool seal(const SecretKey& key, const Nonce& nonce, std::string_view with, const std::uint8_t* plain, std::size_t bytes, std::uint8_t* out)
{
    return bytes <= MostAtOnce && gcm(true, key, nonce, with, plain, bytes, out, out + bytes);
}

bool open(const SecretKey& key, const Nonce& nonce, std::string_view with, const std::uint8_t* sealed, std::size_t bytes, std::uint8_t* out)
{
    if (bytes < TagBytes || bytes > MostAtOnce) { return false; }
    const std::size_t length = bytes - TagBytes;
    std::array<std::uint8_t, TagBytes> tag;
    std::memcpy(tag.data(), sealed + length, tag.size());
    const bool isOurs = gcm(false, key, nonce, with, sealed, length, out, tag.data());
    if (!isOurs) { wipe(out, length); }
    return isOurs;
}

bool newStretching(Stretching& out)
{
    out = { Stretching::Kind::Pbkdf2Sha512, 0, 600'000, 0, {} };
    return random(out.salt.data(), out.salt.size());
}

bool stretch(std::string_view passphrase, const Stretching& how, SecretKey& out)
{
    static const BCRYPT_ALG_HANDLE sha512 = hmac(BCRYPT_SHA512_ALGORITHM);
    if (!isBearable(how) || how.kind != Stretching::Kind::Pbkdf2Sha512 || !sha512 || passphrase.size() > MostAtOnce) { return false; }
    return BCRYPT_SUCCESS(BCryptDeriveKeyPBKDF2(sha512, input(passphrase.data()), ULONG(passphrase.size()), input(how.salt.data()),
                                                ULONG(how.salt.size()), how.passes, out.data(), ULONG(SecretKey::Bytes), 0));
}

} // namespace hub::crypto
