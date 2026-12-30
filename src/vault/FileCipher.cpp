/**
 * @file FileCipher.cpp
 * @brief See FileCipher.h.
 */
#include "vault/FileCipher.h"

#include "vault/CryptoMemory.h"

#include <openssl/evp.h>

#include <algorithm>
#include <cstring>

namespace hub
{

namespace
{

// 0 to 5: the name. 6 and 7: the version. 8 to 11: the key. 12 to 15: zeros. 16 to 47: the salt. The lowest byte first.
constexpr std::uint8_t Name[6] = { 'C', 'H', 'U', 'B', 'v', '1' };
constexpr std::size_t VersionAt = 6;
constexpr std::size_t KeyAt = 8;
constexpr std::size_t SaltAt = 16;
constexpr unsigned Version = 1;
static_assert(SaltAt + crypto::FileSaltBytes == FileHeader::UsedBytes);

bool isZero(const std::uint8_t* block)
{
    return std::all_of(block, block + FileCipher::BlockBytes, [](std::uint8_t byte) { return byte == 0; });
}

} // namespace

void FileHeader::write(std::uint8_t (&out)[Bytes]) const noexcept
{
    std::memset(out, 0, Bytes);
    std::memcpy(out, Name, sizeof Name);
    out[VersionAt] = Version;
    for (std::size_t i = 0; i < sizeof key; ++i) { out[KeyAt + i] = std::uint8_t(key >> (8 * i)); }
    std::memcpy(out + SaltAt, salt.data(), salt.size());
}

FileHeader::Reading FileHeader::read(const std::uint8_t (&bytes)[UsedBytes], FileHeader& out) noexcept
{
    if (std::memcmp(bytes, Name, sizeof Name) != 0) { return Reading::Lost; }
    const unsigned version = bytes[VersionAt] + 256u * bytes[VersionAt + 1];
    if (version > Version) { return Reading::Newer; }
    out.key = 0;
    for (std::size_t i = 0; i < sizeof out.key; ++i) { out.key |= std::uint32_t(bytes[KeyAt + i]) << (8 * i); }
    std::memcpy(out.salt.data(), bytes + SaltAt, out.salt.size());
    if (version == 0 || out.key == 0) { return Reading::Lost; } // The file was cut off within these bytes.
    return Reading::Ours;
}

struct FileCipher::Contexts
{
    Contexts() : encrypt(EVP_CIPHER_CTX_new()), decrypt(EVP_CIPHER_CTX_new()) {}
    ~Contexts()                                             // Overwrites the keys in them.
    {
        EVP_CIPHER_CTX_free(encrypt);
        EVP_CIPHER_CTX_free(decrypt);
    }
    Contexts(const Contexts&) = delete;
    Contexts& operator=(const Contexts&) = delete;

    EVP_CIPHER_CTX* encrypt;
    EVP_CIPHER_CTX* decrypt;
};

FileCipher::FileCipher(const SecretKey& master, const crypto::FileSalt& salt)
{
    struct Both
    {
        ~Both() { wipe(bytes, sizeof bytes); }
        std::uint8_t bytes[2 * SecretKey::Bytes];
    };
    Both both;
    for (std::uint8_t number = 1; number <= 2; ++number)
    {
        SecretKey half;
        if (!crypto::fileKey(master, salt, number, half)) { return; }
        std::memcpy(both.bytes + (number - 1) * SecretKey::Bytes, half.data(), SecretKey::Bytes);
    }
    auto contexts = std::make_unique<Contexts>();
    if (contexts->encrypt && contexts->decrypt
        && EVP_CipherInit_ex(contexts->encrypt, EVP_aes_256_xts(), nullptr, both.bytes, nullptr, 1) == 1
        && EVP_CipherInit_ex(contexts->decrypt, EVP_aes_256_xts(), nullptr, both.bytes, nullptr, 0) == 1)
    {
        m_contexts = std::move(contexts);
    }
}

FileCipher::~FileCipher() = default;
FileCipher::FileCipher(FileCipher&&) noexcept = default;
FileCipher& FileCipher::operator=(FileCipher&&) noexcept = default;

bool FileCipher::run(bool encrypt, std::uint8_t* data, std::uint64_t at, std::size_t bytes)
{
    if (!m_contexts || at % UnitBytes || bytes % BlockBytes) { return false; }
    crypto::mustBeOurs(data, bytes);
    EVP_CIPHER_CTX* const context = encrypt ? m_contexts->encrypt : m_contexts->decrypt;
    for (std::size_t done = 0; done < bytes; done += UnitBytes)
    {
        std::uint8_t number[16] {};
        const std::uint64_t unit = (at + done) / UnitBytes;
        for (std::size_t i = 0; i < sizeof unit; ++i) { number[i] = std::uint8_t(unit >> (8 * i)); }
        const int length = int(std::min(UnitBytes, bytes - done));
        int written = 0;
        if (EVP_CipherInit_ex(context, nullptr, nullptr, nullptr, number, -1) != 1
            || EVP_CipherUpdate(context, data + done, &written, data + done, length) != 1 || written != length)
        {
            return false;
        }
    }
    return true;
}

bool FileCipher::encrypt(std::uint8_t* data, std::uint64_t at, std::size_t bytes)
{
    return run(true, data, at, bytes);
}

bool FileCipher::decrypt(std::uint8_t* data, std::uint64_t at, std::size_t bytes)
{
    // Unit by unit, so that this needs no memory of its own.
    for (std::size_t from = 0; from < bytes; from += UnitBytes)
    {
        const std::size_t length = std::min(UnitBytes, bytes - from);
        bool holes[UnitBytes / BlockBytes] {};
        for (std::size_t i = 0; i < length / BlockBytes; ++i) { holes[i] = isZero(data + from + i * BlockBytes); }
        if (!run(false, data + from, at + from, length)) { return false; }
        for (std::size_t i = 0; i < length / BlockBytes; ++i)
        {
            if (holes[i]) { std::memset(data + from + i * BlockBytes, 0, BlockBytes); }
        }
    }
    return true;
}

} // namespace hub
