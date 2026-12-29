/**
 * @file VaultFile.cpp
 * @brief See VaultFile.h.
 */
#include "vault/VaultFile.h"

#include "vault/Crypto.h"
#include "vault/PrivateFile.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <limits>
#include <system_error>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int Version = 1;
constexpr qsizetype MostBytes = 64 * 1024;
constexpr qsizetype MostKeys = 64;
constexpr qsizetype WrappedBytes = SecretKey::Bytes + crypto::TagBytes;

constexpr QLatin1StringView FileName { "vault.json" };
constexpr QLatin1StringView GoodName { "vault.good.json" };

/** Exactly that long, or nothing. */
QByteArray bytesFrom(const QJsonValue& value, qsizetype length)
{
    const auto decoded = QByteArray::fromBase64Encoding(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    return decoded && decoded.decoded.size() == length ? decoded.decoded : QByteArray();
}

/** What a wrapped key belongs to. Taken out of one file, or given another "by", it does not open. */
std::string belonging(const VaultFile& file, quint32 key)
{
    return u"Comms Hub vault 1|%1|%2|%3"_s.arg(file.id, QString::number(key), file.by()).toStdString();
}

crypto::Nonce nonceFrom(const QByteArray& bytes)
{
    crypto::Nonce nonce {};
    std::memcpy(nonce.data(), bytes.constData(), std::min(nonce.size(), std::size_t(bytes.size())));
    return nonce;
}

} // namespace

QString VaultFile::by() const
{
    return unlock.value("by"_L1).toString();
}

std::optional<VaultFile> VaultFile::fromJson(const QByteArray& json)
{
    static const QRegularExpression plain(QRegularExpression::anchoredPattern(u"[0-9a-f]{32}"_s));
    const QJsonObject from = QJsonDocument::fromJson(json).object();
    VaultFile file;
    file.id = from.value("id"_L1).toString();
    file.folder = from.value("folder"_L1).toObject();
    file.unlock = from.value("unlock"_L1).toObject();
    const QJsonArray keys = from.value("keys"_L1).toArray();
    if (from.value("version"_L1).toInt() != Version || !plain.match(file.id).hasMatch() || file.by().isEmpty()) { return std::nullopt; }
    if (keys.isEmpty() || keys.size() > MostKeys) { return std::nullopt; }
    QSet<quint32> seen;
    for (const QJsonValue& entry : keys)
    {
        const qint64 number = entry["id"_L1].toInteger();
        if (number < 1 || number > std::numeric_limits<quint32>::max() || seen.contains(quint32(number))) { return std::nullopt; }
        const Wrapped key { quint32(number), bytesFrom(entry["nonce"_L1], crypto::NonceBytes), bytesFrom(entry["wrapped"_L1], WrappedBytes) };
        if (key.nonce.isEmpty() || key.key.isEmpty()) { return std::nullopt; }
        seen.insert(key.id);
        file.keys.append(key);
    }
    return file;
}

QByteArray VaultFile::toJson() const
{
    QJsonArray entries;
    for (const Wrapped& key : keys)
    {
        entries.append(QJsonObject { { "id"_L1, qint64(key.id) }, { "nonce"_L1, QString::fromLatin1(key.nonce.toBase64()) },
                                     { "wrapped"_L1, QString::fromLatin1(key.key.toBase64()) } });
    }
    return QJsonDocument({ { "version"_L1, Version }, { "id"_L1, id }, { "folder"_L1, folder }, { "unlock"_L1, unlock }, { "keys"_L1, entries } }).toJson();
}

QString VaultFile::newId()
{
    QByteArray bytes(16, Qt::Uninitialized);
    return crypto::random(bytes.data(), std::size_t(bytes.size())) ? QString::fromLatin1(bytes.toHex()) : QString();
}

bool VaultFile::wrap(const MasterKeys& masters, const SecretKey& with)
{
    keys.clear();
    for (const MasterKey& master : masters)
    {
        crypto::Nonce nonce;
        QByteArray sealed(WrappedBytes, Qt::Uninitialized);
        if (!crypto::random(nonce.data(), nonce.size())
            || !crypto::seal(with, nonce, belonging(*this, master.id), master.key.data(), SecretKey::Bytes, reinterpret_cast<std::uint8_t*>(sealed.data())))
        {
            return false;
        }
        keys.append({ master.id, QByteArray(reinterpret_cast<const char*>(nonce.data()), qsizetype(nonce.size())), sealed });
    }
    return !keys.isEmpty();
}

std::optional<MasterKeys> VaultFile::unwrap(const SecretKey& with) const
{
    MasterKeys masters;
    for (const Wrapped& key : keys)
    {
        MasterKey master { key.id, {} };
        if (key.nonce.size() != qsizetype(crypto::NonceBytes) || key.key.size() != WrappedBytes
            || !crypto::open(with, nonceFrom(key.nonce), belonging(*this, key.id), reinterpret_cast<const std::uint8_t*>(key.key.constData()),
                             WrappedBytes, master.key.data()))
        {
            return std::nullopt;
        }
        masters.push_back(master);
    }
    if (masters.empty()) { return std::nullopt; }
    return masters;
}

VaultFiles::VaultFiles(QString folder) : m_folder(std::move(folder)) {}

QString VaultFiles::path(bool good) const
{
    return QDir(m_folder).filePath(good ? GoodName : FileName);
}

std::optional<VaultFile> VaultFiles::read(bool good) const
{
    SecretBytes bytes;
    if (readPrivateFile(path(good), MostBytes, bytes) != FileReading::Ok) { return std::nullopt; }
    return VaultFile::fromJson(QByteArray(bytes.data(), qsizetype(bytes.size())));
}

QList<VaultFile> VaultFiles::read() const
{
    QList<VaultFile> found;
    for (const bool good : { false, true })
    {
        if (const auto file = read(good); file && !found.contains(*file)) { found.append(*file); }
    }
    return found;
}

bool VaultFiles::isNewer() const
{
    return std::ranges::any_of(std::initializer_list<bool> { false, true }, [this](bool good)
    {
        SecretBytes bytes;
        return readPrivateFile(path(good), MostBytes, bytes) == FileReading::Ok
            && QJsonDocument::fromJson(QByteArray(bytes.data(), qsizetype(bytes.size())))["version"_L1].toInt() > Version;
    });
}

bool VaultFiles::areEqual() const
{
    const auto file = read(false);
    return file && file == read(true);
}

bool VaultFiles::write(const VaultFile& file, const SecretKey& with) const
{
    const QByteArray json = file.toJson();
    if (!makePrivateFolder(m_folder)) { return false; }
    // The good copy first. As long as it is not proved, vault.json is what it was.
    return std::ranges::all_of(std::initializer_list<bool> { true, false }, [&](bool good)
    {
        if (!writePrivateFile(path(good), json)) { return false; }
        const auto now = read(good);
        return now && *now == file && now->unwrap(with);
    });
}

bool VaultFiles::hasData() const
{
    namespace fs = std::filesystem;
    // Everything that cannot be looked at counts as data, a folder that breaks off in the middle of the list included.
    const auto holds = [](const fs::path& folder, const auto& counts)
    {
        std::error_code error;
        fs::directory_iterator entry(folder, error);
        for (; !error && entry != fs::directory_iterator(); entry.increment(error))
        {
            if (counts(entry->path())) { return true; }
        }
        return error && error != std::errc::no_such_file_or_directory;
    };
    // `open` is where the folder is shown on systems without a runtime folder. Nothing is stored there.
    static const QSet<QString> ours { FileName, GoodName, FileName + ".new"_L1, GoodName + ".new"_L1, u"lock"_s, u"open"_s };
    return holds(QFileInfo(m_folder).filesystemFilePath(), [&](const fs::path& entry)
    {
        const QString name = QString::fromStdU16String(entry.filename().u16string());
        // What SealedProfile keeps beside an encrypted profile, and what no key is needed for.
        static const QStringList clear { u".rest"_s, u".new"_s, u".coming"_s, u".code"_s, u".over"_s, u".failed"_s, u".damaged"_s, u".slow"_s };
        const bool isClear = std::ranges::any_of(clear, [&](const QString& ending) { return name.endsWith(ending); });
        return name == "profiles"_L1 ? holds(entry, [](const fs::path&) { return true; }) : !isClear && !ours.contains(name);
    });
}

} // namespace hub
