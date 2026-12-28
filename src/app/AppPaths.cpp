/**
 * @file AppPaths.cpp
 * @brief Folder locations per platform, and their access rights.
 */
#include "app/AppPaths.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** What Linux writes when a program crashes, and no other file that happens to have such a name. */
bool isCoreFile(const QString& path)
{
    constexpr int KindAt = 16;
    constexpr char Core = 4;
    QFile file(path);
    const QByteArray start = file.open(QIODevice::ReadOnly) ? file.read(KindAt + 2) : QByteArray();
    return start.startsWith("\x7f""ELF") && start.size() == KindAt + 2 && start.at(KindAt) == Core && start.at(KindAt + 1) == 0;
}

} // namespace

AppPaths AppPaths::standard()
{
    AppPaths paths;
    paths.data = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
#ifdef Q_OS_WIN
    // Electron keeps its data in the roaming folder; AppDataLocation is that folder plus our own name.
    const QString roaming = QFileInfo(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).path();
#else
    const QString roaming = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
#endif
    if (!roaming.isEmpty()) { paths.electron = roaming + QStringLiteral("/Comms Hub"); }
    return paths;
}

AppPaths AppPaths::custom(const QString& folder)
{
    AppPaths paths;
    paths.data = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    return paths;
}

QString AppPaths::prepare() const
{
    const QString shown = QDir::toNativeSeparators(data);
    if (data.isEmpty()) { return QStringLiteral("Comms Hub could not find a folder for its settings."); }
    if (!QDir().mkpath(data)) { return QStringLiteral("Comms Hub could not create its folder %1.").arg(shown); }

    const QFileInfo folder(data);
    if (!folder.isDir() || !folder.isWritable()) { return QStringLiteral("Comms Hub cannot write to its folder %1.").arg(shown); }
#ifdef Q_OS_UNIX
    // Cookies live below: another account must not own the folder, nor be able to look inside it.
    if (folder.ownerId() != ::geteuid()) { return QStringLiteral("The folder %1 belongs to another user.").arg(shown); }
    if (!QFile::setPermissions(data, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
    {
        return QStringLiteral("Comms Hub could not make its folder %1 private.").arg(shown);
    }
#endif
    return {};
}

void AppPaths::discardDumps(bool isOurs) const
{
    QDir reports(profiles() + u"/EBWebView/Crashpad/reports"_s); // Edge's own, and it makes them when the user has never been asked.
    for (const QString& name : reports.entryList({ u"*.dmp"_s }, QDir::Files | QDir::Hidden)) { reports.remove(name); }
    if (!isOurs) { return; }
    QDir folder(data);
    for (const QString& name : folder.entryList({ u"core"_s, u"core.*"_s }, QDir::Files | QDir::Hidden))
    {
        if (isCoreFile(folder.filePath(name))) { folder.remove(name); }
    }
}

} // namespace hub
