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

namespace hub
{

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

} // namespace hub
