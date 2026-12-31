/**
 * @file tst_engine_storage.cpp
 * @brief What the pages store after their browser was ended in the middle of a write: which logs and lists of LevelDB can be used again, that
 *        only half a record is taken off the others, and only while nobody has them, and which logs get a new one beside them. It needs no
 *        engine. How LevelDB itself takes that is in the self-test.
 */
#include "engine/common/StorageLogs.h"
#ifdef Q_OS_LINUX
#include "vault/VaultMount.h"
#endif

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QMap>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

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
        files.insert(QDir(folder).relativeFilePath(file.fileName()), file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("?"));
    }
    return files;
}

const QByteArray Whole = logWith({ "one", "two" });
const QByteArray Half = Whole + recordAt(Whole.size(), "three").first(HeaderBytes);
const auto Storage = u"/Local Storage/leveldb"_s;
const auto Site = u"/IndexedDB/https_chat.example.com_0.indexeddb.leveldb"_s;
const auto Frame = u"/WebStorage/17/IndexedDB/indexeddb.leveldb"_s;

/** Half a record, and what a browser has written behind it since. */
const QByteArray GoneOn = Half + recordAt(Half.size(), "four");

/** The test fails if the program does not say this. */
void expectNote(const char* end)
{
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"^app-chat a browser was ended .* and %1$"_s.arg(QLatin1StringView(end))));
}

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
    void takesOffHalfARecord();
    void takesOffEveryCut_data();
    void takesOffEveryCut();
    void takesOffNothingElse_data();
    void takesOffNothingElse();
    void looksOnlyAtTheEnd_data();
    void looksOnlyAtTheEnd();
    void saysWhatIsLost();
    void leavesWhatSomebodyHasOpen();
    void waitsAMoment_data();
    void waitsAMoment();
    void looksAtTheLogAgain();
    void waitsOnlyOnce();
    void needsNoRoom();
    void worksInTheEncryptedFolder();
    void beginsANewLog();
    void leavesWhatIsWhole();
    void leavesWhatItCannotHelp();
    void needsRoomForANewLog();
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

void EngineStorage::takesOffHalfARecord()
{
    const QTemporaryDir folder;
    const QString profile = folder.path();
    makeDatabase(profile + Storage, Half, Half);
    makeDatabase(profile + Site, Half);
    makeDatabase(profile + Frame, Whole, Half);
    QVERIFY(QDir().mkpath(profile + u"/WebStorage/18"_s));  // Without a database.
    QMap<QString, QByteArray> wanted = filesIn(profile);
    for (QByteArray& file : wanted) { if (file == Half) { file = Whole; } }
    QCOMPARE(endOfLog(profile + Storage).log, profile + Storage + u"/000003.log"_s);
    QCOMPARE(endOfLog(profile + Storage).bytes, Half.size());
    QCOMPARE(endOfLog(profile + Storage).brokenAt, Whole.size());
    QCOMPARE(endOfLog(profile + Storage).wholeUntil, Whole.size());
    QCOMPARE(endOfList(profile + Storage).log, profile + Storage + u"/MANIFEST-000001"_s);
    QCOMPARE(endOfList(profile + Storage).wholeUntil, Whole.size());
    for (int n = 0; n < 2; ++n)
    {
        expectNote("half a record is taken off the list of its files");
        expectNote("half a record is taken off its log");
    }
    QCOMPARE(beginNewLogs(profile, u"app-chat"_s), 3);
    QCOMPARE(filesIn(profile), wanted);
    QCOMPARE(endOfLog(profile + Storage).brokenAt, -1);
    QCOMPARE(endOfList(profile + Storage).brokenAt, -1);
    QCOMPARE(beginNewLogs(profile, u"app-chat"_s), 0);
    QCOMPARE(filesIn(profile), wanted);
}

void EngineStorage::takesOffEveryCut_data()
{
    QTest::addColumn<qsizetype>("before");
    QTest::addColumn<qsizetype>("record");
    QTest::addColumn<int>("step");
    QTest::newRow("in a block") << qsizetype(500) << qsizetype(50) << 1;
    QTest::newRow("at the very beginning") << qsizetype(0) << qsizetype(30) << 1;
    QTest::newRow("over the end of a block") << BlockBytes - 30 << qsizetype(50) << 1;
    QTest::newRow("where only the first bytes of a record have room") << 2 * BlockBytes - HeaderBytes << qsizetype(20) << 1;
    QTest::newRow("behind the zeros at the end of a block") << BlockBytes - 4 << qsizetype(20) << 1;
    QTest::newRow("in a long one") << qsizetype(500) << 3 * BlockBytes << 1997;
}

/** Whatever part of a record was written, also with zeros behind it: afterwards the file is as it was before. */
void EngineStorage::takesOffEveryCut()
{
    QFETCH(const qsizetype, before);
    QFETCH(const qsizetype, record);
    QFETCH(const int, step);
    const QByteArray log = before == 0 ? QByteArray() : logWith({ QByteArray(before - HeaderBytes * ((before - 1) / BlockBytes + 1), 'x') });
    QCOMPARE(log.size(), before);
    const QByteArray added = recordAt(before, QByteArray(record, 'y'));
    const QTemporaryDir folder;
    const QString storage = folder.path() + Storage;
    makeDatabase(storage, Whole);
    // A list with nothing whole in it is none. LevelDB makes no such thing.
    const QStringList names = before == 0 ? QStringList { u"/000003.log"_s } : QStringList { u"/000003.log"_s, u"/MANIFEST-000001"_s };
    const qsizetype zerosBefore = before % BlockBytes == 0 || BlockBytes - before % BlockBytes >= HeaderBytes ? 0 : BlockBytes - before % BlockBytes;
    for (const QString& name : names)
    {
        const QMap<QString, QByteArray> wanted = [&] { write(storage + name, log); return filesIn(storage); }();
        for (qsizetype cut = zerosBefore + 1; cut < added.size(); cut += step)
        {
            for (const qsizetype zeros : { qsizetype(0), qsizetype(1), qsizetype(50), BlockBytes + 300 })
            {
                write(storage + name, log + added.first(cut) + QByteArray(zeros, '\0'));
                expectNote(name.endsWith(u".log"_s) ? "half a record is taken off its log" : "half a record is taken off the list of its files");
                QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
                QVERIFY2(filesIn(storage) == wanted, qPrintable(u"%1 bytes and %2 zeros in %3"_s.arg(cut).arg(zeros).arg(name)));
            }
        }
        write(storage + name, Whole);
    }
}

void EngineStorage::takesOffNothingElse_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::newRow("a browser has gone on behind it") << GoneOn;
    QTest::newRow("and was ended once more") << GoneOn + recordAt(GoneOn.size(), "five").first(HeaderBytes);
    QByteArray other = Whole + recordAt(Whole.size(), "three");
    other[other.size() - 1] = 'x';
    QTest::newRow("a whole one with another sum") << other;
    other = Whole + recordAt(Whole.size(), "three");
    other[Whole.size() + 6] = '\5';
    QTest::newRow("one of another kind") << other;
    other = Whole + recordAt(Whole.size(), "three").first(HeaderBytes);
    other[Whole.size() + 5] = '\xFF';
    QTest::newRow("one that is longer than a block") << other;
}

/** Whatever lies there may be somebody's sign-in, or written by a browser that this program does not know yet. */
void EngineStorage::takesOffNothingElse()
{
    QFETCH(const QByteArray, file);
    const QTemporaryDir folder;
    const QString storage = folder.path() + Storage;
    makeDatabase(storage, file);
    QVERIFY(endOfLog(storage).brokenAt > 0);
    QCOMPARE(endOfLog(storage).wholeUntil, -1);
    QMap<QString, QByteArray> wanted = filesIn(storage);
    wanted.insert(u"000004.log"_s, {});
    expectNote("begins a new log");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    QCOMPARE(filesIn(storage), wanted);
    // A new log would have LevelDB write to its list at once.
    for (const QByteArray& log : { Whole, Half })
    {
        QVERIFY(QDir(storage).removeRecursively());
        makeDatabase(storage, log, file);
        QVERIFY(endOfList(storage).brokenAt > 0);
        QCOMPARE(endOfList(storage).wholeUntil, -1);
        wanted = filesIn(storage);
        expectNote("another one has gone on in the list of its files, or that is damaged: all of it may be lost");
        QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 0);
        QCOMPARE(filesIn(storage), wanted);
    }
}

void EngineStorage::looksOnlyAtTheEnd_data()
{
    QTest::addColumn<QByteArray>("file");
    const QByteArray zeros = Whole + QByteArray(BlockBytes - Whole.size(), '\0');
    QTest::newRow("zeros up to the end of a block") << zeros + recordAt(zeros.size(), "behind");
    const QByteArray before = logWith({ QByteArray(BlockBytes - 2 * HeaderBytes, 'x') });
    QTest::newRow("the first part of one, without a byte of it") << before + recordAt(before.size(), "three").first(HeaderBytes)
                                                                       + recordAt(BlockBytes, "behind");
    // These two LevelDB does not forgive a list. For a log it matters only to IndexedDB.
    const QByteArray part = Whole + recordAt(Whole.size(), QByteArray(BlockBytes, 'x')).first(BlockBytes - Whole.size());
    QTest::newRow("the first part of one, and one with zeros at its end") << part + recordAt(part.size(), QByteArray("behind\0\0", 8));
    QByteArray damaged = logWith({ QByteArray(BlockBytes, 'x'), "behind" });
    damaged[100] = 'y';
    QTest::newRow("a wrong sum") << damaged;
}

/** Something was wrong long ago, and browsers have gone on in the next block. */
void EngineStorage::looksOnlyAtTheEnd()
{
    QFETCH(const QByteArray, file);
    const QByteArray half = recordAt(file.size(), "three").first(HeaderBytes);
    QVERIFY(file.size() > BlockBytes);
    QTest::failOnWarning();
    const QTemporaryDir folder;
    const QString storage = folder.path() + Storage;
    makeDatabase(storage, file, file);
    const QMap<QString, QByteArray> before = filesIn(storage);
    QCOMPARE(endOfList(storage).brokenAt, -1);
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 0);
    QCOMPARE(filesIn(storage), before);
    makeDatabase(storage, file + half, file + half);
    QCOMPARE(endOfList(storage).brokenAt, file.size());
    QCOMPARE(endOfList(storage).wholeUntil, file.size());
    expectNote("half a record is taken off the list of its files");
    expectNote("half a record is taken off its log");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    QCOMPARE(filesIn(storage), before);
    // A list like that must not keep the log from getting help.
    makeDatabase(storage, GoneOn, file);
    expectNote("begins a new log");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    QCOMPARE(filesIn(storage).value(u"MANIFEST-000001"_s), file);
    QVERIFY(QFile::exists(storage + u"/000004.log"_s));
}

/** A page was told that it is stored. */
void EngineStorage::saysWhatIsLost()
{
    QTest::failOnWarning();
    const QTemporaryDir folder;
    const QString storage = folder.path() + Storage;
    // Half a long one, and then whole ones that end before it would.
    QByteArray file = Whole + recordAt(Whole.size(), QByteArray(300, 'x')).first(HeaderBytes + 5);
    file += recordAt(file.size(), "a sign-in");
    makeDatabase(storage, file, file);
    QVERIFY(endOfLog(storage).hasWholeBehind);
    QCOMPARE(endOfLog(storage).wholeUntil, Whole.size());
    expectNote("half a record is taken off the list of its files, and what another one has put behind it: LevelDB does not find that, so it is lost");
    expectNote("half a record is taken off its log, and what another one has put behind it: LevelDB does not find that, so it is lost");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    QCOMPARE(filesIn(storage).value(u"000003.log"_s), Whole);
    QCOMPARE(filesIn(storage).value(u"MANIFEST-000001"_s), Whole);
    makeDatabase(storage, GoneOn);
    QVERIFY(!endOfLog(storage).hasWholeBehind);
    expectNote("another one has gone on in its log, or that is damaged: some of it may be lost, and begins a new log");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    // Of half a record alone nothing is lost but what was being written.
    makeDatabase(storage, Whole + recordAt(Whole.size(), QByteArray(300, 'x')).first(200));
    QVERIFY(!endOfLog(storage).hasWholeBehind);
}

/** What looks like half a record may be a whole one a moment later. */
void EngineStorage::leavesWhatSomebodyHasOpen()
{
    const QTemporaryDir folder;
    const QString storage = folder.path() + Storage;
    makeDatabase(storage, Half, Half);
    const QMap<QString, QByteArray> before = filesIn(storage);
    for (const QString& name : { u"/LOCK"_s, u"/MANIFEST-000001"_s })
    {
        QFile open(storage + name);
        QVERIFY(open.open(QIODevice::ReadWrite | QIODevice::ExistingOnly));
        expectNote("the list of its files is not whole, but cannot be changed now: all of it stays as it is");
        QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 0);
        QCOMPARE(filesIn(storage), before);
    }
    // A new log does no harm, even to a browser that has the database.
    write(storage + u"/MANIFEST-000001"_s, Whole);
    {
        QFile open(storage + u"/000003.log"_s);
        QVERIFY(open.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::ExistingOnly));
        expectNote("begins a new log");
        QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
        QCOMPARE(filesIn(storage).value(u"000003.log"_s), Half);
        QVERIFY(QFile::remove(storage + u"/000004.log"_s));
    }
    // Whoever only reads it, such as a backup, does not matter.
    QFile open(storage + u"/000003.log"_s);
    QVERIFY(open.open(QIODevice::ReadOnly));
    expectNote("half a record is taken off its log");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    QCOMPARE(filesIn(storage).value(u"000003.log"_s), Whole);
}

void EngineStorage::waitsAMoment_data()
{
    QTest::addColumn<QByteArray>("written");
    QTest::addColumn<bool>("isMapped");
    QTest::newRow("for a browser that writes nothing more") << QByteArray() << false;
    QTest::newRow("for one that ends in another half record") << QByteArray("th") << false;
    QTest::newRow("for one that ends the record") << QByteArray("three") << false;
    // Windows does not let anybody take something off such a file.
    QTest::newRow("for whoever looks for viruses") << QByteArray() << true;
}

/** `written`: what somebody else still writes before he is gone. */
void EngineStorage::waitsAMoment()
{
    QFETCH(const QByteArray, written);
    QFETCH(const bool, isMapped);
    QTest::failOnWarning();
    const bool isWhole = written == "three";
    for (const QString& name : { u"/MANIFEST-000001"_s, u"/000003.log"_s })
    {
        const QTemporaryDir folder;
        const QString storage = folder.path() + Storage;
        makeDatabase(storage, Whole);
        write(storage + name, Half);
        QMap<QString, QByteArray> wanted = filesIn(storage);
        wanted[name.sliced(1)] = isWhole ? Half + written : Whole;
        auto open = std::make_unique<QFile>(storage + name);
        QVERIFY(open->open(isMapped ? QIODevice::ReadOnly : QIODevice::WriteOnly | QIODevice::Append | QIODevice::ExistingOnly));
        QVERIFY(!isMapped || open->map(0, Half.size()));
        std::jthread closes([&open, &written]
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            if (!written.isEmpty()) { open->write(written); }
            open.reset();
        });
        const bool isLog = name.endsWith(u".log"_s);
        if (!isWhole) { expectNote(isLog ? "half a record is taken off its log" : "half a record is taken off the list of its files"); }
        QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), isWhole ? 0 : 1);
        closes.join();
        QCOMPARE(filesIn(storage), wanted);
    }
}

/** While this waits for the list, a browser is ended in the middle of a write to the log. */
void EngineStorage::looksAtTheLogAgain()
{
    QTest::failOnWarning();
    const QTemporaryDir folder;
    const QString storage = folder.path() + Storage;
    makeDatabase(storage, Whole, Half);
    QFile list(storage + u"/MANIFEST-000001"_s);
    QFile log(storage + u"/000003.log"_s);
    for (QFile* file : { &list, &log }) { QVERIFY(file->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::ExistingOnly)); }
    std::jthread ends([&]
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        log.write(Half.sliced(Whole.size()));
        log.close();
        list.close();
    });
    expectNote("half a record is taken off the list of its files");
    expectNote("half a record is taken off its log");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    ends.join();
    QCOMPARE(filesIn(storage).value(u"MANIFEST-000001"_s), Whole);
    QCOMPARE(filesIn(storage).value(u"000003.log"_s), Whole);
}

/** The windows of the program stand still for that long. */
void EngineStorage::waitsOnlyOnce()
{
    constexpr int Many = 30;
    const QTemporaryDir folder;
    std::vector<std::unique_ptr<QFile>> locks;
    for (int n = 0; n < Many; ++n)
    {
        const QString site = folder.path() + u"/IndexedDB/https_%1.example.com_0.indexeddb.leveldb"_s.arg(n);
        makeDatabase(site, Whole, Half);
        locks.push_back(std::make_unique<QFile>(site + u"/LOCK"_s));
        QVERIFY(locks.back()->open(QIODevice::ReadWrite | QIODevice::ExistingOnly));
        expectNote("the list of its files is not whole, but cannot be changed now: all of it stays as it is");
    }
    QElapsedTimer timer;
    timer.start();
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 0);
    // It would be more than five seconds if it waited for each of them.
    QVERIFY2(timer.elapsed() < 2500, qPrintable(u"%1 ms"_s.arg(timer.elapsed())));
}

/** A full disk leaves half records by itself. */
void EngineStorage::needsNoRoom()
{
    const QTemporaryDir folder;
    const QString storage = folder.path() + Storage;
    makeDatabase(storage, Half, Half);
    expectNote("half a record is taken off the list of its files");
    expectNote("half a record is taken off its log");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s, [](const QString&) { return qint64(0); }), 1);
    QCOMPARE(endOfList(storage).brokenAt, -1);
    QCOMPARE(endOfLog(storage).brokenAt, -1);
}

/** On Linux that is a folder of its own kind, which knows no rights. */
void EngineStorage::worksInTheEncryptedFolder()
{
#ifdef Q_OS_LINUX
    const QTemporaryDir folder;
    MasterKeys keys(1);
    keys[0].id = 1;
    std::memset(keys[0].key.data(), 7, SecretKey::Bytes);
    VaultMount shown;
    if (const VaultMount::Result result = shown.start(folder.path(), keys); result.problem != VaultMount::Problem::None)
    {
        QSKIP(qPrintable(u"There can be no encrypted folder here: %1 %2"_s.arg(int(result.problem)).arg(result.detail)));
    }
    const QString profile = shown.path() + u"/app-chat"_s;
    makeDatabase(profile + Storage, Half, Half);
    makeDatabase(profile + Site, GoneOn);
    QMap<QString, QByteArray> wanted = filesIn(profile);
    for (QByteArray& file : wanted) { if (file == Half) { file = Whole; } }
    wanted.insert(Site.sliced(1) + u"/000004.log"_s, {});
    {
        QFile open(profile + Storage + u"/MANIFEST-000001"_s);
        QVERIFY(open.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::ExistingOnly));
        expectNote("the list of its files is not whole, but cannot be changed now: all of it stays as it is");
        expectNote("begins a new log");
        QCOMPARE(beginNewLogs(profile, u"app-chat"_s), 1);
        QCOMPARE(filesIn(profile + Storage).value(u"MANIFEST-000001"_s), Half);
    }
    expectNote("half a record is taken off the list of its files");
    expectNote("half a record is taken off its log");
    QCOMPARE(beginNewLogs(profile, u"app-chat"_s), 1);
    QCOMPARE(filesIn(profile), wanted);
    {
        QFile log(profile + Storage + u"/000003.log"_s);    // As the next browser does.
        QVERIFY(log.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::ExistingOnly) && log.write(recordAt(Whole.size(), "three")) > 0);
        wanted[Storage.sliced(1) + u"/000003.log"_s] += recordAt(Whole.size(), "three");
    }
    shown.end();
    // From the disk, and not from what the system still knew.
    QCOMPARE(shown.start(folder.path(), keys).problem, VaultMount::Problem::None);
    QCOMPARE(filesIn(shown.path() + u"/app-chat"_s), wanted);
#else
    QSKIP("Only on Linux.");
#endif
}

/** If a browser has gone on behind half a record. */
void EngineStorage::beginsANewLog()
{
    const QTemporaryDir folder;
    const QString profile = folder.path();
    makeDatabase(profile + Storage, GoneOn);
    makeDatabase(profile + Site, GoneOn);
    makeDatabase(profile + Frame, GoneOn, Half);
    QMap<QString, QByteArray> wanted = filesIn(profile);
    for (const QString& database : { Storage, Site, Frame }) { wanted.insert(database.sliced(1) + u"/000004.log"_s, {}); }
    wanted.insert(Frame.sliced(1) + u"/MANIFEST-000001"_s, Whole);
    QCOMPARE(endOfLog(profile + Storage).brokenAt, Whole.size());
    QCOMPARE(endOfLog(profile + Storage).wholeUntil, -1);
    expectNote("half a record is taken off the list of its files");
    for (int n = 0; n < 3; ++n) { expectNote("begins a new log"); }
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
    for (const QByteArray& current : { QByteArray(), QByteArray("MANIFEST-000001"), QByteArray("MANIFEST-000009\n"), QByteArray("../MANIFEST-000001\n") })
    {
        makeDatabase(profile + Storage, Half);
        write(profile + Storage + u"/CURRENT"_s, current);
        staysAsItIs();
    }
    QVERIFY(QFile::remove(profile + Storage + u"/CURRENT"_s));
    staysAsItIs();
    QCOMPARE(endOfList(profile + Storage).log, QString());
}

/** LevelDB opens such a database on a full disk, but not one with a new log, and then Chromium deletes localStorage. IndexedDB it does not. */
void EngineStorage::needsRoomForANewLog()
{
    constexpr qint64 Spare = 4 * 1024 * 1024;
    const QTemporaryDir folder;
    const QString profile = folder.path();
    makeDatabase(profile + Storage, GoneOn);
    makeDatabase(profile + Site, GoneOn);
    expectNote("there is too little room on the disk for a new log");
    expectNote("begins a new log");
    QCOMPARE(beginNewLogs(profile, u"app-chat"_s, [](const QString&) { return qint64(0); }), 1);
    QVERIFY(QFile::exists(profile + Site + u"/000004.log"_s));
    const QMap<QString, QByteArray> before = filesIn(profile);
    int asked = 0;
    for (const qint64 room : { qint64(0), qint64(100'000), Spare + 2 * GoneOn.size() - 1 })
    {
        const auto freeBytes = [&](const QString& database) { asked += database == profile + Storage ? 1 : 100; return room; };
        expectNote("there is too little room on the disk for a new log");
        QCOMPARE(beginNewLogs(profile, u"app-chat"_s, freeBytes), 0);
        QCOMPARE(filesIn(profile), before);
    }
    QCOMPARE(asked, 3);
    // As soon as there is room again, or if nobody can say.
    for (const qint64 room : { Spare + 2 * GoneOn.size(), qint64(-1) })
    {
        expectNote("begins a new log");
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
    write(storage + u"/000012.log"_s, GoneOn);
    write(storage + u"/000009.ldb"_s, "table");
    write(storage + u"/000013.ldb"_s, "table");
    write(storage + u"/000015.dbtmp"_s, "rest");
    write(storage + u"/MANIFEST-000014"_s, Whole);
    write(storage + u"/notes-000099.log.txt"_s, "somebody's own");
    expectNote("begins a new log");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    QVERIFY(QFile::exists(storage + u"/000016.log"_s));
    // More than six digits, and in the order of the numbers, not of the names.
    write(storage + u"/999999.log"_s, Whole);
    write(storage + u"/1000000.log"_s, GoneOn);
    expectNote("begins a new log");
    QCOMPARE(beginNewLogs(folder.path(), u"app-chat"_s), 1);
    QVERIFY(QFile::exists(storage + u"/1000001.log"_s));
}

QTEST_GUILESS_MAIN(EngineStorage)
#include "tst_engine_storage.moc"
