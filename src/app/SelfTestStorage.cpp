/**
 * @file SelfTestStorage.cpp
 * @brief See SelfTestStorage.h.
 */
#include "app/SelfTestStorage.h"

#include "engine/common/StorageLogs.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <array>

#ifdef Q_OS_WIN
#include "vault/Disk.h"
#include <qt_windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr qint64 MostPeeked = 64 * 1024 * 1024;
constexpr qsizetype MostLines = 20;   ///< Of LevelDB's own log. One start writes about five.
constexpr qsizetype NewestValues = 8; ///< Older ones say nothing.

#ifdef Q_OS_WIN
std::wstring whole(const QString& path)
{
    return (u"\\\\?\\"_s + QDir::toNativeSeparators(path)).toStdWString();
}
#endif

QString attributesOf([[maybe_unused]] const QString& path)
{
#ifdef Q_OS_WIN
    return u", attributes 0x"_s + QString::number(GetFileAttributesW(whole(path).c_str()), 16);
#else
    return {};
#endif
}

/** "sign-ins 7 8 9": those whose value is in these bytes. */
QString signInsIn(const QByteArray& bytes, const QStringList& values)
{
    QStringList found;
    for (qsizetype index = std::max<qsizetype>(0, values.size() - NewestValues); index < values.size(); ++index)
    {
        const QString& value = values.at(index);
        const QByteArray wide(reinterpret_cast<const char*>(value.utf16()), value.size() * 2);
        if (bytes.contains(value.toLatin1()) || bytes.contains(wide)) { found.append(QString::number(index + 1)); }
    }
    return found.isEmpty() ? u"none of the last sign-ins"_s : u"sign-in "_s + found.join(u' ');
}

QString describeFile(const QFileInfo& file)
{
    const auto timeOf = [](const QDateTime& when) { return when.isValid() ? when.toString(u"HH:mm:ss.zzz"_s) : u"nobody knows when"_s; };
    return u"%1: %2 bytes, made %3, changed %4%5"_s
        .arg(file.fileName(), QString::number(file.size()), timeOf(file.birthTime()), timeOf(file.lastModified()), attributesOf(file.filePath()));
}

/** What LevelDB says about its files. There is no key and no value in it, but some lines have the whole path, and that can have a name in it. */
QStringList ownLog(const QString& database, const QString& name)
{
    const QRegularExpression path(u"\\s(?:[A-Za-z]:)?[\\\\/].*[\\\\/]%1"_s.arg(QRegularExpression::escape(QDir(database).dirName())));
    QStringList lines = QString::fromUtf8(peek(database + u'/' + name)).split(u'\n', Qt::SkipEmptyParts);
    lines = lines.sliced(std::max<qsizetype>(0, lines.size() - MostLines));
    for (QString& line : lines) { line = name + u": "_s + line.trimmed().replace(path, u" ..."_s); }
    return lines;
}

QStringList describeDatabase(const QString& database, const QStringList& values)
{
    const QFileInfoList files = QDir(database).entryInfoList(QDir::Files | QDir::Hidden | QDir::System, QDir::Name);
    if (files.isEmpty()) { return { u"there is none"_s }; }
    QStringList lines { isDatabaseOpen(database) ? u"a browser has it open"_s : u"nobody has it open"_s };
    for (const QFileInfo& file : files)
    {
        QString line = describeFile(file);
        if (file.fileName() == "CURRENT"_L1) { line += u", names "_s + QString::fromLatin1(peek(file.filePath()).trimmed()); }
        if (file.suffix() == "log"_L1 || file.suffix() == "ldb"_L1) { line += u", has "_s + signInsIn(peek(file.filePath()), values); }
        lines.append(line);
    }
    if (const LogEnd end = endOfLog(database); end.brokenAt >= 0)
    {
        const QByteArray log = peek(end.log);
        const qsizetype at = std::min<qsizetype>(end.brokenAt, log.size());
        lines.append(u"%1 is broken at %2. Before that it has %3, and behind it %4"_s
                         .arg(QFileInfo(end.log).fileName(), QString::number(at), signInsIn(log.first(at), values), signInsIn(log.sliced(at), values)));
    }
    if (const LogEnd list = endOfList(database); list.brokenAt >= 0)
    {
        lines.append(u"%1 is broken at %2"_s.arg(QFileInfo(list.log).fileName(), QString::number(list.brokenAt)));
    }
    return lines + ownLog(database, u"LOG.old"_s) + ownLog(database, u"LOG"_s);
}

} // namespace

QByteArray peek(const QString& path)
{
#ifdef Q_OS_WIN
    const HANDLE file = CreateFileW(whole(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { return {}; }
    LARGE_INTEGER size {};
    DWORD got = 0;
    QByteArray bytes(GetFileSizeEx(file, &size) ? qsizetype(std::min<LONGLONG>(size.QuadPart, MostPeeked)) : 0, Qt::Uninitialized);
    if (!ReadFile(file, bytes.data(), DWORD(bytes.size()), &got, nullptr)) { got = 0; }
    CloseHandle(file);
    return bytes.first(got);
#else
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(MostPeeked) : QByteArray();
#endif
}

bool isDatabaseOpen(const QString& database)
{
#ifdef Q_OS_WIN
    return disk::isTaken(whole(database + u"/LOCK"_s));
#else
    // Whoever closes a file gives up every lock that his program has on it. So first of all: does this one have it?
    const QString lock = QFileInfo(database + u"/LOCK"_s).canonicalFilePath();
    if (lock.isEmpty()) { return false; }
    const QDir own(u"/proc/self/fd"_s);
    const QStringList numbers = own.entryList(QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot);
    if (std::ranges::any_of(numbers, [&](const QString& number) { return QFile::symLinkTarget(own.filePath(number)) == lock; })) { return true; }
    const int file = ::open(QFile::encodeName(lock).constData(), O_RDWR | O_CLOEXEC);
    if (file < 0) { return false; }
    struct flock asked {};
    asked.l_type = F_WRLCK;
    asked.l_whence = SEEK_SET;
    const bool isLocked = ::fcntl(file, F_GETLK, &asked) == 0 && asked.l_type != F_UNLCK;
    ::close(file);
    return isLocked;
#endif
}

QStringList describeStorage(const QString& profileFolder, const QStringList& values)
{
    QStringList lines;
    for (const QString& name : { u"Cookies"_s, u"Cookies-journal"_s })
    {
        for (const QString& folder : { u"/"_s, u"/Network/"_s })
        {
            if (const QFileInfo file(profileFolder + folder + name); file.exists()) { lines.append(describeFile(file)); }
        }
    }
    const QStringList databases = storageOf(profileFolder);
    for (const QString& database : databases)
    {
        lines.append(QDir(profileFolder).relativeFilePath(database) + u":"_s);
        for (const QString& line : describeDatabase(database, values)) { lines.append(u"  "_s + line); }
    }
    return lines;
}

bool cutStorageShort(const QString& profileFolder, Cut where)
{
    // A sum, the length and the kind of a record of 200 bytes, and then nothing.
    static constexpr std::array<char, 7> Half { '\x12', '\x34', '\x56', '\x78', '\xC8', '\0', '\1' };
    const QString database = storageOf(profileFolder).constFirst();
    const LogEnd end = where == Cut::Log ? endOfLog(database) : endOfList(database);
    if (end.log.isEmpty() || isDatabaseOpen(database)) { return false; }
    // LevelDB writes to its list when it has begun a new log. So there is one, and the next start has to write to the list again. No number is
    // as high as this one yet.
    if (where == Cut::List && !QFile(database + u"/900000.log"_s).open(QIODevice::WriteOnly)) { return false; }
#ifdef Q_OS_WIN
    // For nobody else, so Windows refuses it as long as anybody has it open.
    const HANDLE file = CreateFileW(whole(end.log).c_str(), FILE_APPEND_DATA, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { return false; }
    DWORD written = 0;
    const bool isDone = WriteFile(file, Half.data(), DWORD(Half.size()), &written, nullptr) && written == Half.size();
    CloseHandle(file);
    return isDone;
#else
    QFile file(end.log);
    return file.open(QIODevice::WriteOnly | QIODevice::Append) && file.write(Half.data(), Half.size()) == qint64(Half.size());
#endif
}

} // namespace hub
