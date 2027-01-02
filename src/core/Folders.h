/**
 * @file Folders.h
 * @brief Folders of the rail: which apps stand together there. Only the rail and the right-click menus know of them; for everything else an
 *        app in a folder is an app like any other.
 *
 * The order of the rail stays one list of all apps, and the apps of a folder are next to each other in it. So a key that counts the apps, or
 * a Comms Hub without folders, needs to know nothing.
 */
#pragma once

#include "core/Types.h"

#include <QStringList>

namespace hub::folders
{

const Folder* byId(const QList<Folder>& folders, QStringView id);           ///< Null for an app. No app's id has a colon in it.
const Folder* holding(const QList<Folder>& folders, QStringView app);       ///< The one that the app is in, or null.
QString freeId(const QList<Folder>& folders);                               ///< "folder:1", for the next one.

/** Only what stands in `rail`, in its order, and each app in the first folder that has it. A folder with fewer than two goes. */
QList<Folder> normalized(const QList<Folder>& raw, const QStringList& rail);
/** The same order, but what is in a folder follows the first one of it. */
QStringList together(const QStringList& order, const QList<Folder>& folders);

} // namespace hub::folders
