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
 * THE WAY OUT. LevelDB goes on only in the newest log. What is in an older one it puts into a table, with its half record left out, and never
 * writes there again. So an empty file with the next number is all it takes. LevelDB does the same whenever a log is full, so it is prepared
 * for that at any moment, also after another end by force. Nothing that is there is changed or deleted in here.
 *
 * A FULL DISK leaves half records by itself. LevelDB alone can open such a database without writing anything, but after the new log it has to
 * write a table first. If it can't, it refuses.
 *  - After that Chromium deletes localStorage, whatever the reason was. So that stays as it is until there is room again.
 *  - IndexedDB it deletes only if that is broken. The page has none while the disk is full, and then has everything. Without the new log it
 *    would go on behind the half record, and be broken at a later start.
 *
 * What was being written is lost once, as before. The list of tables (MANIFEST) can be cut off in the same way, though it is written far more
 * seldom. A new log makes LevelDB write there at once, so then everything stays as it is, and the database may be lost as before: LevelDB
 * refuses it at the start after its next write there, and Chromium deletes it. With a LevelDB that wrote all the time and was ended at any
 * moment, there were some fifteen broken logs for each broken list.
 *
 * All of this was read in the source of Chromium 158 and tried with its LevelDB, ended after any number of bytes. Of 800 ends in a log 799 cost
 * something at a later start, and none with the new log. An empty log that comes while the database is open does it no harm either.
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
    qint64 brokenAt = -1;                                   ///< As above, but from the start of the log. -1 as well if it can't be read.
};

/** Of the log in which the next browser goes on. */
LogEnd endOfLog(const QString& database);

/** Of the list of tables that counts, which is written like a log. */
LogEnd endOfList(const QString& database);

/** The folders of the databases in which the pages of a profile store something: localStorage, and IndexedDB for each site. They may not be there. */
QStringList storageOf(const QString& profileFolder);

/** How much this user can still write to the disk with this folder. -1: nobody knows. */
qint64 freeBytesFor(const QString& folder);

/** Before a browser gets this profile, and while none has it. Costs a few small reads. Returns how many databases have got a new log.
 *  `profile`: its name, for the program's own log. `freeBytes`: only the tests have a disk of their own. */
int beginNewLogs(const QString& profileFolder, const QString& profile, const std::function<qint64(const QString&)>& freeBytes = &freeBytesFor);

} // namespace hub
