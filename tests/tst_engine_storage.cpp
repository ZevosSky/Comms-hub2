/**
 * @file tst_engine_storage.cpp
 * @brief What the pages store after their browser was ended in the middle of a write: which logs of LevelDB can be used again, and that all
 *        the others get a new one beside them, with nothing else changed. It needs no engine. How LevelDB itself takes that is in the self-test.
 */
#include "engine/common/StorageLogs.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cstdint>

using namespace Qt::StringLiterals;
using namespace hub;

namespace
{

constexpr qsizetype BlockBytes = 32 * 1024;
constexpr qsizetype HeaderBytes = 7;

/** Slow and plain, so that it is not the same code as the one that is tested. */
std::uint32_t sumOf(const QByteArray& bytes)
{
    std::uint32_t sum = 0xFFFFFFFFU;
    for (const char byte : bytes)
    {
        sum ^= static_cast<std::uint8_t>(byte);
        for (int bit = 0; bit < 8; ++bit) { sum = (sum & 1U) != 0 ? (sum >> 1) ^ 0x82F63B78U : sum >> 1; }
    }
    sum = ~sum;
    return ((sum >> 15) | (sum << 17)) + 0xA282EAD8U;
}

/** What LevelDB adds for a record to a log of this length, as log::Writer does it. */
QByteArray recordAt(qsizetype length, QByteArray record)
{
    QByteArray added;
    bool isFirst = true;
    do
    {
        const qsizetype left = BlockBytes - (length + added.size()) % BlockBytes;
        if (left < HeaderBytes) { added.append(left, '\0'); continue; }
        const QByteArray part = record.first(std::min(record.size(), left - HeaderBytes));
        record.remove(0, part.size());
        const char kind = isFirst ? (record.isEmpty() ? '\1' : '\2') : (record.isEmpty() ? '\4' : '\3');
        const std::uint32_t sum = sumOf(kind + part);
        for (int shift = 0; shift < 32; shift += 8) { added.append(static_cast<char>(sum >> shift & 0xFFU)); }
        added.append(static_cast<char>(part.size() & 0xFF)).append(static_cast<char>(part.size() >> 8)).append(kind).append(part);
        isFirst = false;
    } while (isFirst || !record.isEmpty());
    return added;
}

QByteArray logWith(const QList<QByteArray>& records)
{
    QByteArray log;
    for (const QByteArray& record : records) { log += recordAt(log.size(), record); }
    return log;
}

/** Of a whole log. */
bool endsWell(const QByteArray& log)
{
    return brokenAt(log.isEmpty() ? log : log.sliced((log.size() - 1) / BlockBytes * BlockBytes)) < 0;
}

void write(const QString& path, const QByteArray& bytes)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
}

QMap<QString, QByteArray> filesIn(const QString& folder)
{
    QMap<QString, QByteArray> files;
    for (QDirIterator all(folder, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); all.hasNext();)
    {
        QFile file(all.next());
        files.insert(QDir(folder).relativeFilePath(file.fileName()), file.open(QIODevice::ReadOnly) ? file.readAll() : "?");
    }
    return files;
}

const QByteArray Whole = logWith({ "one", "two" });
const QByteArray Half = Whole + recordAt(Whole.size(), "three").first(HeaderBytes);
const auto Storage = u"/Local Storage/leveldb"_s;
const auto Site = u"/IndexedDB/https_chat.example.com_0.indexeddb.leveldb"_s;
const auto Frame = u"/WebStorage/17/IndexedDB/indexeddb.leveldb"_s;

/** With a log of its own, and beside it whatever else lies there. */
void makeDatabase(const QString& folder, const QByteArray& log, const QByteArray& list = Whole)
{
    write(folder + u"/CURRENT"_s, "MANIFEST-000001\n");
    write(folder + u"/MANIFEST-000001"_s, list);
    write(folder + u"/000003.log"_s, log);
    write(folder + u"/LOCK"_s, {});
    write(folder + u"/LOG"_s, "Reusing old log\n");
    write(folder + u"/LOG.old"_s, "Reusing old log\n");
}

} // namespace

class EngineStorage : public QObject
{
    Q_OBJECT

private slots:
    void knowsWhatLevelDbWrites();
    void knowsEveryCut();
    void knowsWhatWasWrittenBehindACut();
    void knowsZeros();
    void knowsWhereBlocksEnd();
    void beginsANewLog();
    void leavesWhatIsWhole();
    void leavesWhatItCannotHelp();
    void needsRoomOnTheDisk();
    void countsEveryNumber();
};

/** Three sessions of LevelDB itself, each with one record: the log, and the list of files. */
void EngineStorage::knowsWhatLevelDbWrites()
{
    const QByteArray log = QByteArray::fromBase64(
        "3DZA1RkAAQEAAAAAAAAAAQAAAAEDa2V5B3ZhbHVlIDBBN3cwGQABAgAAAAAAAAABAAAAAQNrZXkHdmFsdWUgMXkhqZ8ZAAEDAAAAAAAAAAEAAAABA2tleQd2"
        "YWx1ZSAy");
    const QByteArray list = QByteArray::fromBase64(
        "lXy5xSIAAQEabGV2ZWxkYi5CeXRld2lzZUNvbXBhcmF0b3ICAAMCBAA=");
    for (const QByteArray& one : { log, list })
    {
        QVERIFY(one.size() > 20);
        QVERIFY(endsWell(one));
        QVERIFY(!endsWell(one.chopped(1)));
    }
}

void EngineStorage::knowsEveryCut()
{
    for (const qsizetype before : { qsizetype(0), qsizetype(100), BlockBytes - 60, 3 * BlockBytes - 7, 3 * BlockBytes - 4 })
    {
        const QByteArray log = before == 0 ? QByteArray() : logWith({ QByteArray(before - HeaderBytes * ((before - 1) / BlockBytes + 1), 'x') });
        QCOMPARE(log.size(), before);
        QVERIFY(endsWell(log));
        const QByteArray added = recordAt(before, QByteArray(120, 'y'));
        QVERIFY(endsWell(log + added));
        // Nothing but zeros at the end of a block: the next record begins behind them, whether they are there or not.
        const qsizetype empty = BlockBytes - (before - 1) % BlockBytes - 1 < HeaderBytes ? BlockBytes - (before - 1) % BlockBytes - 1 : 0;
        for (qsizetype cut = empty + 1; cut < added.size(); ++cut)
        {
            QVERIFY2(!endsWell(log + added.first(cut)), qPrintable(u"%1 bytes behind %2"_s.arg(cut).arg(before)));
        }
        for (qsizetype cut = 0; cut <= empty; ++cut) { QVERIFY(endsWell(log + added.first(cut))); }
    }
}

/** What the next browser has made of it. */
void EngineStorage::knowsWhatWasWrittenBehindACut()
{
    for (qsizetype cut = 1; cut < HeaderBytes + 50; ++cut)
    {
        QByteArray log = Whole + recordAt(Whole.size(), QByteArray(50, 'y')).first(cut);
        for (int session = 0; session < 20; ++session)
        {
            log += recordAt(log.size(), QByteArray(50, 'z'));
            QVERIFY2(!endsWell(log), qPrintable(u"%1 bytes, session %2"_s.arg(cut).arg(session)));
        }
        // From the next block on LevelDB finds everything again.
        while (log.size() <= BlockBytes) { log += recordAt(log.size(), QByteArray(5000, 'z')); }
        log += recordAt(log.size(), "last");
        QVERIFY(endsWell(log));
    }
}

void EngineStorage::knowsZeros()
{
    for (const int zeros : { 1, 6, 7, 8, 300 })
    {
        const QByteArray log = Whole + QByteArray(zeros, '\0');
        QCOMPARE(brokenAt(log), Whole.size());
        QCOMPARE(brokenAt(log + recordAt(log.size(), "behind")), Whole.size());
    }
}

void EngineStorage::knowsWhereBlocksEnd()
{
    QVERIFY(endsWell({}));
    const QByteArray full = logWith({ QByteArray(BlockBytes - HeaderBytes, 'x') });
    QCOMPARE(full.size(), BlockBytes);
    QVERIFY(endsWell(full));
    QVERIFY(endsWell(full + recordAt(full.size(), "next")));
    // A long record, ended between two of its parts. A strict reader does not forgive that either.
    const QByteArray longOne = logWith({ QByteArray(3 * BlockBytes, 'x') });
    QVERIFY(endsWell(longOne));
    QVERIFY(!endsWell(longOne.first(BlockBytes)));
    QVERIFY(!endsWell(longOne.first(2 * BlockBytes)));
}

void EngineStorage::beginsANewLog()
{
    const QTemporaryDir folder;
    const QString profile = folder.path();
    makeDatabase(profile + Storage, Half);
    makeDatabase(profile + Site, Half);
    makeDatabase(profile + Frame, Half);
    QVERIFY(QDir().mkpath(profile + u"/WebStorage/18"_s));  // Without a database.
    QMap<QString, QByteArray> wanted = filesIn(profile);
    for (const QString& database : { Storage, Site, Frame }) { wanted.insert(database.sliced(1) + u"/000004.log"_s, {}); }
    QCOMPARE(endOfLog(profile + Storage).log, profile + Storage + u"/000003.log"_s);
    QCOMPARE(endOfLog(profile + Storage).bytes, Half.size());
    QCOMPARE(endOfLog(profile + Storage).brokenAt, Whole.size());
    for (int n = 0; n < 3; ++n) { QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^app-chat a browser was ended .* begins a new log$"_s)); }
    QCOMPARE(beginNewLogs(profile, u"app-chat"_s), 3);
    QCOMPARE(filesIn(profile), wanted);
    QCOMPARE(endOfLog(profile + Storage).brokenAt, -1);
    // A browser that does not get as far as the database may come again and again.
    QCOMPARE(beginNewLogs(profile, u"app-chat"_s), 0);
    QCOMPARE(filesIn(profile), wanted);
}

void EngineStorage::leavesWhatIsWhole()
{
    const QTemporaryDir folder;
    const QString profile = folder.path();
    QCOMPARE(beginNewLogs(profile + u"/none"_s, u"app-chat"_s), 0);
    QCOMPARE(endOfLog(profile + Storage).log, QString());
    QCOMPARE(beginNewLogs(profile, u"app-chat"_s), 0);
    QVERIFY(QDir(profile).isEmpty());
    makeDatabase(profile + Storage, Whole);
    makeDatabase(profile + Site, {});
    // An older one is never written to again.
    write(profile + Site + u"/000002.log"_s, Half);
    const QMap<QString, QByteArray> before = filesIn(profile);
    QCOMPARE(endOfLog(profile + Storage).brokenAt, -1);
    QCOMPARE(beginNewLogs(profile, u"app-chat"_s), 0);
    QCOMPARE(filesIn(profile), before);
}

void EngineStorage::leavesWhatItCannotHelp()
{
    const QTemporaryDir folder;
    const QString profile = folder.path();
    const auto staysAsItIs = [&]
    {
        const QMap<QString, QByteArray> before = filesIn(profile);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^app-chat .* stays as it is$"_s));
        QCOMPARE(beginNewLogs(profile, u"app-chat"_s), 0);
        QCOMPARE(filesIn(profile), before);
    };
    makeDatabase(profile + Storage, Half, Half);            // With a new log LevelDB would write into this list, behind the half record.
    staysAsItIs();
    makeDatabase(profile + Storage, Whole, Half);           // Nor can the next write there be kept from breaking it. But somebody has to say so.
    staysAsItIs();
    for (const QByteArray& current : { QByteArray(), QByteArray("MANIFEST-000001"), QByteArray("MANIFEST-000009\n"), QByteArray("../MANIFEST-000001\n") })
    {
        makeDatabase(profile + Storage, Half);
        write(profile + Storage + u"/CURRENT"_s, current);
        staysAsItIs();
    }
    QVERIFY(QFile::remove(profile + Storage + u"/CURRENT"_s));
    staysAsItIs();
    QCOMPARE(endOfList(profile + Storage).log, QString());
    makeDatabase(profile + Storage, Whole, Half);
    QCOMPARE(endOfList(profile + Storage).log, profile + Storage + u"/MANIFEST-000001"_s);
    QCOMPARE(endOfList(profile + Storage).brokenAt, Whole.size());
}

/** LevelDB opens such a database on a full disk, but not one with a new log, and then Chromium deletes localStorage. IndexedDB it does not. */
void EngineStorage::needsRoomOnTheDisk()
{
    const QTemporaryDir folder;
    const QString profile = folder.path();
    makeDatabase(profile + Storage, Half);
    makeDatabase(profile + Site, Half);
    const auto isFull = [](const QString&) { return qint64(0); };
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^app-chat .* too little room on the disk: all of it stays as it is$"_s));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^app-chat a browser was ended .* begins a new log$"_s));
    QCOMPARE(beginNewLogs(profile, u"app-chat"_s, isFull), 1);
    QVERIFY(QFile::exists(profile + Site + u"/000004.log"_s));
    const QMap<QString, QByteArray> before = filesIn(profile);
    int asked = 0;
    for (const qint64 room : { qint64(0), qint64(100'000), qint64(64 * 1024 * 1024) + Half.size() - 1 })
    {
        const auto freeBytes = [&](const QString& database) { asked += database == profile + Storage ? 1 : 100; return room; };
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^app-chat .* too little room on the disk: all of it stays as it is$"_s));
        QCOMPARE(beginNewLogs(profile, u"app-chat"_s, freeBytes), 0);
        QCOMPARE(filesIn(profile), before);
    }
    QCOMPARE(asked, 3);
    // As soon as there is room again, or if nobody can say.
    for (const qint64 room : { qint64(64 * 1024 * 1024) + Half.size(), qint64(-1) })
    {
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^app-chat a browser was ended .* begins a new log$"_s));
        QCOMPARE(beginNewLogs(profile, u"app-chat"_s, [room](const QString&) { return room; }), 1);
        QVERIFY(QFile::remove(profile + Storage + u"/000004.log"_s));
    }
    QVERIFY(freeBytesFor(profile) > 0);
    QCOMPARE(freeBytesFor(profile + u"/none"_s), -1);
}

/** Tables, lists and logs share them. */
void EngineStorage::countsEveryNumber()
{
    const QTemporaryDir folder;
    const QString storage = folder.path() + Storage;
    makeDatabase(storage, Whole);
    write(storage + u"/000012.log"_s, Half);
    write(storage + u"/000009.ldb"_s, "table");
    write(storage + u"/000013.ldb"_s, "table");
    write(storage + u"/000015.dbtmp"_s, "rest");
    write(storage + u"/MANIFEST-000014"_s, Whole);
    write(storage + u"/notes-000099.log.txt"_s, "somebody's own");
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^app-chat a browser was ended .* begins a new log$"_s));
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    QVERIFY(QFile::exists(storage + u"/000016.log"_s));
    // More than six digits, and in the order of the numbers, not of the names.
    write(storage + u"/999999.log"_s, Whole);
    write(storage + u"/1000000.log"_s, Half);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^app-chat a browser was ended .* begins a new log$"_s));
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    QVERIFY(QFile::exists(storage + u"/1000001.log"_s));
}

QTEST_GUILESS_MAIN(EngineStorage)
#include "tst_engine_storage.moc"
