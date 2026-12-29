/**
 * @file PrivateFile.cpp
 * @brief See PrivateFile.h.
 */
#include "vault/PrivateFile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>

#ifdef Q_OS_WIN
#include <io.h>
#include <qt_windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr QFile::Permissions OwnerOnly = QFile::ReadOwner | QFile::WriteOwner;

bool toDisk(const QFile& file)
{
#ifdef Q_OS_WIN
    return ::_commit(file.handle()) == 0;
#else
    return ::fsync(file.handle()) == 0;
#endif
}

/** In one step, and also over a file that is there. */
bool moveOver(const QString& from, const QString& to)
{
#ifdef Q_OS_WIN
    // Virus scanners, indexers and sync tools hold files for a moment.
    for (int attempt = 0; attempt < 6; ++attempt)
    {
        if (attempt > 0) { QThread::msleep(5ul << attempt); }
        if (MoveFileExW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(from).utf16()), reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(to).utf16()),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            return true;
        }
    }
    return false;
#else
    if (std::rename(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) != 0) { return false; }
    // Until the folder is on the disk as well, a power cut can bring the old name back. Some file systems can't do this and
    // need not, and what is written is written.
    sendFolderToDisk(QFileInfo(to).path());
    return true;
#endif
}

} // namespace

void sendFolderToDisk(const QString& path)
{
#ifdef Q_OS_WIN
    Q_UNUSED(path);                                         // Windows sees to that itself, and to the order.
#else
    const int folder = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (folder < 0) { return; }
    ::fsync(folder);
    ::close(folder);
#endif
}

bool makePrivateFolder(const QString& path)
{
    const QFileInfo info(QDir::cleanPath(path));            // With a "/" at its end, the folder would be its own parent.
    if (path.isEmpty() || info.isDir()) { return !path.isEmpty(); }
    if (!QDir().mkpath(info.absolutePath())) { return false; }
#ifdef Q_OS_WIN
    return QDir().mkdir(info.filePath());                   // Folders below AppData are private already.
#else
    return QDir().mkdir(info.filePath(), OwnerOnly | QFile::ExeOwner);
#endif
}

bool writePrivateFile(const QString& path, QByteArrayView bytes)
{
    const QString beside = path + ".new"_L1;
    if (!deletePrivateFile(beside)) { return false; }       // Left by a crash.
    {
        QFile file(beside);
        // Made anew and with its rights from the start: in a folder that everybody may write to, nobody can put something there.
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly | QIODevice::Unbuffered, OwnerOnly)) { return false; }
        if (file.write(bytes.data(), bytes.size()) != bytes.size() || !toDisk(file))
        {
            file.close();
            file.remove();
            return false;
        }
    }
    SecretBytes now;
    const auto isThere = [&](const QString& where) { return readPrivateFile(where, bytes.size(), now) == FileReading::Ok && QByteArrayView(now) == bytes; };
    if (!isThere(beside) || !moveOver(beside, path))
    {
        deletePrivateFile(beside);
        return false;
    }
    return isThere(path);
}

FileReading readPrivateFile(const QString& path, qsizetype limit, SecretBytes& bytes)
{
    bytes.clear();
    const QFileInfo info(path);
    if (!info.exists()) { return info.isSymLink() ? FileReading::Failed : FileReading::Missing; }
    if (!info.isFile()) { return FileReading::Failed; }     // Reading a pipe would never end.
    QFile file(path);
#ifdef Q_OS_WIN
    for (int attempt = 1; !file.open(QIODevice::ReadOnly | QIODevice::Unbuffered); ++attempt)
    {
        if (attempt == 6) { return FileReading::Failed; }
        QThread::msleep(5ul << attempt);
    }
#else
    if (!file.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) { return FileReading::Failed; }
#endif
    bytes.resize(std::size_t(limit) + 1);
    qsizetype length = 0;
    while (length < qsizetype(bytes.size()))
    {
        const qint64 more = file.read(bytes.data() + length, qsizetype(bytes.size()) - length);
        if (more < 0) { bytes.clear(); return FileReading::Failed; }
        if (more == 0) { break; }
        length += more;
    }
    bytes.resize(std::size_t(length));
    return length > limit ? FileReading::Failed : FileReading::Ok;
}

bool deletePrivateFile(const QString& path)
{
    const QFileInfo info(path);
    return (!info.exists() && !info.isSymLink()) || QFile::remove(path) || !QFileInfo::exists(path);
}

} // namespace hub
