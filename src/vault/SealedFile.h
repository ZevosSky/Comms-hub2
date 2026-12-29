/**
 * @file SealedFile.h
 * @brief One encrypted file that holds many bytes in a row, for SealedProfile. It is only ever written as a whole. Without Qt.
 *
 * THE FILE. HeaderBytes: "HUBSEAL2", the length of the header, the number of the master key and 32 bytes of salt. Then pieces: 4 bytes
 * with the length of the piece, the highest bit saying "this is the last one", and the piece itself in AES-256-GCM with its tag. The
 * number of a piece and whether it is the last one are its nonce, and the header is authenticated with every piece, so nobody can
 * change, swap or cut off anything unnoticed. The key is one of its own, made of the master key and the salt.
 */
#pragma once

#include "vault/Crypto.h"
#include "vault/Disk.h"

#include <array>
#include <memory>
#include <vector>

namespace hub
{

/** Overwritten when it goes: this is what lies in the profile, in the clear. */
using ClearBytes = std::vector<std::uint8_t, WipingAllocator<std::uint8_t>>;

struct SealedFile
{
    static constexpr std::size_t PieceBytes = 1024 * 1024;
    static constexpr std::size_t HeaderBytes = 48;
    using Header = std::array<std::uint8_t, HeaderBytes>;

    static crypto::Nonce nonce(std::uint64_t number, bool isLast) noexcept;
};

class SealedWriter
{
public:
    /** There may not be a file yet. */
    SealedWriter(const disk::Path& path, const MasterKey& key);

    bool add(const void* bytes, std::size_t count);
    /** What comes next is to be found in one piece. For at most PieceBytes. */
    bool keepTogether(std::size_t count) { return m_buffer.size() + count <= SealedFile::PieceBytes || writePiece(false); }
    /** Afterwards it is on the disk. False: it is not whole, and nobody may use it. */
    bool finish();
    int error() const { return m_error; }                   ///< Of the disk. 0: it was not the disk.

private:
    bool writePiece(bool isLast);
    bool fail(int error);

    disk::File m_file;
    SealedFile::Header m_header {};
    SecretKey m_key;
    ClearBytes m_buffer;
    std::uint64_t m_number = 0;
    int m_error = 0;
    bool m_isOk = false;
};

class SealedReader
{
public:
    enum class Problem
    {
        None,
        Disk,                                               ///< It could not be read. That may be over in a moment.
        Damaged,                                            ///< Cut off, changed, or never one of ours.
        NoKey,                                              ///< It needs a key that we don't have, or a later version of Comms Hub. Hands off.
    };
    /** Bytes that are used by several threads. They stay for as long as anybody has them. */
    struct Part
    {
        std::shared_ptr<const ClearBytes> piece;
        const std::uint8_t* data = nullptr;
        std::size_t bytes = 0;
    };

    SealedReader(const disk::Path& path, const MasterKeys& keys);

    /** Nothing is ever handed out that has been changed. After a false nothing more comes. */
    bool take(void* into, std::size_t count);
    /** What the writer has kept together. */
    bool takeTogether(std::size_t count, Part& part);
    /** As much as is there of `most`, at least one byte. */
    bool takeSome(std::uint64_t most, Part& part);
    bool isAtEnd();

    Problem problem() const { return m_problem; }
    int error() const { return m_file.error(); }

private:
    bool readPiece();
    bool fail(Problem problem);

    disk::File m_file;
    SealedFile::Header m_header {};
    SecretKey m_key;
    std::shared_ptr<ClearBytes> m_piece;
    std::size_t m_at = 0;
    std::uint64_t m_number = 0;
    bool m_isLast = false;
    Problem m_problem = Problem::None;
};

} // namespace hub
