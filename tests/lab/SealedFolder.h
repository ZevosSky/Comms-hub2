/**
 * @file SealedFolder.h
 * @brief A folder that is one encrypted file while nobody uses it. A trial for disk_lab, not part of the app.
 *
 * WHICH ONE COUNTS. A folder under its own name (`live`) is always whole: it comes and goes by a single renaming. So
 *  - a folder that has the file of the cookies counts, whatever else there is. That holds for one that an older Comms Hub has made, too.
 *  - else `box` counts, if there is one. A folder without cookies is only what Edge has written after the end.
 *  - else `box.rest` counts: the folder on its way into the box. Its files are deleted only once the box is there.
 *  - `box.open` is what the folder was made of the last time, for the case that it turns out broken.
 *  - `box.new` and `box.coming` (half unpacked) never count.
 * "The box counts if it is there" would throw away a sign-in made with an older Comms Hub in between.
 *
 * THE FILE. A key of its own for every time, wrapped by CryptProtectData for this user of Windows. Then pieces of 1 MB in
 * AES-256-GCM. The number of a piece is its nonce, and the header and "this is the last one" are authenticated with it, so
 * nobody can change, swap or cut off anything unnoticed.
 */
#pragma once

#include "Files.h"

#include <bcrypt.h>
#include <wincrypt.h>

#include <dpapi.h>

#include <atomic>
#include <cstring>
#include <functional>
#include <memory>
#include <thread>

namespace sealing
{

using namespace lab;
using Bytes = std::vector<std::uint8_t>;

/** `purpose` keeps two kinds of data apart and is no secret. */
inline DATA_BLOB blobOf(const std::string& purpose)
{
    return { static_cast<DWORD>(purpose.size()), reinterpret_cast<BYTE*>(const_cast<char*>(purpose.data())) };
}

/** For this user of Windows, and every program of his. */
inline std::optional<Bytes> wrap(const Bytes& secret, const std::string& purpose)
{
    DATA_BLOB in { static_cast<DWORD>(secret.size()), const_cast<BYTE*>(secret.data()) };
    DATA_BLOB with = blobOf(purpose);
    DATA_BLOB out {};
    if (!CryptProtectData(&in, nullptr, &with, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) { return std::nullopt; }
    Bytes wrapped(out.pbData, out.pbData + out.cbData);
    LocalFree(out.pbData);
    return wrapped;
}

inline std::optional<Bytes> unwrap(const Bytes& wrapped, const std::string& purpose)
{
    DATA_BLOB in { static_cast<DWORD>(wrapped.size()), const_cast<BYTE*>(wrapped.data()) };
    DATA_BLOB with = blobOf(purpose);
    DATA_BLOB out {};
    if (!CryptUnprotectData(&in, nullptr, &with, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) { return std::nullopt; }
    Bytes secret(out.pbData, out.pbData + out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return secret;
}

/** AES-256-GCM over a stream in pieces. */
class Pieces
{
public:
    static constexpr std::size_t PieceBytes = 1024 * 1024;
    static constexpr std::size_t TagBytes = 16;

    Pieces(const Bytes& key, Bytes header) : m_header(std::move(header))
    {
        if (BCryptOpenAlgorithmProvider(&m_algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) { return; }
        BCryptSetProperty(m_algorithm, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                          sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
        const auto length = static_cast<ULONG>(key.size());
        if (BCryptGenerateSymmetricKey(m_algorithm, &m_key, nullptr, 0, const_cast<PUCHAR>(key.data()), length, 0) != 0) { m_key = nullptr; }
    }
    ~Pieces()
    {
        if (m_key) { BCryptDestroyKey(m_key); }
        if (m_algorithm) { BCryptCloseAlgorithmProvider(m_algorithm, 0); }
    }
    Pieces(const Pieces&) = delete;
    Pieces& operator=(const Pieces&) = delete;

    /** In place. The tag goes to, or comes from, `tag`. */
    bool run(bool encrypt, std::uint8_t* data, std::size_t size, std::uint8_t* tag, bool isLast)
    {
        if (!m_key) { return false; }
        std::uint8_t nonce[12] {};
        std::memcpy(nonce, &m_number, sizeof m_number);
        nonce[8] = static_cast<std::uint8_t>(isLast);
        ++m_number;
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = nonce;
        info.cbNonce = sizeof nonce;
        info.pbAuthData = m_header.data();
        info.cbAuthData = static_cast<ULONG>(m_header.size());
        info.pbTag = tag;
        info.cbTag = TagBytes;
        ULONG done = 0;
        const auto length = static_cast<ULONG>(size);
        const NTSTATUS result = encrypt ? BCryptEncrypt(m_key, data, length, &info, nullptr, 0, data, length, &done, 0)
                                        : BCryptDecrypt(m_key, data, length, &info, nullptr, 0, data, length, &done, 0);
        return result == 0 && done == length;
    }

private:
    Bytes m_header;
    BCRYPT_ALG_HANDLE m_algorithm = nullptr;
    BCRYPT_KEY_HANDLE m_key = nullptr;
    std::uint64_t m_number = 0;
};

constexpr char Magic[8] = { 'H', 'U', 'B', 'S', 'E', 'A', 'L', '1' };
constexpr auto Purpose = "Comms Hub disk lab";

class Writer
{
public:
    explicit Writer(const std::wstring& path) : m_file(path, GENERIC_WRITE, 0, CREATE_ALWAYS)
    {
        Bytes key(32);
        if (!m_file || BCryptGenRandom(nullptr, key.data(), 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) { return; }
        const auto wrapped = wrap(key, Purpose);
        if (!wrapped) { return; }
        const auto length = static_cast<std::uint32_t>(wrapped->size());
        Bytes header(sizeof Magic + sizeof length);
        std::memcpy(header.data(), Magic, sizeof Magic);
        std::memcpy(header.data() + sizeof Magic, &length, sizeof length);
        header.insert(header.end(), wrapped->begin(), wrapped->end());
        m_ok = m_file.write(header.data(), header.size());
        m_pieces.emplace(key, std::move(header));
        SecureZeroMemory(key.data(), key.size());
        m_buffer.reserve(Pieces::PieceBytes);
    }
    void add(const void* data, std::size_t size)
    {
        const auto* from = static_cast<const std::uint8_t*>(data);
        while (size > 0 && m_ok)
        {
            const std::size_t part = std::min(size, Pieces::PieceBytes - m_buffer.size());
            m_buffer.insert(m_buffer.end(), from, from + part);
            from += part;
            size -= part;
            if (m_buffer.size() == Pieces::PieceBytes) { flush(false); }
        }
    }
    bool finish()
    {
        flush(true);
        m_ok = m_ok && FlushFileBuffers(m_file.get());
        m_file.close();
        return m_ok;
    }

private:
    void flush(bool isLast)
    {
        std::uint8_t tag[Pieces::TagBytes];
        const std::uint32_t length = static_cast<std::uint32_t>(m_buffer.size()) | (isLast ? 0x80000000u : 0u);
        m_ok = m_ok && m_pieces && m_pieces->run(true, m_buffer.data(), m_buffer.size(), tag, isLast) && m_file.write(&length, sizeof length)
            && m_file.write(tag, sizeof tag) && m_file.write(m_buffer.data(), m_buffer.size());
        m_buffer.clear();
    }

    File m_file;
    std::optional<Pieces> m_pieces;
    Bytes m_buffer;
    bool m_ok = false;
};

class Reader
{
public:
    explicit Reader(const std::wstring& path) : m_file(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN)
    {
        std::uint32_t length = 0;
        Bytes header(sizeof Magic + sizeof length);
        if (!m_file || m_file.read(header.data(), header.size()) != header.size() || std::memcmp(header.data(), Magic, sizeof Magic) != 0) { return; }
        std::memcpy(&length, header.data() + sizeof Magic, sizeof length);
        if (length > 4096) { return; }
        Bytes wrapped(length);
        if (m_file.read(wrapped.data(), length) != length) { return; }
        header.insert(header.end(), wrapped.begin(), wrapped.end());
        auto key = unwrap(wrapped, Purpose);
        if (!key) { return; }
        m_pieces.emplace(*key, std::move(header));
        SecureZeroMemory(key->data(), key->size());
        m_ok = true;
    }
    /** False: it is damaged, was changed, or is not ours. Nothing of that piece has been handed out then. */
    bool take(void* to, std::size_t size)
    {
        auto* into = static_cast<std::uint8_t*>(to);
        while (size > 0)
        {
            if (m_at == m_buffer.size() && !next()) { return false; }
            const std::size_t part = std::min(size, m_buffer.size() - m_at);
            std::memcpy(into, m_buffer.data() + m_at, part);
            m_at += part;
            into += part;
            size -= part;
        }
        return true;
    }
    bool isAtEnd()
    {
        if (m_ok && !m_isLast && m_at == m_buffer.size()) { next(); } // The last piece may be an empty one.
        return m_ok && m_isLast && m_at == m_buffer.size();
    }

private:
    bool next()
    {
        std::uint32_t length = 0;
        std::uint8_t tag[Pieces::TagBytes];
        m_ok = m_ok && !m_isLast && m_file.read(&length, sizeof length) == sizeof length && m_file.read(tag, sizeof tag) == sizeof tag;
        if (!m_ok) { return false; }
        m_isLast = (length & 0x80000000u) != 0;
        length &= 0x7fffffffu;
        if (length > Pieces::PieceBytes || (length == 0 && !m_isLast)) { return m_ok = false; }
        m_buffer.resize(length);
        m_at = 0;
        char more = 0;
        m_ok = m_file.read(m_buffer.data(), length) == length && m_pieces->run(false, m_buffer.data(), length, tag, m_isLast)
            && (!m_isLast || m_file.read(&more, 1) == std::size_t { 0 });
        if (!m_ok) { m_buffer.clear(); }
        return m_ok && length > 0;
    }

    File m_file;
    std::optional<Pieces> m_pieces;
    Bytes m_buffer;
    std::size_t m_at = 0;
    bool m_isLast = false;
    bool m_ok = false;
};

struct Folder
{
    std::wstring live;
    std::wstring box;
    std::wstring proof = L"Network\\Cookies"; ///< A folder without this file is no profile, only what Edge has written after the end.
    std::function<void()> step = [] {};        ///< The lab ends the program at every one of them.
    std::function<void()> meanwhile = [] {};   ///< What somebody else does right after the folder was taken away.
    int flushers = 8;                          ///< Getting back: how many threads flush. 0: nobody does.
    std::wstring trouble {};                   ///< What did not work, if anything.
    int left = 0;                              ///< Files that somebody still had open when they were to be deleted.

    std::wstring made() const { return box + L".new"; }
    std::wstring open() const { return box + L".open"; }
    std::wstring coming() const { return box + L".coming"; }
    std::wstring rest() const { return box + L".rest"; }
    bool counts() const { return exists(live + L"\\" + proof); }
    bool isSealed() const { return !counts() && exists(box); }

    /**
     * False: nothing has changed, and the folder still counts. The renaming comes first: Windows refuses it as long as anybody has
     * one of the files open, and afterwards nobody finds them any more. So nothing can change while it is read.
     */
    bool seal(bool isCareful = true)
    {
        if (!counts()) { return fail(proof, ERROR_FILE_NOT_FOUND); }
        if (wipe(rest()) > 0) { return fail(rest(), ERROR_SHARING_VIOLATION); }
        step();
        if (exists(box) && !move(box, open())) { return fail(box, GetLastError()); } // An old one may not win over the folder that is renamed next.
        if (!move(live, rest())) { return fail(live, GetLastError()); }
        step();
        meanwhile();
        const auto giveBack = [&](const std::wstring& what, DWORD error)
        {
            takeBack();
            return fail(what, error);
        };
        {
            Writer writer(made());
            for (const Entry& entry : list(rest()))
            {
                const auto kind = static_cast<std::uint8_t>(entry.isFolder ? 2 : 1);
                const auto length = static_cast<std::uint16_t>(entry.name.size());
                writer.add(&kind, sizeof kind);
                writer.add(&length, sizeof length);
                writer.add(entry.name.data(), entry.name.size() * sizeof(wchar_t));
                if (entry.isFolder) { continue; }
                const File file(rest() + L"\\" + entry.name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, OPEN_EXISTING,
                                FILE_FLAG_SEQUENTIAL_SCAN);
                LARGE_INTEGER size {};
                if (!file || !GetFileSizeEx(file.get(), &size)) { return giveBack(entry.name, file.error()); }
                const auto bytes = static_cast<std::uint64_t>(size.QuadPart);
                writer.add(&bytes, sizeof bytes);
                writer.add(&entry.changed, sizeof entry.changed);
                Bytes part(256 * 1024);
                std::uint64_t all = 0;
                for (;;)
                {
                    const auto got = file.read(part.data(), part.size());
                    if (!got) { return giveBack(entry.name, GetLastError()); }
                    if (*got == 0) { break; }
                    all += *got;
                    writer.add(part.data(), *got);
                }
                if (all != bytes) { return giveBack(entry.name, ERROR_FILE_INVALID); }
                step();
            }
            const std::uint8_t end = 0;
            writer.add(&end, sizeof end);
            if (!writer.finish()) { return giveBack(made(), GetLastError()); }
        }
        step();
        // The disk may have lied, and what is deleted next cannot be asked again.
        if (!read(made(), {})) { return giveBack(made(), ERROR_CRC); }
        step();
        if (!isCareful) { wipe(rest()); } // The wrong order, so that the lab can show that it would find it.
        if (!move(made(), box)) { return giveBack(box, GetLastError()); } // THE DECISION.
        step();
        DeleteFileW(longPath(open()).c_str());
        left = empty(); // The app has to try again until there is none.
        step();
        return true;
    }

    /** False: the box still counts, and is not readable, or the folder could not be written. */
    bool unseal()
    {
        if (counts()) { return true; }
        if (!exists(box)) { return !exists(rest()) || takeBack(); } // Neither: an app that was never opened.
        wipe(coming());
        step();
        CreateDirectoryW(longPath(coming()).c_str(), nullptr);
        if (!read(box, coming()))
        {
            wipe(coming());
            return fail(box, ERROR_CRC);
        }
        step();
        if (exists(live)) { wipe(rest()); move(live, rest()); wipe(rest()); } // What Edge has made anew has no sign-in in it.
        step();
        if (!move(coming(), live)) { return fail(live, GetLastError()); }
        step();
        if (!move(box, open())) { return fail(box, GetLastError()); }
        step();
        return true;
    }

    /** At the start of the program. */
    void tidy()
    {
        DeleteFileW(longPath(made()).c_str());
        wipe(coming());
        if (counts() && exists(box)) { move(box, open()); } // Ended in between, or an older Comms Hub was used, which knows nothing of the box.
        if (!counts() && !exists(box) && exists(rest())) { takeBack(); } // Ended before it was decided.
        else { empty(); }
    }

    /** Deletes what was taken away. How much of it somebody still has open. */
    int empty() { return wipe(rest()); }

    /** All of it, for the next round. */
    void forget()
    {
        for (const std::wstring& folder : { live, coming(), rest() }) { removeAll(folder); }
        for (const std::wstring& file : { box, open(), made() }) { DeleteFileW(longPath(file).c_str()); }
        trouble.clear();
    }

private:
    static bool move(const std::wstring& from, const std::wstring& to)
    {
        return MoveFileExW(longPath(from).c_str(), longPath(to).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    }
    bool takeBack()
    {
        if (exists(live)) { wipe(coming()); move(live, coming()); wipe(coming()); } // What Edge has made anew is in the way.
        return move(rest(), live) || fail(live, GetLastError());
    }
    int wipe(const std::wstring& folder) { return removeAll(folder, step); }

    bool fail(const std::wstring& what, DWORD error)
    {
        trouble = what + L" (" + std::to_wstring(error) + L")";
        return false;
    }

    /** Flushes and closes them. A virus scanner may look at each one when it is closed, so that is better not done one after the other. */
    static bool flushAll(const std::vector<std::unique_ptr<File>>& files, int threads)
    {
        std::atomic<std::size_t> next = 0;
        std::atomic<bool> isOk = true;
        std::vector<std::thread> all;
        for (int n = 0; n < threads; ++n)
        {
            all.emplace_back([&]
            {
                for (std::size_t at; (at = next++) < files.size(); files[at]->close()) { if (!FlushFileBuffers(files[at]->get())) { isOk = false; } }
            });
        }
        for (std::thread& one : all) { one.join(); }
        return isOk;
    }

    /** Checks it as a whole, and writes it below `into` if there is such a folder. */
    bool read(const std::wstring& path, const std::wstring& into)
    {
        std::vector<std::unique_ptr<File>> written;
        Reader reader(path);
        Bytes part(256 * 1024);
        for (;;)
        {
            std::uint8_t kind = 0;
            if (!reader.take(&kind, sizeof kind)) { return false; }
            if (kind == 0) { return reader.isAtEnd() && (flushers < 2 || flushAll(written, flushers)); }
            std::uint16_t length = 0;
            if (!reader.take(&length, sizeof length)) { return false; }
            std::wstring name(length, L'\0');
            if (!reader.take(name.data(), length * sizeof(wchar_t))) { return false; }
            const bool isOutside = name.starts_with(L'\\') || name.find(L':') != name.npos || (L"\\" + name + L"\\").find(L"\\..\\") != name.npos;
            if (name.empty() || isOutside) { return false; }
            const std::wstring target = longPath(into + L"\\" + name);
            if (kind == 2)
            {
                if (!into.empty() && !CreateDirectoryW(target.c_str(), nullptr)) { return false; }
                continue;
            }
            std::uint64_t size = 0;
            FILETIME changed {};
            if (!reader.take(&size, sizeof size) || !reader.take(&changed, sizeof changed)) { return false; }
            auto file = into.empty() ? nullptr : std::make_unique<File>(target, GENERIC_WRITE, 0, CREATE_ALWAYS);
            if (file && !*file) { return false; }
            for (std::uint64_t still = size; still > 0;)
            {
                const auto some = static_cast<std::size_t>(std::min<std::uint64_t>(still, part.size()));
                if (!reader.take(part.data(), some) || (file && !file->write(part.data(), some))) { return false; }
                still -= some;
            }
            if (!file) { continue; }
            SetFileTime(file->get(), nullptr, nullptr, &changed);
            if (flushers == 1 && !FlushFileBuffers(file->get())) { return false; }
            if (flushers > 1) { written.push_back(std::move(file)); }
            step();
        }
    }
};

} // namespace sealing
