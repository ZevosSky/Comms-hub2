/**
 * @file SecretKey.h
 * @brief A key that is overwritten when it goes. Without Qt, because the helper on Linux does without.
 */
#pragma once

#include "engine/common/SecretText.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace hub
{

/** 32 bytes. Every copy overwrites its own. */
class SecretKey
{
public:
    static constexpr std::size_t Bytes = 32;

    SecretKey() noexcept = default;                         ///< All zero, and not yet a key.
    SecretKey(const SecretKey&) noexcept = default;
    SecretKey& operator=(const SecretKey&) noexcept = default;
    ~SecretKey() { wipe(m_bytes, Bytes); }

    std::uint8_t* data() noexcept { return m_bytes; }
    const std::uint8_t* data() const noexcept { return m_bytes; }

    /** Takes as long for every pair of keys. */
    friend bool operator==(const SecretKey& a, const SecretKey& b) noexcept
    {
        unsigned different = 0;
        for (std::size_t i = 0; i < Bytes; ++i) { different |= unsigned(a.m_bytes[i] ^ b.m_bytes[i]); }
        return different == 0;
    }

private:
    std::uint8_t m_bytes[Bytes] {};
};

/** One of the keys that the profiles are encrypted with. Each file says in its header by its number which one it needs. */
struct MasterKey
{
    std::uint32_t id = 0;                                   ///< Never 0.
    SecretKey key;
};

/** Mostly one. The last one is for new files. */
using MasterKeys = std::vector<MasterKey>;

} // namespace hub
