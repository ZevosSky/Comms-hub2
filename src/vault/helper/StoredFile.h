/**
 * @file StoredFile.h
 * @brief One file of the encrypted folder, open: reads, writes and cuts as if it lay there in the clear.
 *
 * THE ORDER THAT THE FORMAT RELIES ON (FileHeader): the header is written before anything else of the file, through the same handle, and
 * a sync of the file takes both to the disk. So what a program was told is on the disk can be read again. What it was not told can
 * have lost its first block in a power cut. Such a file is shown as an empty one: the engine makes a new database of that, but would
 * keep every new sign-in only in its memory if it found a file full of zeros.
 *
 * NO GAPS. What is written here the kernel has accepted long ago. If the disk is full, the program does not hear of it before its next
 * sync, and writes on. Once there is room again, that would lie behind a gap, and a database that finds one throws away all it has. So
 * nothing is stored behind a piece that is missing: what there is stays the beginning of what was written, as after a kill.
 *
 * A file without contents has no header either. It gets one, with a new salt, with the first bytes.
 */
#pragma once

#include "vault/FileCipher.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <sys/stat.h>

namespace hub
{

/** Not for two threads at once. Everything that can fail returns a negative errno. */
class StoredFile
{
public:
    /** What one read or write may ask for. */
    static constexpr std::size_t MostBytes = 128 * 1024;

    /** Memory for read() and write(): one for each thread. */
    struct Space
    {
        Space() : bytes(MostBytes + 2 * FileCipher::UnitBytes) {}
        std::vector<std::uint8_t> bytes;
    };

    /** `path` is below the open folder `folder`. The keys have to outlive the file. */
    static int open(int folder, const char* path, const MasterKeys& keys, std::unique_ptr<StoredFile>& file);
    ~StoredFile();
    StoredFile(const StoredFile&) = delete;
    StoredFile& operator=(const StoredFile&) = delete;

    /** How many bytes there were, and where they are in `space`. Less than `bytes` only at the end of the file. */
    ssize_t read(std::uint64_t at, std::size_t bytes, Space& space, const std::uint8_t*& found);
    /** All of them, or an error. */
    int write(std::uint64_t at, const std::uint8_t* data, std::size_t bytes, Space& space);
    /** Shorter, or longer with zeros at its end. */
    int setLength(std::uint64_t length);

    int number() const { return m_number; }
    /** Of the contents. */
    std::int64_t length() const;
    /** The kernel takes it for longer than it is, for as long as it knows the file. So long this has to be remembered, also when nobody has it open. */
    bool isShort() const { return m_accepted > 0 && length() < std::int64_t(m_accepted); }
    /** The same without opening it for more. `now` is what the system says about it. */
    static std::uint64_t lengthOf(int folder, const char* path, const struct stat& now);

private:
    explicit StoredFile(int number, const MasterKeys& keys) : m_number(number), m_keys(keys) {}

    int store(std::uint64_t at, const std::uint8_t* data, std::size_t bytes, std::uint64_t length, Space& space);
    int makeOurs();
    int closeEnd(std::uint64_t length);

    const int m_number;
    const MasterKeys& m_keys;
    /** Not set: there is no header, and whatever may lie there can't be read any more. */
    std::optional<FileCipher> m_cipher;
    /** How long the file would be if there had been room for everything. 0: there always was. */
    std::uint64_t m_accepted = 0;
};

} // namespace hub
