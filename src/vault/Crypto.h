/**
 * @file Crypto.h
 * @brief The few things we need of the system's cryptography: libcrypto on Linux, CNG on Windows. Without Qt.
 *
 * Every function returns false when the library could not do it, and then nobody may use what is in `out`. They work in memory
 * only. All but stretch() take microseconds.
 */
#pragma once

#include "vault/SecretKey.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace hub::crypto
{

constexpr std::size_t NonceBytes = 12;
constexpr std::size_t TagBytes = 16;
constexpr std::size_t FileSaltBytes = 32;

using Nonce = std::array<std::uint8_t, NonceBytes>;
using FileSalt = std::array<std::uint8_t, FileSaltBytes>;

[[nodiscard]] bool random(void* out, std::size_t bytes);

/** The key of one file: HMAC-SHA256(master, salt || number). `number` tells the keys of the same file apart, from 1. */
[[nodiscard]] bool fileKey(const SecretKey& master, const FileSalt& salt, std::uint8_t number, SecretKey& out);

/** AES-256-GCM. `out` gets `bytes` and the tag behind them, and may be `plain` itself. Never twice the same nonce with a key.
 *  `with` is not hidden, but open() needs exactly the same. */
[[nodiscard]] bool seal(const SecretKey& key, const Nonce& nonce, std::string_view with, const std::uint8_t* plain, std::size_t bytes,
                        std::uint8_t* out);
/** `bytes` counts the tag. `out` gets TagBytes less, and may be `sealed` itself. False: another key, or somebody has changed it. */
[[nodiscard]] bool open(const SecretKey& key, const Nonce& nonce, std::string_view with, const std::uint8_t* sealed, std::size_t bytes,
                        std::uint8_t* out);

/** How a passphrase becomes a key. The numbers come from a file, so stretch() refuses what would take minutes or all memory. */
struct Stretching
{
    enum class Kind { Argon2id, Pbkdf2Sha512 };

    Kind kind = Kind::Argon2id;
    std::uint32_t memoryKb = 0;                             ///< Argon2id only, like `lanes`.
    std::uint32_t passes = 0;                               ///< The rounds of PBKDF2.
    std::uint32_t lanes = 0;
    std::array<std::uint8_t, 16> salt {};
};

/** What this system does best, with a new salt. */
[[nodiscard]] bool newStretching(Stretching& out);
/** Meant to be slow: 0.1 to 1 s with the numbers of newStretching(). */
[[nodiscard]] bool stretch(std::string_view passphrase, const Stretching& how, SecretKey& out);

/** The bounds, for both systems. */
inline bool isBearable(const Stretching& how) noexcept
{
    if (how.kind == Stretching::Kind::Pbkdf2Sha512) { return how.passes >= 1 && how.passes <= 20'000'000; }
    return how.lanes >= 1 && how.lanes <= 16 && how.passes >= 1 && how.passes <= 20 && how.memoryKb >= 8 * how.lanes && how.memoryKb <= 1024 * 1024;
}

} // namespace hub::crypto
