/**
 * @file StorageLogs.cpp
 * @brief See StorageLogs.h.
 */
#include "engine/common/StorageLogs.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QStringList>
#include <QThread>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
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
constexpr qint64 MostRead = 64 * 1024 * 1024;    ///< Far more than LevelDB lets a log or a list grow.
/** For a table with what is in the log, and a new list. A tenth of it was enough in the trials, but the browser writes at the same time. */
constexpr qint64 SpareBytes = 4 * 1024 * 1024;
/** A process of a browser that has just been ended may have its files for a moment longer. For all databases of a profile together: the windows
 *  stand still for so long. */
constexpr int MostPauses = 9;
constexpr int PauseMs = 20;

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

/** Where the block ends that this lies in, also if the file ends before that. */
qsizetype endOfBlock(qsizetype at) { return (at / BlockBytes + 1) * BlockBytes; }

/** As its first bytes say. -1: this is no such record. */
qsizetype saidEndOf(const QByteArray& bytes, qsizetype at)
{
    if (bytes.size() - at < HeaderBytes) { return -1; }
    const qsizetype end = at + HeaderBytes + byteAt(bytes, at + 4) + (byteAt(bytes, at + 5) << 8);
    const std::uint8_t kind = byteAt(bytes, at + 6);
    return end <= endOfBlock(at) && kind >= Full && kind <= Last ? end : -1;
}

/** Where the record that begins here ends. -1: LevelDB can't read it. */
qsizetype endOfRecord(const QByteArray& bytes, qsizetype at)
{
    const qsizetype end = saidEndOf(bytes, at);
    if (end < 0 || end > bytes.size()) { return -1; }
    std::uint32_t sum = 0;
    for (qsizetype index = 3; index >= 0; --index) { sum = (sum << 8) | byteAt(bytes, at + index); }
    return sum == sumOf(bytes, at + HeaderBytes - 1, end) ? end : -1;
}

struct Records
{
    qsizetype brokenAt = -1;                                ///< The first place of that kind.
    qsizetype wholeUntil = 0;                               ///< The last one before it ends here. -1: it is no single one that is broken.
};

/** `bytes`: from the beginning of a block, which may be in the middle of a record. */
Records recordsIn(const QByteArray& bytes)
{
    Records records;
    bool isOpen = false;                                    // The next part of the record has to come.
    for (qsizetype at = 0; at < bytes.size();)
    {
        if (endOfBlock(at) - at < HeaderBytes) { at = endOfBlock(at); continue; } // This little stays empty.
        const qsizetype end = endOfRecord(bytes, at);
        if (end < 0) { records.brokenAt = at; return records; }
        const std::uint8_t kind = byteAt(bytes, at + 6);
        const bool isNew = kind == Full || kind == First;
        if (at > 0 && isNew == isOpen) { return { at, -1 }; } // Somebody has gone on behind a part.
        isOpen = kind == First || kind == Middle;
        if (!isOpen) { records.wholeUntil = end; }
        at = end;
    }
    if (isOpen) { records.brokenAt = bytes.size(); }
    return records;
}

/** What a browser leaves that was ended in the middle of a write: less than the record says of itself. After a power cut the rest may be zeros.
 *  Whatever else LevelDB can't read is not ours to judge. Should it write in another way one day, for example, it is that. */
bool isHalf(const QByteArray& bytes, qsizetype at)
{
    qsizetype end = bytes.size();
    while (end > at && byteAt(bytes, end - 1) == 0) { --end; }
    return end - at < HeaderBytes || end < saidEndOf(bytes, at);
}

/** Whether another browser has put whole records behind this half one, which LevelDB takes for the rest of it. */
bool hasWholeBehind(const QByteArray& bytes, qsizetype half)
{
    const qsizetype end = saidEndOf(bytes, half);
    for (qsizetype at = half + 1; at < end; ++at) { if (endOfRecord(bytes, at) >= 0) { return true; } }
    return false;
}

/** Without its path if it could not be read. */
LogEnd endOf(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) { return {}; }
    LogEnd end { path, file.size() };
    const auto read = [&](qint64 from) -> std::optional<QByteArray>
    {
        const qint64 length = end.bytes - from;
        if (length > MostRead || !file.seek(from)) { return std::nullopt; }
        const QByteArray bytes = file.read(length);
        return bytes.size() == length ? std::optional(bytes) : std::nullopt;
    };
    // Whatever is in an earlier block, LevelDB reads this one by itself.
    qint64 from = end.bytes > 0 ? (end.bytes - 1) / BlockBytes * BlockBytes : 0;
    std::optional<QByteArray> bytes = read(from);
    if (!bytes) { return {}; }
    Records records = recordsIn(*bytes);
    if (records.brokenAt < 0) { return end; }
    end.brokenAt = from + records.brokenAt;
    if (records.wholeUntil == 0 && from > 0)                // The record may have begun in an earlier one.
    {
        from = 0;
        bytes = read(from);
        if (!bytes) { return end; }
        records = recordsIn(*bytes);
    }
    if (records.brokenAt < 0 || records.wholeUntil < 0 || !isHalf(*bytes, records.brokenAt)) { return end; }
    end.wholeUntil = from + records.wholeUntil;
    end.hasWholeBehind = hasWholeBehind(*bytes, records.brokenAt);
    return end;
}

#ifdef Q_OS_WIN
/** Longer than 260 characters, too. */
std::wstring whole(const QString& path)
{
    const QString name = QDir::toNativeSeparators(path);
    return (name.size() > 2 && name.at(1) == u':' ? u"\\\\?\\"_s + name : name).toStdWString();
}
#endif

/** LevelDB's own lock. Whoever opens the database has to have it first, and Chromium tries again for a second. */
class Lock
{
public:
    explicit Lock(const QString& database);
    ~Lock();
    Q_DISABLE_COPY_MOVE(Lock)

    int error() const { return m_error; }                   ///< The system's number. 0: it is ours.

private:
#ifdef Q_OS_WIN
    HANDLE m_file = INVALID_HANDLE_VALUE;
#else
    int m_file = -1;
#endif
    int m_error = 0;
};

/** Takes off what `end` says, but only if nobody can write to the file: Chromium's lock goes with the browser, and another process of it has
 *  the files. 0: done. Else the system's number, and nothing has changed. */
int tryToCut(const LogEnd& end);

#ifdef Q_OS_WIN

constexpr int InUse = ERROR_SHARING_VIOLATION;

Lock::Lock(const QString& database)
    // Refused as long as anybody has it open.
    : m_file(CreateFileW(whole(database + u"/LOCK"_s).c_str(), GENERIC_READ, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr))
{
    if (m_file == INVALID_HANDLE_VALUE) { m_error = static_cast<int>(GetLastError()); }
}

Lock::~Lock()
{
    if (m_file != INVALID_HANDLE_VALUE) { CloseHandle(m_file); }
}

int tryToCut(const LogEnd& end)
{
    const HANDLE file = CreateFileW(whole(end.log).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { return static_cast<int>(GetLastError()); }
    LARGE_INTEGER size {};
    LARGE_INTEGER rest {};
    rest.QuadPart = end.wholeUntil;
    int error = InUse;                                      // Somebody has just written there.
    if (GetFileSizeEx(file, &size) && size.QuadPart == end.bytes)
    {
        error = SetFilePointerEx(file, rest, nullptr, FILE_BEGIN) && SetEndOfFile(file) ? 0 : static_cast<int>(GetLastError());
        if (error == ERROR_USER_MAPPED_FILE) { error = InUse; } // Whoever only reads it, such as a virus scanner, may do it that way.
    }
    CloseHandle(file);
    return error;
}

#else

constexpr int InUse = EAGAIN;

Lock::Lock(const QString& database)
{
    const QString name = database + u"/LOCK"_s;
    if (isOpenHere(name)) { m_error = InUse; return; }
    m_file = ::open(QFile::encodeName(name).constData(), O_RDWR | O_CREAT | O_CLOEXEC, S_IRUSR | S_IWUSR);
    struct flock whole {};
    whole.l_type = F_WRLCK;
    whole.l_whence = SEEK_SET;
    if (m_file < 0 || ::fcntl(m_file, F_SETLK, &whole) != 0) { m_error = errno == EACCES && m_file >= 0 ? InUse : errno; }
}

Lock::~Lock()
{
    if (m_file >= 0) { ::close(m_file); }
}

int tryToCut(const LogEnd& end)
{
    const QByteArray name = QFile::encodeName(end.log);
    const int reader = ::open(name.constData(), O_RDONLY | O_CLOEXEC);
    if (reader < 0) { return errno; }
    // Linux gives such a lease only as long as nobody has the file open for writing. Whoever comes next would be announced by a signal, and the
    // usual one ends the program.
    const bool isAlone = ::fcntl(reader, F_SETSIG, SIGURG) == 0 && ::fcntl(reader, F_SETLEASE, F_RDLCK) == 0;
    int error = isAlone ? 0 : errno;
    if (isAlone) { ::fcntl(reader, F_SETLEASE, F_UNLCK); }
    ::close(reader);
    if (error != 0) { return error; }
    const int file = ::open(name.constData(), O_WRONLY | O_CLOEXEC);
    if (file < 0) { return errno; }
    struct stat now {};
    error = InUse;                                          // Somebody has just written there.
    if (::fstat(file, &now) == 0 && now.st_size == end.bytes) { error = ::ftruncate(file, end.wholeUntil) == 0 ? 0 : errno; }
    ::close(file);
    return error;
}

#endif

/** False: it can't be done, and nothing has changed in here. `end`: what `look` has said, and says again after every pause, for whoever has the
 *  database may still write. `pauses`: so many are left. */
bool cutOffHalf(const QString& database, LogEnd& end, LogEnd (*look)(const QString&), int& pauses)
{
    while (end.wholeUntil >= 0)
    {
        {
            const Lock lock(database);
            const int error = lock.error() != 0 ? lock.error() : tryToCut(end);
            if (error == 0) { return true; }
            if (error != InUse || pauses == 0) { return false; }
        }
        --pauses;
        QThread::msleep(PauseMs);
        end = look(database);
    }
    return false;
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

bool mend(const QString& database, const QString& profile, const std::function<qint64(const QString&)>& freeBytes, int& pauses)
{
    const Files files = filesOf(database);
    if (files.newestLog.isEmpty()) { return false; }
    LogEnd log = endOf(files.newestLog);
    LogEnd list = endOfList(database);
    if (log.brokenAt < 0 && list.brokenAt < 0) { return false; }
    // Neither the name of the database, which has a site in it, nor what is in there. Should LevelDB refuse the database later, Chromium
    // deletes all of it, also what LevelDB has said about it. So whatever can't be helped has to be said here.
    const auto note = [&profile](const QString& what)
    {
        qCWarning(signIns).noquote() << profile << "a browser was ended while it wrote what the pages store," << what;
    };
    const auto noteCut = [&note](const LogEnd& end, const QString& where)
    {
        note(u"and half a record is taken off "_s + where
             + (end.hasWholeBehind ? u", and what another one has put behind it: LevelDB does not find that, so it is lost"_s : QString()));
    };
    if (list.log.isEmpty())
    {
        note(u"and the list of its files cannot be read: all of it stays as it is"_s);
        return false;
    }
    bool hasHelped = false;
    if (list.brokenAt >= 0)
    {
        if (list.wholeUntil <= 0)
        {
            note(u"and another one has gone on in the list of its files, or that is damaged: all of it may be lost"_s);
            return false;
        }
        hasHelped = cutOffHalf(database, list, &endOfList, pauses);
        if (!hasHelped && (list.brokenAt >= 0 || list.log.isEmpty()))
        {
            note(u"and the list of its files is not whole, but cannot be changed now: all of it stays as it is"_s);
            return false;
        }
        if (hasHelped) { noteCut(list, u"the list of its files"_s); }
        log = endOfLog(database);                           // Somebody may have written there meanwhile.
    }
    if (cutOffHalf(database, log, &endOfLog, pauses))
    {
        noteCut(log, u"its log"_s);
        return true;
    }
    if (log.brokenAt < 0) { return hasHelped; }             // Or it is a whole one by now.
    if (const qint64 room = database.endsWith(LocalStorage) ? freeBytes(database) : -1; room >= 0 && room < SpareBytes + 2 * log.bytes)
    {
        note(u"and there is too little room on the disk for a new log"_s);
        return hasHelped;
    }
    QFile next(database + u'/' + QString::number(filesOf(database).highest + 1).rightJustified(6, u'0') + u".log"_s);
    if (!next.open(QIODevice::WriteOnly | QIODevice::NewOnly))
    {
        note(u"and there can be no new log: "_s + next.errorString());
        return hasHelped;
    }
    next.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    note(log.wholeUntil < 0 ? u"and another one has gone on in its log, or that is damaged: some of it may be lost, and begins a new log"_s
                            : u"and begins a new log"_s);
    return true;
}

} // namespace

#ifndef Q_OS_WIN
bool isOpenHere(const QString& path)
{
    const QString real = QFileInfo(path).canonicalFilePath();
    const QDir own(u"/proc/self/fd"_s);
    const QStringList numbers = own.entryList(QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot);
    return !real.isEmpty() && std::ranges::any_of(numbers, [&](const QString& number) { return QFile::symLinkTarget(own.filePath(number)) == real; });
}
#endif

qsizetype brokenAt(const QByteArray& block)
{
    return recordsIn(block).brokenAt;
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
    int pauses = MostPauses;
    return static_cast<int>(std::ranges::count_if(databases, [&](const QString& database) { return mend(database, profile, freeBytes, pauses); }));
}

} // namespace hub
