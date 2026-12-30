/**
 * @file SelfTestStorage.h
 * @brief For the self-test: what lies on the disk of the storage in which a page misses something, in lines for the log.
 *
 * A page that misses its localStorage says nothing about the reason, and each has another remedy:
 *  - It finds an older value, and the newest is in the log all the same, behind a place where that is broken: a browser was ended in the middle
 *    of a write, and whatever is stored is lost at every start. See engine/common/StorageLogs.h.
 *  - It finds an older value, the newest is nowhere, and no log is broken: the browser has not written it.
 *  - It finds nothing, and the files are new: the browser has thrown the database away, with LevelDB's own log. A line of the program before
 *    that says so if the list of files was broken: a browser was ended in the middle of a write there.
 *  - It finds the newest value, but not what it stored once and long ago: that is the same, only that LevelDB has opened the database without a
 *    word, as it was before the half record.
 *  - It finds nothing, and nobody has the database open though the page is there: the browser keeps everything in memory only.
 * With "storage-before" in the Windows lab nothing is done about half a record. After the last check there, which puts one into the list of files
 * of the first app and one into the log of the second, the first should miss what it stored only once and the second its newest value, both at the
 * second start. An app that misses nothing says that Edge does not do what Chromium's source says.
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

enum class Cut { Log, List };

/** Leaves half a record at the end of the log of localStorage, or of its list of files, as a browser does that is ended between two calls.
 *  False: it can't be done as long as somebody has the database open, or there is none. */
bool cutStorageShort(const QString& profileFolder, Cut where);

} // namespace hub
