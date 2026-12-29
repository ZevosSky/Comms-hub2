/**
 * @file CryptoOpenSsl.cpp
 * @brief See Crypto.h. libcrypto 3.2 or later, which Qt's own encryption for the network uses as well.
 */
#include "vault/Crypto.h"

#include "vault/CryptoMemory.h"

#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>

#include <cstring>
#include <memory>

namespace hub::crypto
{

namespace
{

/** The library counts in int. */
constexpr std::size_t MostAtOnce = std::size_t(1) << 30;

struct Free
{
    void operator()(EVP_CIPHER_CTX* context) const { EVP_CIPHER_CTX_free(context); }
    void operator()(EVP_KDF* kdf) const { EVP_KDF_free(kdf); }
    void operator()(EVP_KDF_CTX* context) const { EVP_KDF_CTX_free(context); }
};

const unsigned char* bytesOf(std::string_view text) { return reinterpret_cast<const unsigned char*>(text.data()); }

/** Ready for the contents. Null: it could not. */
std::unique_ptr<EVP_CIPHER_CTX, Free> begin(const SecretKey& key, const Nonce& nonce, std::string_view with, bool encrypt)
{
    std::unique_ptr<EVP_CIPHER_CTX, Free> context(EVP_CIPHER_CTX_new());
    int done = 0;
    static_assert(NonceBytes == 12);                        // What the library expects without being told.
    const bool isReady = context && EVP_CipherInit_ex(context.get(), EVP_aes_256_gcm(), nullptr, key.data(), nonce.data(), encrypt) == 1
        && EVP_CipherUpdate(context.get(), nullptr, &done, bytesOf(with), int(with.size())) == 1;
    if (!isReady) { context.reset(); }
    return context;
}

} // namespace

bool random(void* out, std::size_t bytes)
{
    mustBeOurs(out, bytes);
    return bytes <= MostAtOnce && RAND_bytes(static_cast<unsigned char*>(out), int(bytes)) == 1;
}

bool fileKey(const SecretKey& master, const FileSalt& salt, std::uint8_t number, SecretKey& out)
{
    std::array<std::uint8_t, FileSaltBytes + 1> text {};
    std::memcpy(text.data(), salt.data(), salt.size());
    text.back() = number;
    unsigned length = 0;
    return HMAC(EVP_sha256(), master.data(), int(SecretKey::Bytes), text.data(), text.size(), out.data(), &length) && length == SecretKey::Bytes;
}

bool seal(const SecretKey& key, const Nonce& nonce, std::string_view with, const std::uint8_t* plain, std::size_t bytes, std::uint8_t* out)
{
    if (bytes > MostAtOnce) { return false; }
    mustBeOurs(plain, bytes);
    mustBeOurs(out, bytes + TagBytes);
    const auto context = begin(key, nonce, with, true);
    int done = 0;
    int rest = 0;
    return context && EVP_EncryptUpdate(context.get(), out, &done, plain, int(bytes)) == 1 && std::size_t(done) == bytes
        && EVP_EncryptFinal_ex(context.get(), out + bytes, &rest) == 1 && rest == 0
        && EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_AEAD_GET_TAG, int(TagBytes), out + bytes) == 1;
}

bool open(const SecretKey& key, const Nonce& nonce, std::string_view with, const std::uint8_t* sealed, std::size_t bytes, std::uint8_t* out)
{
    if (bytes < TagBytes || bytes > MostAtOnce) { return false; }
    const auto context = begin(key, nonce, with, false);
    const std::size_t length = bytes - TagBytes;
    mustBeOurs(sealed, bytes);
    mustBeOurs(out, length);
    std::array<std::uint8_t, TagBytes> tag;
    std::memcpy(tag.data(), sealed + length, tag.size());
    int done = 0;
    int rest = 0;
    const bool isOurs = context && EVP_DecryptUpdate(context.get(), out, &done, sealed, int(length)) == 1 && std::size_t(done) == length
        && EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_AEAD_SET_TAG, int(TagBytes), tag.data()) == 1
        && EVP_DecryptFinal_ex(context.get(), out + length, &rest) == 1;
    if (!isOurs) { wipe(out, length); }                     // It has been written already, and is nothing that anybody may use.
    return isOurs;
}

bool newStretching(Stretching& out)
{
    out = { Stretching::Kind::Argon2id, 64 * 1024, 3, 1, {} };
    return random(out.salt.data(), out.salt.size());
}

bool stretch(std::string_view passphrase, const Stretching& how, SecretKey& out)
{
    if (!isBearable(how) || passphrase.size() > MostAtOnce) { return false; }
    if (how.kind == Stretching::Kind::Pbkdf2Sha512)
    {
        return PKCS5_PBKDF2_HMAC(passphrase.data(), int(passphrase.size()), how.salt.data(), int(how.salt.size()), int(how.passes), EVP_sha512(),
                                 int(SecretKey::Bytes), out.data()) == 1;
    }
    const std::unique_ptr<EVP_KDF, Free> kdf(EVP_KDF_fetch(nullptr, "ARGON2ID", nullptr));
    const std::unique_ptr<EVP_KDF_CTX, Free> context(kdf ? EVP_KDF_CTX_new(kdf.get()) : nullptr);
    std::uint32_t memory = how.memoryKb;
    std::uint32_t passes = how.passes;
    std::uint32_t lanes = how.lanes;
    const OSSL_PARAM parameters[] = {
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<char*>(passphrase.data()), passphrase.size()),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<std::uint8_t*>(how.salt.data()), how.salt.size()),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &memory),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &passes),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_construct_end(),
    };
    return context && EVP_KDF_derive(context.get(), out.data(), SecretKey::Bytes, parameters) == 1;
}

} // namespace hub::crypto
