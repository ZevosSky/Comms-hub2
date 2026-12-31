/**
 * @file StorageLogs.h
 * @brief Keeps a browser that was ended in the middle of a write from losing what its pages store from then on, at every start.
 *
 * THE TROUBLE. Chromium keeps localStorage and IndexedDB in databases of LevelDB. Whatever a page stores goes to the end of a log: seven bytes
 * that say how long the record is and what its sum is, and then the record, one call for each. Ended between the two, by the Task Manager or
 * by a crash, a browser leaves half a record there.
 *  - The next one takes that for the end of the log, says nothing, and has everything from before. But it goes on writing in the same log, right
 *    behind the half one (Options::reuse_logs. Chromium has it off on ChromeOS, where it had damaged too many databases).
 *  - The one after that reads the half record together with what lies behind it. The sum is wrong, so LevelDB skips the rest of these 32 KB,
 *    and goes on writing there. So does the next one, and so on: whatever is stored is gone at the next start, though every end was a normal
 *    one. An app that keeps its sign-in there is signed out each time. With 500 bytes for each start that went on for 43 of them.
 *  - IndexedDB is stricter. It takes the wrong sum for a broken database, deletes all of it, and begins with an empty one.
 * Zeros at the end, as a power cut leaves them, do the first to localStorage as well.
 *
 * THE LIST OF FILES (MANIFEST) is written in the same way, only far more seldom, and LevelDB goes on behind half a record there as well. Then a
 * later start refuses the whole database, and Chromium deletes it. Or that start says nothing and opens it as it was before the half record: the
 * newest values are there, and what a page stored once and long ago, such as a sign-in, is gone.
 * What cannot be read may also lie further back in a list. Some of that LevelDB passes over without a word, such as zeros up to the end of these
 * 32 KB, and lives on. For the rest it refuses the list, whatever is done here. So of a list, too, only the last 32 KB say whether it needs help.
 *
 * THE WAY OUT. At the first start after such an end LevelDB passes over the half record, and has everything. So it is taken off before that
 * start, from the list and from the log. Then the files end as after an end that was none by force, and that start finds what it would have found
 * without this. LevelDB has nothing to write for it, so it does not matter whether the disk is full or whether files have rights.
 *  - Only half a record is taken off, or zeros. Whatever else can't be read stays: this program may be older than the browser.
 *  - And only if nobody has the database, nor can write to the file: a moment later the half record could be a whole one.
 *  - Whole records go with it if another browser has put them behind a half one that says it is longer than all of them. A page was told that they
 *    are stored, but LevelDB takes them for the rest of the half one and never finds them. They are lost in any case, and the program's own log
 *    says so.
 * What was being written is lost once, as before.
 *
 * IF A BROWSER HAS GONE ON already behind half a record,
 *  - a log gets an empty one with the next number beside it. What is in the older one LevelDB puts into a table, without what it can't read, and
 *    never writes there again. It does the same whenever a log is full. But that has to be written before the database opens, and if there is no
 *    room, LevelDB refuses. After that Chromium deletes localStorage, whatever the reason was. So without room there is no new log for that.
 *  - nothing here helps with a list. The program only says so in its own log.
 * It should be rare: the process in which Chromium writes all this may crash alone, and is started again without anybody asking this program.
 *
 * All of this was read in the source of Chromium 158 and tried with its LevelDB on Linux, ended after any number of bytes.
 */
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <functional>

namespace hub
{

/** Where the first record begins that LevelDB cannot read, and so nothing behind it either. -1: it finds again whatever is added.
 *  `block`: from the last multiple of 32 KB in a log to its end, or all 32 KB. */
qsizetype brokenAt(const QByteArray& block);

struct LogEnd
{
    QString log;                                            ///< Its path. Empty: there is none, or this is no database.
    qint64 bytes = 0;
    qint64 brokenAt = -1;                                   ///< In its last 32 KB, but from the start of the log. -1 as well if it can't be read.
    qint64 wholeUntil = -1;                                 ///< Behind this lies what LevelDB takes for half a record, or zeros. -1: nothing is
                                                            ///< broken, or more is.
    bool hasWholeBehind = false;                            ///< There are whole records in that half one, from another browser.
};

/** Of the log in which the next browser goes on. */
LogEnd endOfLog(const QString& database);

/** Of the list of files that counts, which is written like a log. */
LogEnd endOfList(const QString& database);

#ifndef Q_OS_WIN
/** Whether this program itself has the file open. Then nobody in here may open it as well: whoever closes a file gives up every lock that his
 *  program has on it. */
bool isOpenHere(const QString& path);
#endif

/** The folders of the databases in which the pages of a profile store something: localStorage, and IndexedDB for each site. They may not be there. */
QStringList storageOf(const QString& profileFolder);

/** How much this user can still write to the disk with this folder. -1: nobody knows. */
qint64 freeBytesFor(const QString& folder);

/** Before a browser gets this profile, and while none has it. Costs a few small reads, and 0.2 s at most of waiting if somebody still has a database
 *  that needs help. Returns how many it has helped.
 *  `profile`: its name, for the program's own log. `freeBytes`: only the tests have a disk of their own. */
int beginNewLogs(const QString& profileFolder, const QString& profile, const std::function<qint64(const QString&)>& freeBytes = &freeBytesFor);

} // namespace hub
