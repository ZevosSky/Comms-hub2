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
 * for that at any moment, also after another end by force. No byte of what is there is changed or deleted in here.
 *
 * What was being written is lost once, as before.
 *
 * THE LIST OF FILES (MANIFEST) is written in the same way, only far more seldom, and LevelDB goes on behind half a record there as well. Then a
 * later start refuses the whole database, and Chromium deletes it. Or that start says nothing and opens it as it was before the half record: the
 * newest values are there, and what a page stored once and long ago, such as a sign-in, is gone. But as long as nobody has gone on in the list,
 * everything is still there, for LevelDB deletes old files only after the record about them. So again it only has to be kept from going on. It
 * needs the right to add something to the list, and without that it begins a new one, as it does when a list has become long. To take away the
 * right to write to the broken one is all that is done here. LevelDB deletes it as soon as the new one counts.
 *  - A new log makes LevelDB write to its list at once. So the list comes first, and if anybody may still write to it, there is no new log
 *    either: root may, and so may everybody in a folder that knows no rights, such as the encrypted one on Linux.
 *  - Nothing here helps against a list in which a browser has gone on already.
 *
 * A FULL DISK leaves half records by itself. LevelDB alone can open such a database without writing anything, but with either remedy it has to
 * write first. If it can't, it refuses.
 *  - After that Chromium deletes localStorage, whatever the reason was. So that stays as it is until there is room again.
 *  - IndexedDB it deletes only if that is broken. The page has none while the disk is full, and then has everything. Without the remedies it
 *    would go on behind the half record, and be broken at a later start.
 *
 * All of this was read in the source of Chromium 158 and tried with its LevelDB on Linux, ended after any number of bytes.
 *  - Of 800 ends in a log 799 cost something at a later start, and none with the new log.
 *  - Of 3731 ends in the list, one after each byte, 2755 cost the whole database at a later start, and some more an old value. With the remedies
 *    none of 22318 cost anything, though in most of these they were ended as well, before each of their steps.
 *  - The remedies do no harm either if they come while the database is open.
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
    bool goesOn = false;                                    ///< Whole records lie behind that place: a browser has written there since.
};

/** Of the log in which the next browser goes on. */
LogEnd endOfLog(const QString& database);

/** Of the list of files that counts, which is written like a log. */
LogEnd endOfList(const QString& database);

/** The folders of the databases in which the pages of a profile store something: localStorage, and IndexedDB for each site. They may not be there. */
QStringList storageOf(const QString& profileFolder);

/** How much this user can still write to the disk with this folder. -1: nobody knows. */
qint64 freeBytesFor(const QString& folder);

/** Before a browser gets this profile, and while none has it. Costs a few small reads. Returns how many databases it has helped.
 *  `profile`: its name, for the program's own log. `freeBytes`: only the tests have a disk of their own. */
int beginNewLogs(const QString& profileFolder, const QString& profile, const std::function<qint64(const QString&)>& freeBytes = &freeBytesFor);

} // namespace hub
