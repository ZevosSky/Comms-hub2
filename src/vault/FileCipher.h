/**
 * @file FileCipher.h
 * @brief A file as it lies in the encrypted folder on Linux: its header, its length and its contents. Without Qt, no system calls.
 *
 * THE FILE. HeaderBytes with what FileHeader says and zeros behind it, then the contents in AES-256-XTS. Every BlockBytes stand
 * for themselves, so a power cut does to this file what it does to a plain one and no more. BlockBytes of zeros are a hole.
 *
 * ITS LENGTH says how long the contents are, so there is no field that would have to be written as well. The contents take up whole
 * blocks. If the last one is not full, as many bytes follow as it has: 16(k + 1) + r for 16k + r. What they are does not matter.
 *
 * Nothing here tells whether somebody has changed the contents. Whoever can write there could change a plain profile, too.
 */
#pragma once

#include "vault/Crypto.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace hub
{

struct FileHeader
{
    static constexpr std::size_t Bytes = 4096;
    /** How many of them have to be read. */
    static constexpr std::size_t UsedBytes = 48;

    enum class Reading
    {
        Ours,
        /** Zeros, or anything else that we never write: this block has not reached the disk, and nobody can read the rest any more.
         *  Shown as zeros, the browser gets over it. A file that cannot be opened it does not get over. */
        Lost,
        /** Of a later version of Comms Hub. Hands off. */
        Newer,
    };

    std::uint32_t key = 0;                                  ///< The number of the master key. One that we don't have: hands off, too.
    crypto::FileSalt salt {};

    /** For a new file. False: there was no salt to be had. */
    [[nodiscard]] static bool make(std::uint32_t key, FileHeader& out) { out.key = key; return crypto::random(out.salt.data(), out.salt.size()); }
    void write(std::uint8_t (&out)[Bytes]) const noexcept;
    static Reading read(const std::uint8_t (&bytes)[UsedBytes], FileHeader& out) noexcept;
};

/** The contents. Not for two threads at once. */
class FileCipher
{
public:
    static constexpr std::size_t UnitBytes = 4096;
    static constexpr std::size_t BlockBytes = 16;

    FileCipher(const SecretKey& master, const crypto::FileSalt& salt);
    ~FileCipher();
    FileCipher(FileCipher&&) noexcept;
    FileCipher& operator=(FileCipher&&) noexcept;

    bool isReady() const noexcept { return m_contexts != nullptr; }

    /** In place. `at` is where it belongs in the contents, a multiple of UnitBytes, and `bytes` a multiple of BlockBytes. Whoever
     *  wants a block in the middle of a unit begins with the unit and takes no notice of what is before the block. */
    [[nodiscard]] bool encrypt(std::uint8_t* data, std::uint64_t at, std::size_t bytes);
    [[nodiscard]] bool decrypt(std::uint8_t* data, std::uint64_t at, std::size_t bytes); ///< Holes stay zeros.

    static constexpr std::uint64_t storedLength(std::uint64_t length) noexcept
    {
        return FileHeader::Bytes + (length % BlockBytes ? length + BlockBytes : length);
    }
    /** Also of a file that was cut off anywhere. */
    static constexpr std::uint64_t plainLength(std::uint64_t stored) noexcept
    {
        if (stored < FileHeader::Bytes + BlockBytes) { return 0; }
        const std::uint64_t length = stored - FileHeader::Bytes;
        return length % BlockBytes ? length - BlockBytes : length;
    }

private:
    struct Contexts;
    bool run(bool encrypt, std::uint8_t* data, std::uint64_t at, std::size_t bytes);

    std::unique_ptr<Contexts> m_contexts;
};

} // namespace hub
