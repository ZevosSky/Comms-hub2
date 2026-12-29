/**
 * @file StoredFile.cpp
 * @brief See StoredFile.h.
 */
#include "vault/helper/StoredFile.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace hub
{

namespace
{

constexpr std::uint64_t Unit = FileCipher::UnitBytes;
constexpr std::uint64_t Block = FileCipher::BlockBytes;
/** What a program may ask for. Far away from where the arithmetic would run over. */
constexpr std::uint64_t LongestFile = std::uint64_t(1) << 60;

constexpr std::uint64_t down(std::uint64_t value, std::uint64_t step) { return value - value % step; }
constexpr std::uint64_t up(std::uint64_t value, std::uint64_t step) { return down(value + step - 1, step); }

/** How much there was, up to the end of the file. */
ssize_t readAll(int file, std::uint8_t* out, std::size_t bytes, std::uint64_t at)
{
    std::size_t have = 0;
    while (have < bytes)
    {
        const ssize_t more = ::pread(file, out + have, bytes - have, off_t(at + have));
        if (more < 0 && errno == EINTR) { continue; }
        if (more < 0) { return -errno; }
        if (more == 0) { break; }
        have += std::size_t(more);
    }
    return ssize_t(have);
}

int writeAll(int file, const std::uint8_t* data, std::size_t bytes, std::uint64_t at)
{
    std::size_t done = 0;
    while (done < bytes)
    {
        const ssize_t more = ::pwrite(file, data + done, bytes - done, off_t(at + done));
        if (more < 0 && errno == EINTR) { continue; }
        if (more < 0) { return -errno; }
        if (more == 0) { return -ENOSPC; }
        done += std::size_t(more);
    }
    return 0;
}

int cutOff(int file, std::uint64_t length)
{
    int result = 0;
    do { result = ::ftruncate(file, off_t(length)); } while (result != 0 && errno == EINTR);
    return result == 0 ? 0 : -errno;
}

} // namespace

StoredFile::~StoredFile()
{
    ::close(m_number);
}

std::int64_t StoredFile::length() const
{
    if (!m_cipher) { return 0; }
    struct stat now {};
    return ::fstat(m_number, &now) == 0 ? std::int64_t(FileCipher::plainLength(std::uint64_t(now.st_size))) : -std::int64_t(errno);
}

std::uint64_t StoredFile::lengthOf(int folder, const char* path, const struct stat& now)
{
    const std::uint64_t length = FileCipher::plainLength(std::uint64_t(now.st_size));
    if (length == 0) { return 0; }
    const int file = ::openat(folder, path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (file < 0) { return length; }                        // Whoever opens it will hear why.
    std::uint8_t bytes[FileHeader::UsedBytes] {};
    const ssize_t have = readAll(file, bytes, sizeof bytes, 0);
    ::close(file);
    FileHeader header;
    return have >= 0 && FileHeader::read(bytes, header) == FileHeader::Reading::Lost ? 0 : length;
}

int StoredFile::open(int folder, const char* path, const MasterKeys& keys, std::unique_ptr<StoredFile>& file)
{
    const int number = ::openat(folder, path, O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (number < 0) { return -errno; }
    std::unique_ptr<StoredFile> opened(new StoredFile(number, keys));
    struct stat now {};
    if (::fstat(number, &now) != 0) { return -errno; }
    if (!S_ISREG(now.st_mode)) { return -EACCES; }

    std::uint8_t bytes[FileHeader::UsedBytes] {};
    const ssize_t have = readAll(number, bytes, sizeof bytes, 0);
    if (have < 0) { return int(have); }
    FileHeader header;
    switch (FileHeader::read(bytes, header))
    {
    case FileHeader::Reading::Newer: return -EACCES;
    case FileHeader::Reading::Lost:
        if (now.st_size > 0) { std::fputs("comms-hub-vault: a file has lost its first block, so it is empty now\n", stderr); }
        break;
    case FileHeader::Reading::Ours:
    {
        const auto key = std::ranges::find(keys, header.key, &MasterKey::id);
        if (key == keys.end()) { return -EACCES; }          // Never emptied: its key may be in another copy of vault.json.
        opened->m_cipher.emplace(key->key, header.salt);
        if (!opened->m_cipher->isReady()) { return -EIO; }
        break;
    }
    }
    file = std::move(opened);
    return 0;
}

/** A new header, and nothing of what may have been there. */
int StoredFile::makeOurs()
{
    FileHeader header;
    if (m_keys.empty() || !FileHeader::make(m_keys.back().id, header)) { return -EIO; }
    FileCipher cipher(m_keys.back().key, header.salt);
    if (!cipher.isReady()) { return -EIO; }
    std::uint8_t bytes[FileHeader::Bytes];
    header.write(bytes);
    int error = cutOff(m_number, 0);
    if (error == 0) { error = writeAll(m_number, bytes, sizeof bytes, 0); }
    if (error != 0)
    {
        cutOff(m_number, 0);
        return error;
    }
    m_cipher.emplace(std::move(cipher));
    return 0;
}

ssize_t StoredFile::read(std::uint64_t at, std::size_t bytes, Space& space, const std::uint8_t*& found)
{
    const std::int64_t now = this->length();
    if (now < 0) { return ssize_t(now); }
    if (bytes > MostBytes) { return -EINVAL; }
    const std::uint64_t length = std::uint64_t(now);
    if (at >= length) { return 0; }

    const std::uint64_t end = std::min(length, at + bytes);
    const std::uint64_t from = down(at, Unit);
    const std::size_t whole = std::size_t(up(end, Block) - from);
    std::uint8_t* const out = space.bytes.data();
    const ssize_t have = readAll(m_number, out, whole, FileHeader::Bytes + from);
    if (have < 0) { return have; }
    std::memset(out + have, 0, whole - std::size_t(have));
    if (!m_cipher->decrypt(out, from, whole)) { return -EIO; }
    found = out + (at - from);
    return ssize_t(end - at);
}

int StoredFile::write(std::uint64_t at, const std::uint8_t* data, std::size_t bytes, Space& space)
{
    if (bytes == 0) { return 0; }
    if (bytes > MostBytes || at > LongestFile) { return -EFBIG; }
    const std::int64_t now = this->length();
    if (now < 0) { return int(now); }
    const std::uint64_t length = std::uint64_t(now);
    const std::uint64_t end = at + bytes;
    const int error = at > length && length < m_accepted ? -ENOSPC : store(at, data, bytes, length, space);
    if (error != 0 && end > length) { m_accepted = std::max(m_accepted, end); }
    return error;
}

int StoredFile::store(std::uint64_t at, const std::uint8_t* data, std::size_t bytes, std::uint64_t length, Space& space)
{
    if (!m_cipher)
    {
        if (const int error = makeOurs(); error != 0) { return error; }
    }
    if (down(at, Block) > length)
    {
        if (const int error = closeEnd(length); error != 0) { return error; }
    }

    // Whole blocks are written, so the first and the last one keep what they had around the new bytes.
    const std::uint64_t end = at + bytes;
    const std::uint64_t first = down(at, Block);
    const std::uint64_t last = up(end, Block);
    const std::uint64_t unit = down(at, Unit);              // Where the cipher has to begin. What lies before `first` is not written.
    std::uint8_t* const out = space.bytes.data();
    std::memset(out, 0, std::size_t(last - unit + Block));
    const auto keep = [&](std::uint64_t block) -> int
    {
        if (block >= length) { return 0; }
        std::uint8_t whole[Unit];
        const std::uint64_t from = down(block, Unit);
        const std::size_t size = std::size_t(block - from + Block);
        const ssize_t have = readAll(m_number, whole, size, FileHeader::Bytes + from);
        if (have < 0) { return int(have); }
        std::memset(whole + have, 0, size - std::size_t(have));
        if (!m_cipher->decrypt(whole, from, size)) { return -EIO; }
        std::memcpy(out + (block - unit), whole + (block - from), std::size_t(std::min(Block, length - block)));
        return 0;
    };
    if (at % Block != 0)
    {
        if (const int error = keep(first); error != 0) { return error; }
    }
    if (end % Block != 0)
    {
        if (const int error = keep(last - Block); error != 0) { return error; }
    }
    std::memcpy(out + (at - unit), data, bytes);
    const std::size_t whole = std::size_t(last - unit);
    if (!m_cipher->encrypt(out, unit, whole)) { return -EIO; }

    // The zeros that tell the length go along, so that nothing but the write itself is needed in nearly every case.
    const bool grows = end > length;
    const std::size_t zeros = grows ? std::size_t(end % Block) : 0;
    std::memset(out + whole, 0, zeros);
    if (const int error = writeAll(m_number, out + (first - unit), std::size_t(last - first) + zeros, FileHeader::Bytes + first); error != 0) { return error; }
    if (!grows) { return 0; }
    struct stat after {};                                   // A longer file or a crash may have left something behind the end.
    if (::fstat(m_number, &after) != 0) { return -errno; }
    return std::uint64_t(after.st_size) == FileCipher::storedLength(end) ? 0 : cutOff(m_number, FileCipher::storedLength(end));
}

/** Zeros behind the last byte, before the file grows over it. A longer file or a crash may have left something there. */
int StoredFile::closeEnd(std::uint64_t length)
{
    const std::uint64_t block = down(length, Block);
    const std::size_t rest = std::size_t(length - block);
    if (rest == 0) { return cutOff(m_number, FileHeader::Bytes + length); }
    std::uint8_t whole[Unit];
    const std::uint64_t from = down(block, Unit);
    const std::size_t size = std::size_t(block - from + Block);
    const ssize_t have = readAll(m_number, whole, size, FileHeader::Bytes + from);
    if (have < 0) { return int(have); }
    std::memset(whole + have, 0, size - std::size_t(have));
    if (!m_cipher->decrypt(whole, from, size)) { return -EIO; }
    std::memset(whole + size - Block + rest, 0, Block - rest);
    if (!m_cipher->encrypt(whole, from, size)) { return -EIO; }
    const int error = writeAll(m_number, whole + size - Block, Block, FileHeader::Bytes + block);
    return error != 0 ? error : cutOff(m_number, FileHeader::Bytes + block + Block);
}

int StoredFile::setLength(std::uint64_t length)
{
    if (length > LongestFile) { return -EFBIG; }
    if (length == 0)
    {
        m_cipher.reset();                                   // What comes next gets a new salt.
        m_accepted = 0;
        return cutOff(m_number, 0);
    }
    const std::int64_t now = this->length();
    if (now < 0) { return int(now); }
    if (length > std::uint64_t(now) && std::uint64_t(now) < m_accepted) { return -ENOSPC; }
    m_accepted = 0;
    if (length == std::uint64_t(now)) { return 0; }
    if (!m_cipher)
    {
        if (const int error = makeOurs(); error != 0) { return error; }
    }
    if (length > std::uint64_t(now))
    {
        if (const int error = closeEnd(std::uint64_t(now)); error != 0) { return error; }
    }
    return cutOff(m_number, FileCipher::storedLength(length)); // Shorter is one step, so nothing can come in between.
}

} // namespace hub
