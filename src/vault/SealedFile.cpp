/**
 * @file SealedFile.cpp
 * @brief See SealedFile.h.
 */
#include "vault/SealedFile.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace hub
{

namespace
{

static_assert(std::endian::native == std::endian::little);  // Numbers are written as they lie in memory.

constexpr std::uint8_t Name[7] = { 'H', 'U', 'B', 'S', 'E', 'A', 'L' };
constexpr std::uint8_t Version = '2';                       // '1' was only ever a trial.
constexpr std::size_t VersionAt = 7;
constexpr std::size_t LengthAt = 8;
constexpr std::size_t KeyAt = 12;
constexpr std::size_t SaltAt = 16;
static_assert(SaltAt + crypto::FileSaltBytes == SealedFile::HeaderBytes);

constexpr std::uint32_t LastBit = 0x8000'0000;

template <class Bytes>
std::string_view textOf(const Bytes& bytes) { return { reinterpret_cast<const char*>(bytes.data()), bytes.size() }; }

} // namespace

crypto::Nonce SealedFile::nonce(std::uint64_t number, bool isLast) noexcept
{
    crypto::Nonce bytes {};
    std::memcpy(bytes.data(), &number, sizeof number);
    bytes[sizeof number] = isLast ? 1 : 0;
    return bytes;
}

SealedWriter::SealedWriter(const disk::Path& path, const MasterKey& key) : m_file(path, disk::File::For::Making)
{
    crypto::FileSalt salt;
    m_isOk = m_file || fail(m_file.error());
    m_isOk = m_isOk && crypto::random(salt.data(), salt.size()) && crypto::fileKey(key.key, salt, 1, m_key);
    std::memcpy(m_header.data(), Name, sizeof Name);
    m_header[VersionAt] = Version;
    constexpr std::uint32_t Length = SealedFile::HeaderBytes;
    std::memcpy(m_header.data() + LengthAt, &Length, sizeof Length);
    std::memcpy(m_header.data() + KeyAt, &key.id, sizeof key.id);
    std::memcpy(m_header.data() + SaltAt, salt.data(), salt.size());
    m_isOk = m_isOk && (m_file.write(m_header.data(), m_header.size()) || fail(m_file.error()));
    m_buffer.reserve(SealedFile::PieceBytes + crypto::TagBytes);
}

bool SealedWriter::fail(int error)
{
    m_error = error;
    return m_isOk = false;
}

bool SealedWriter::add(const void* bytes, std::size_t count)
{
    const auto* from = static_cast<const std::uint8_t*>(bytes);
    while (count > 0 && m_isOk)
    {
        if (m_buffer.size() == SealedFile::PieceBytes && !writePiece(false)) { return false; }
        const std::size_t part = std::min(count, SealedFile::PieceBytes - m_buffer.size());
        m_buffer.insert(m_buffer.end(), from, from + part);
        from += part;
        count -= part;
    }
    return m_isOk;
}

bool SealedWriter::writePiece(bool isLast)
{
    if (!m_isOk) { return false; }
    const std::size_t bytes = m_buffer.size();
    const std::uint32_t length = std::uint32_t(bytes) | (isLast ? LastBit : 0);
    m_buffer.resize(bytes + crypto::TagBytes);
    m_isOk = crypto::seal(m_key, SealedFile::nonce(m_number++, isLast), textOf(m_header), m_buffer.data(), bytes, m_buffer.data());
    if (m_isOk && (!m_file.write(&length, sizeof length) || !m_file.write(m_buffer.data(), m_buffer.size()))) { fail(m_file.error()); }
    m_buffer.clear();
    return m_isOk;
}

bool SealedWriter::finish()
{
    if (!writePiece(true)) { return false; }
    return (m_file.sync() && m_file.close()) || fail(m_file.error());
}

SealedReader::SealedReader(const disk::Path& path, const MasterKeys& keys) : m_file(path, disk::File::For::Reading)
{
    std::size_t got = 0;
    if (!m_file || !m_file.read(m_header.data(), m_header.size(), got)) { fail(Problem::Disk); return; }
    const std::uint8_t version = m_header[VersionAt];
    std::uint32_t length = 0;
    std::memcpy(&length, m_header.data() + LengthAt, sizeof length);
    if (got < m_header.size() || std::memcmp(m_header.data(), Name, sizeof Name) != 0) { fail(Problem::Damaged); return; }
    if (version > Version && version <= '9') { fail(Problem::NoKey); return; }
    if (version != Version || length != SealedFile::HeaderBytes) { fail(Problem::Damaged); return; }

    std::uint32_t id = 0;
    std::memcpy(&id, m_header.data() + KeyAt, sizeof id);
    const auto key = std::ranges::find(keys, id, &MasterKey::id);
    crypto::FileSalt salt;
    std::memcpy(salt.data(), m_header.data() + SaltAt, salt.size());
    if (key == keys.end() || !crypto::fileKey(key->key, salt, 1, m_key)) { fail(Problem::NoKey); }
}

bool SealedReader::fail(Problem problem)
{
    m_problem = problem;
    m_piece.reset();
    m_at = 0;
    return false;
}

bool SealedReader::readPiece()
{
    if (m_problem != Problem::None) { return false; }
    if (m_isLast) { return fail(Problem::Damaged); }        // Somebody wants more than there is.
    std::uint32_t length = 0;
    std::size_t got = 0;
    if (!m_file.read(&length, sizeof length, got)) { return fail(Problem::Disk); }
    if (got < sizeof length) { return fail(Problem::Damaged); }
    m_isLast = (length & LastBit) != 0;
    length &= ~LastBit;
    if (length > SealedFile::PieceBytes || (length == 0 && !m_isLast)) { return fail(Problem::Damaged); }

    auto piece = std::make_shared<ClearBytes>(length + crypto::TagBytes);
    if (!m_file.read(piece->data(), piece->size(), got)) { return fail(Problem::Disk); }
    std::uint8_t more = 0;
    std::size_t behind = 0;
    if (m_isLast && !m_file.read(&more, sizeof more, behind)) { return fail(Problem::Disk); }
    if (got < piece->size() || behind > 0
        || !crypto::open(m_key, SealedFile::nonce(m_number++, m_isLast), textOf(m_header), piece->data(), piece->size(), piece->data()))
    {
        return fail(Problem::Damaged);
    }
    piece->resize(length);
    m_piece = std::move(piece);
    m_at = 0;
    return true;
}

bool SealedReader::takeSome(std::uint64_t most, Part& part)
{
    if ((!m_piece || m_at == m_piece->size()) && !readPiece()) { return false; }
    if (m_at == m_piece->size()) { return fail(Problem::Damaged); } // The last one may be empty.
    part = { m_piece, m_piece->data() + m_at, std::size_t(std::min<std::uint64_t>(most, m_piece->size() - m_at)) };
    m_at += part.bytes;
    return true;
}

bool SealedReader::takeTogether(std::size_t count, Part& part)
{
    part = {};
    if (count == 0) { return m_problem == Problem::None; }
    return takeSome(count, part) && (part.bytes == count || fail(Problem::Damaged));
}

bool SealedReader::take(void* into, std::size_t count)
{
    auto* at = static_cast<std::uint8_t*>(into);
    for (Part part; count > 0; count -= part.bytes, at += part.bytes)
    {
        if (!takeSome(count, part)) { return false; }
        std::memcpy(at, part.data, part.bytes);
    }
    return m_problem == Problem::None;
}

bool SealedReader::isAtEnd()
{
    if (!m_isLast && (!m_piece || m_at == m_piece->size())) { readPiece(); } // The last one may be an empty one.
    return m_problem == Problem::None && m_isLast && m_at == m_piece->size();
}

} // namespace hub
