/**
 * @file StorageLogs.cpp
 * @brief See StorageLogs.h.
 */
#include "engine/common/StorageLogs.h"

#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

Q_LOGGING_CATEGORY(signIns, "hub.signins", QtInfoMsg)

// db/log_format.h of LevelDB. No record goes beyond the end of a block: it goes on in the next one, as another part.
constexpr qsizetype BlockBytes = 32 * 1024;
constexpr qsizetype HeaderBytes = 7; // Four for the sum, two for the length, one for the kind.
enum Kind : std::uint8_t { Full = 1, First = 2, Middle = 3, Last = 4 };

constexpr qint64 MostOfCurrent = 64;
constexpr QLatin1StringView LocalStorage("/Local Storage/leveldb");
constexpr qint64 SpareBytes = 64 * 1024 * 1024; ///< An estimate: LevelDB writes a few MB at most, but the browser itself writes at the same time.

std::uint8_t byteAt(const QByteArray& bytes, qsizetype at)
{
    return static_cast<std::uint8_t>(bytes.at(at));
}

/** CRC-32C, turned as LevelDB does it before it writes one down. */
std::uint32_t sumOf(const QByteArray& bytes, qsizetype from, qsizetype to)
{
    static constexpr auto Table = []
    {
        std::array<std::uint32_t, 256> table {};
        for (std::uint32_t index = 0; index < table.size(); ++index)
        {
            std::uint32_t value = index;
            for (int bit = 0; bit < 8; ++bit) { value = (value >> 1) ^ ((value & 1U) != 0 ? 0x82F63B78U : 0U); }
            table[index] = value;
        }
        return table;
    }();
    std::uint32_t sum = 0xFFFFFFFFU;
    for (qsizetype at = from; at < to; ++at) { sum = Table[(sum ^ byteAt(bytes, at)) & 0xFFU] ^ (sum >> 8); }
    sum ^= 0xFFFFFFFFU;
    return ((sum >> 15) | (sum << 17)) + 0xA282EAD8U;
}

/** Where the record that begins here ends. -1: LevelDB can't read it. */
qsizetype endOfRecord(const QByteArray& block, qsizetype at)
{
    if (block.size() - at < HeaderBytes) { return -1; }
    const qsizetype end = at + HeaderBytes + byteAt(block, at + 4) + (byteAt(block, at + 5) << 8);
    const std::uint8_t kind = byteAt(block, at + 6);
    if (end > block.size() || kind < Full || kind > Last) { return -1; }
    std::uint32_t sum = 0;
    for (qsizetype index = 3; index >= 0; --index) { sum = (sum << 8) | byteAt(block, at + index); }
    return sum == sumOf(block, at + HeaderBytes - 1, end) ? end : -1;
}

/** Without its path if it could not be read. */
LogEnd endOf(const QString& log)
{
    QFile file(log);
    if (!file.open(QIODevice::ReadOnly)) { return {}; }
    LogEnd end { log, file.size() };
    const qint64 from = end.bytes > 0 ? (end.bytes - 1) / BlockBytes * BlockBytes : 0;
    if (!file.seek(from)) { return {}; }
    const QByteArray block = file.read(BlockBytes);
    if (block.size() != end.bytes - from) { return {}; }
    if (const qsizetype broken = brokenAt(block); broken >= 0)
    {
        end.brokenAt = from + broken;
        for (qsizetype at = broken + 1; at < block.size() && !end.goesOn; ++at) { end.goesOn = endOfRecord(block, at) > 0; }
    }
    return end;
}

/** Asked as LevelDB asks before it goes on in a file. */
bool canBeAddedTo(const QString& path)
{
#ifdef Q_OS_WIN
    // QFile would ask for more than that, and so could be refused when LevelDB is not.
    const HANDLE file = CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), FILE_APPEND_DATA,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { return GetLastError() != ERROR_ACCESS_DENIED; }
    CloseHandle(file);
    return true;
#else
    return QFile(path).open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::ExistingOnly);
#endif
}

/** By the numbers in the names, which LevelDB gives out one after the other to files of every kind. */
struct Files
{
    QString newestLog;                     ///< Its path. Empty: there is none, or this is no database.
    quint64 highest = 0;
};

Files filesOf(const QString& database)
{
    static const QRegularExpression numbered(u"^(?:MANIFEST-(\\d{1,15})|(\\d{1,15})\\.[a-z]+)$"_s);
    const QDir folder(database);
    Files files;
    quint64 newest = 0;
    for (const QString& name : folder.entryList(QDir::Files | QDir::Hidden | QDir::System))
    {
        const QRegularExpressionMatch match = numbered.match(name);
        if (!match.hasMatch()) { continue; }
        const quint64 number = match.captured(match.lastCapturedIndex()).toULongLong();
        files.highest = std::max(files.highest, number);
        if (!name.endsWith(".log"_L1) || number < newest) { continue; }
        newest = number;
        files.newestLog = folder.filePath(name);
    }
    return files;
}

bool beginNewLog(const QString& database, const QString& profile, const std::function<qint64(const QString&)>& freeBytes)
{
    const Files files = filesOf(database);
    if (files.newestLog.isEmpty()) { return false; }
    const LogEnd log = endOf(files.newestLog);
    const LogEnd list = endOfList(database);
    if (log.brokenAt < 0 && list.brokenAt < 0) { return false; }
    // Neither the name of the database, which has a site in it, nor what is in there. Should LevelDB refuse the database later, Chromium
    // deletes all of it, also what LevelDB has said about it. So whatever can't be helped has to be said here.
    const auto note = [&profile](const QString& what)
    {
        qCWarning(signIns).noquote() << profile << "a browser was ended while it wrote what the pages store," << what;
    };
    if (list.log.isEmpty())
    {
        note(u"and the list of its files cannot be read: all of it stays as it is"_s);
        return false;
    }
    // Closed already: no browser has come as far as this database since the last time.
    const bool isListOpen = list.brokenAt >= 0 && canBeAddedTo(list.log);
    // What is in the log becomes a table. For IndexedDB it is better to wait for room than to go on without the remedies.
    if (const qint64 room = database.endsWith(LocalStorage) ? freeBytes(database) : -1; room >= 0 && room < SpareBytes + log.bytes)
    {
        if (list.brokenAt >= 0 && !isListOpen) { QFile::setPermissions(list.log, QFileDevice::ReadOwner | QFileDevice::WriteOwner); }
        note(u"and there is too little room on the disk: all of it stays as it is"_s);
        return false;
    }
    if (isListOpen)
    {
        QFile::setPermissions(list.log, QFileDevice::ReadOwner);
        if (canBeAddedTo(list.log))
        {
            note(u"and the list of its files is not whole, but cannot be closed: all of it stays as it is"_s);
            return false;
        }
        note(u"and begins a new list of its files%1"_s
                 .arg(list.goesOn ? u", but one has gone on in the broken one, so all of it may be lost"_s : QString()));
    }
    if (log.brokenAt < 0) { return isListOpen; }
    QFile next(database + u'/' + QString::number(files.highest + 1).rightJustified(6, u'0') + u".log"_s);
    if (!next.open(QIODevice::WriteOnly | QIODevice::NewOnly))
    {
        note(u"and there can be no new log: "_s + next.errorString());
        return isListOpen;
    }
    next.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    note(u"and begins a new log"_s);
    return true;
}

} // namespace

/** As log::Reader does it, for which a wrong sum is a reason to skip the rest of the block. */
qsizetype brokenAt(const QByteArray& block)
{
    std::uint8_t kind = Full;
    qsizetype at = 0;
    while (at < block.size() && BlockBytes - at >= HeaderBytes) // What is shorter at the end of a block stays empty.
    {
        const qsizetype end = endOfRecord(block, at);
        if (end < 0) { return at; }
        kind = byteAt(block, at + 6);
        at = end;
    }
    return kind == Full || kind == Last ? -1 : block.size(); // The rest of that record would be in the next block.
}

LogEnd endOfLog(const QString& database)
{
    const QString log = filesOf(database).newestLog;
    return log.isEmpty() ? LogEnd() : endOf(log);
}

LogEnd endOfList(const QString& database)
{
    static const QRegularExpression name(u"^(MANIFEST-\\d+)\\n$"_s);
    QFile current(database + u"/CURRENT"_s);
    if (!current.open(QIODevice::ReadOnly)) { return {}; }
    const QRegularExpressionMatch match = name.match(QString::fromLatin1(current.read(MostOfCurrent)));
    return match.hasMatch() ? endOf(database + u'/' + match.captured(1)) : LogEnd();
}

QStringList storageOf(const QString& profileFolder)
{
    QStringList databases { profileFolder + LocalStorage };
    const QDir sites(profileFolder + u"/IndexedDB"_s);
    for (const QString& site : sites.entryList({ u"*.leveldb"_s }, QDir::Dirs | QDir::NoDotAndDotDot)) { databases.append(sites.filePath(site)); }
    // Frames of other sites have theirs apart, and so has whatever a site has put into a bucket of its own.
    const QDir buckets(profileFolder + u"/WebStorage"_s);
    for (const QString& bucket : buckets.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        databases.append(buckets.filePath(bucket) + u"/IndexedDB/indexeddb.leveldb"_s);
    }
    return databases;
}

qint64 freeBytesFor(const QString& folder)
{
    const QStorageInfo disk(folder);
    return disk.bytesTotal() > 0 ? disk.bytesAvailable() : -1; // Some have nothing to say about it, and say 0 of 0.
}

int beginNewLogs(const QString& profileFolder, const QString& profile, const std::function<qint64(const QString&)>& freeBytes)
{
    const QStringList databases = storageOf(profileFolder);
    return static_cast<int>(std::ranges::count_if(databases, [&](const QString& database) { return beginNewLog(database, profile, freeBytes); }));
}

} // namespace hub
