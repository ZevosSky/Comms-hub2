/**
 * @file SelfTestStorage.h
 * @brief For the self-test: what lies on the disk of the storage in which a page misses something, in lines for the log.
 *
 * A page that misses its localStorage says nothing about the reason, and each has another remedy:
 *  - It finds an older value, and the newest is in the log all the same, behind a place where that is broken: a browser was ended in the middle
 *    of a write, and whatever is stored is lost at every start. See engine/common/StorageLogs.h.
 *  - It finds an older value, the newest is nowhere, and no log is broken: the browser has not written it.
 *  - It finds nothing, and the files are new: the browser has thrown the database away, with LevelDB's own log. A line of the program before
 *    that says so if the list of files was broken: a browser was ended in the middle of a write there, and nothing is done about that yet.
 *  - It finds nothing, and nobody has the database open though the page is there: the browser keeps everything in memory only.
 * Only the values that the self-test has made up are ever looked for, and no content is printed.
 */
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace hub
{

/** What is in a file, or nothing if the browser has it for itself alone. It can do with it whatever it wants meanwhile. */
QByteArray peek(const QString& path);

/** Whether a browser has this database of LevelDB. */
bool isDatabaseOpen(const QString& database);

/** `profileFolder`: as StorageLogs.h has it. `values`: of every sign-in so far, the first one first. */
QStringList describeStorage(const QString& profileFolder, const QStringList& values);

/** Leaves half a record at the end of the log of localStorage, as a browser does that is ended between two calls. False: it can't be done as
 *  long as somebody has the database open, or there is none. */
bool cutStorageShort(const QString& profileFolder);

} // namespace hub
