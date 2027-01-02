/**
 * @file Folders.cpp
 * @brief See Folders.h.
 */
#include "core/Folders.h"

#include <QSet>

#include <algorithm>
#include <utility>

namespace hub::folders
{

namespace
{

constexpr QLatin1StringView Prefix("folder:");
constexpr qsizetype MaxIdLength = 32;

} // namespace

const Folder* byId(const QList<Folder>& folders, QStringView id)
{
    const auto found = std::ranges::find_if(folders, [&](const Folder& folder) { return folder.id == id; });
    return found == folders.end() ? nullptr : &*found;
}

const Folder* holding(const QList<Folder>& folders, QStringView app)
{
    const auto found = std::ranges::find_if(folders, [&](const Folder& folder) { return folder.apps.contains(app); });
    return found == folders.end() ? nullptr : &*found;
}

QString freeId(const QList<Folder>& folders)
{
    int number = 1;
    while (byId(folders, Prefix + QString::number(number))) { ++number; }
    return Prefix + QString::number(number);
}

QList<Folder> normalized(const QList<Folder>& raw, const QStringList& rail)
{
    QList<Folder> folders;
    QSet<QString> free(rail.begin(), rail.end());
    for (Folder folder : raw)
    {
        QSet<QString> own;
        for (const QString& app : std::as_const(folder.apps)) { if (free.contains(app)) { own.insert(app); } }
        if (own.size() < 2) { continue; }
        free.subtract(own);
        folder.apps = rail;
        folder.apps.removeIf([&](const QString& app) { return !own.contains(app); });
        // The second of two with one id gets another, as does one whose id could be an app's.
        if (!folder.id.startsWith(Prefix) || folder.id.size() > MaxIdLength || byId(folders, folder.id)) { folder.id.clear(); }
        folders.append(folder);
    }
    for (Folder& folder : folders) { if (folder.id.isEmpty()) { folder.id = freeId(folders); } }
    return folders;
}

QStringList together(const QStringList& order, const QList<Folder>& folders)
{
    QStringList result;
    for (const QString& id : order)
    {
        const Folder* const folder = holding(folders, id);
        if (!folder) { result.append(id); }
        else if (id == folder->apps.first()) { result.append(folder->apps); }
    }
    return result;
}

} // namespace hub::folders
