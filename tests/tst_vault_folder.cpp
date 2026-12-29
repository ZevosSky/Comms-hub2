/**
 * @file tst_vault_folder.cpp
 * @brief The encrypted folder on Linux, without a browser: what is written comes back, whatever is asked for, and only for us.
 *
 * The tests that need a mount are skipped where the system does not allow one.
 */
#include "Helper.h"
#include "vault/VaultMount.h"
#include "vault/helper/FolderServer.h"
#include "vault/helper/StoredFile.h"

#include <QDirIterator>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>

#include <fcntl.h>
#include <linux/fuse.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace hub;
using namespace Qt::StringLiterals;

/** What a disk says that is nearly full. 0: ask the real one. */
static std::atomic<quint64> freeBytes { 0 };

extern "C" int fstatvfs(int file, struct statvfs* now) noexcept
{
    struct statfs real {};
    if (::fstatfs(file, &real) != 0) { return -1; }
    *now = {};
    now->f_bsize = now->f_frsize = 4096;
    now->f_bavail = (freeBytes > 0 ? freeBytes.load() : quint64(real.f_bavail) * quint64(real.f_bsize)) / 4096;
    return 0;
}

namespace
{

/** The test's own program once more, as somebody else who wants to read a file. Exit code 0: it could. */
constexpr auto ReadSwitch = "--read"_L1;
/** And as a Comms Hub on the data folder that is named next. It says "ready", writes on and on and never ends by itself. */
constexpr auto WriteSwitch = "--write"_L1;

MasterKeys someKeys(std::uint32_t id = 1, std::uint8_t with = 7)
{
    MasterKeys keys(1);
    keys[0].id = id;
    std::memset(keys[0].key.data(), with, SecretKey::Bytes);
    return keys;
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("cannot be opened: ") + file.errorString().toUtf8();
}

[[maybe_unused]] bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

/** Every file and folder below, with contents. */
QMap<QString, QByteArray> everything(const QString& folder)
{
    QMap<QString, QByteArray> all;
    QDirIterator it(folder, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QFileInfo info = it.nextFileInfo();
        all.insert(QDir(folder).relativeFilePath(info.filePath()), info.isDir() ? QByteArray("folder") : read(info.filePath()));
    }
    return all;
}

int othersMayRead(const QString& path)
{
    QProcess other;
    startSelf(other, { ReadSwitch, path });
    return other.waitForFinished(30000) && other.exitStatus() == QProcess::NormalExit ? other.exitCode() : -1;
}

/** Leaves the numbers of the system alone: a file size it may reach, for this process, and back. */
class SizeLimit
{
public:
    explicit SizeLimit(rlim_t bytes) : m_before(std::signal(SIGXFSZ, SIG_IGN))
    {
        ::getrlimit(RLIMIT_FSIZE, &m_limit);
        const rlimit now { bytes, m_limit.rlim_max };
        ::setrlimit(RLIMIT_FSIZE, &now);
    }
    ~SizeLimit()
    {
        ::setrlimit(RLIMIT_FSIZE, &m_limit);
        std::signal(SIGXFSZ, m_before);
    }

private:
    void (*m_before)(int);
    rlimit m_limit {};
};

/** Speaks to a FolderServer as the kernel does. */
class PlayedKernel
{
public:
    explicit PlayedKernel(const QString& folder)
    {
        int ends[2] { -1, -1 };
        if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) != 0) { return; }
        m_end = ends[0];
        m_server = std::make_unique<FolderServer>(::open(QFile::encodeName(folder).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC), ends[1], someKeys(), ::getpid());
        fuse_init_in hello {};
        hello.major = FUSE_KERNEL_VERSION;
        hello.minor = 31;
        hello.flags = ~0u;
        m_isUp = send(message(FUSE_INIT, 0, bytesOf(hello))) && m_server->greet() && errorOf(answer()) == 0;
        if (m_isUp) { m_serving = std::jthread([this] { m_server->serve(); }); }
    }
    ~PlayedKernel()
    {
        ::shutdown(m_end, SHUT_RDWR);
        ::close(m_end);
    }
    PlayedKernel(const PlayedKernel&) = delete;
    PlayedKernel& operator=(const PlayedKernel&) = delete;

    bool isUp() const { return m_isUp; }
    QByteArray message(quint32 what, quint64 node, const QByteArray& body)
    {
        fuse_in_header head {};
        head.len = quint32(sizeof head) + quint32(body.size());
        head.opcode = what;
        head.unique = ++m_unique;
        head.nodeid = node;
        head.uid = ::getuid();
        head.pid = quint32(::getpid());
        return QByteArray(reinterpret_cast<const char*>(&head), sizeof head) + body;
    }
    bool send(const QByteArray& bytes) const { return ::send(m_end, bytes.constData(), size_t(bytes.size()), 0) == bytes.size(); }
    /** To the last one, others are thrown away. */
    QByteArray answer()
    {
        for (;;)
        {
            pollfd waiting { m_end, POLLIN, 0 };
            if (::poll(&waiting, 1, 20000) != 1) { return {}; }
            const ssize_t got = ::recv(m_end, m_buffer.data(), size_t(m_buffer.size()), 0);
            fuse_out_header head {};
            if (got < ssize_t(sizeof head)) { return {}; }
            std::memcpy(&head, m_buffer.constData(), sizeof head);
            if (head.len != got) { return {}; }
            if (head.unique == m_unique) { return m_buffer.first(got); }
        }
    }
    static QByteArray bytesOf(const auto& body) { return QByteArray(reinterpret_cast<const char*>(&body), sizeof body); }
    static int errorOf(const QByteArray& bytes) { return bytes.size() < 16 ? 1 : reinterpret_cast<const fuse_out_header*>(bytes.constData())->error; }

private:
    int m_end = -1;
    std::unique_ptr<FolderServer> m_server;
    std::jthread m_serving;
    quint64 m_unique = 0;
    bool m_isUp = false;
    QByteArray m_buffer { 200000, Qt::Uninitialized };
};

} // namespace

class tst_vault_folder : public QObject
{
    Q_OBJECT

private slots:
    void init();

    // One file, without a mount.
    void everyLength();
    void canBeCutOffAnywhere();
    void randomWork();
    void growsOverWhatWasThere();
    void isEmptyWhenTheFirstBlockIsLost();
    void keepsItsHandsOffWhatItCannotRead();
    void saysWhenThereIsNoRoom();
    void storesNothingBehindAGap();

    // The messages of the kernel, played by the test.
    void looksAtEveryMessage();
    void writesPastTheCacheWithLittleRoom();
    void keepsNothingOfWhatWasRefused();

    // The mount.
    void isAFolderLikeAnyOther();
    void keepsTimes();
    void letsNobodyElseIn();
    void letsUsInWithClosedMemory();
    void keepsAWriteWithoutTheHelper();
    void hasEverythingAMomentLater();
    void deletesNothingBeforeItHasWhatWasWritten_data();
    void deletesNothingBeforeItHasWhatWasWritten();
    void waitsNotForEverToDelete();
    void leavesNoGapWhenThereWasNoRoom();
    void goesOnWithWhatIsOpen();
    void takesTheRestOfWhatIsNeverClosed();
    void showsALostFileAsEmpty();
    void takesNoNoticeOfSignals();
    void waitsForTheOneBefore();
    void goesAroundWhatStaysMounted();
    void clearsAwayWhatIsDeadElsewhere();
    void isNotOverWhenAnAnswerIsLate();
    void comesBackAfterAKill_data();
    void comesBackAfterAKill();
    void endsWhenItsMountIsTakenAway();

private:
    QString vault(int number = 0) const { return m_folder->filePath(u"vault"_s + QString::number(number)); }
    QString stored(const QString& name) const { return vault() + u"/profiles/"_s + name; }
    std::unique_ptr<StoredFile> openStored(const QString& path, const MasterKeys& keys, int* error = nullptr);
    /** False: skipped or failed. */
    bool mount(VaultMount& mount, const MasterKeys& keys = someKeys());

    std::unique_ptr<QTemporaryDir> m_folder;
    StoredFile::Space m_space;
};

void tst_vault_folder::init()
{
    m_folder = std::make_unique<QTemporaryDir>();
    QVERIFY(m_folder->isValid());
}

std::unique_ptr<StoredFile> tst_vault_folder::openStored(const QString& path, const MasterKeys& keys, int* error)
{
    if (!QFileInfo::exists(path)) { write(path, {}); }
    std::unique_ptr<StoredFile> file;
    const int result = StoredFile::open(AT_FDCWD, QFile::encodeName(path).constData(), keys, file);
    if (error) { *error = result; }
    return file;
}

bool tst_vault_folder::mount(VaultMount& mount, const MasterKeys& keys)
{
    const VaultMount::Result result = mount.start(vault(), keys);
    using Problem = VaultMount::Problem;
    const bool isMissing = result.problem == Problem::NoFuse || result.problem == Problem::NoFusermount;
    [&] { if (isMissing) { QSKIP("This system has no fuse3."); } }();
    if (result.problem != Problem::None) { qWarning("no mount: %d, %s", int(result.problem), qUtf8Printable(result.detail)); }
    return result.problem == Problem::None;
}

// ------------------------------------------------------------------------------------------------------------ one file

/** T3: the length of the encrypted file tells that of the contents, for every remainder, and nothing of it is lost. */
void tst_vault_folder::everyLength()
{
    const MasterKeys keys = someKeys();
    QList<int> lengths;
    for (int i = 0; i <= 40; ++i) { lengths << i; }
    for (int i = 4080; i <= 4112; ++i) { lengths << i; }
    for (const bool byWriting : { true, false })
    {
        for (const int length : std::as_const(lengths))
        {
            const QString path = m_folder->filePath(u"%1-%2"_s.arg(byWriting).arg(length));
            QByteArray bytes(length, 'x');
            {
                const auto file = openStored(path, keys);
                QVERIFY(file);
                // Once in one piece, and once longer first and then cut.
                if (!byWriting) { bytes += "and more, so that there is something to be cut off"; }
                QCOMPARE(file->write(0, reinterpret_cast<const uint8_t*>(bytes.constData()), size_t(bytes.size()), m_space), 0);
                bytes.truncate(length);
                if (!byWriting) { QCOMPARE(file->setLength(uint64_t(length)), 0); }
            }
            const qint64 onDisk = QFileInfo(path).size();
            QCOMPARE(onDisk, length == 0 ? 0 : qint64(FileCipher::storedLength(uint64_t(length))));
            QCOMPARE(qint64(FileCipher::plainLength(uint64_t(onDisk))), length);
            const auto file = openStored(path, keys);
            QVERIFY(file);
            const uint8_t* found = nullptr;
            const ssize_t got = file->read(0, StoredFile::MostBytes, m_space, found);
            QCOMPARE(got, length);
            QCOMPARE(QByteArray(reinterpret_cast<const char*>(found), got), bytes);
            if (length >= 8) { QVERIFY(!read(path).contains("xxxxxxxx")); }
        }
    }
}

/** T3: a kill in the middle of a write can leave any length behind. The file opens, shows no more than its last block can hold, and can be
 *  used again. */
void tst_vault_folder::canBeCutOffAnywhere()
{
    const MasterKeys keys = someKeys();
    const QString path = m_folder->filePath(u"f"_s);
    const QByteArray bytes(40, 'x');
    for (qint64 left = 1; left <= qint64(FileCipher::storedLength(40)); ++left)
    {
        QFile::remove(path);
        QCOMPARE(openStored(path, keys)->write(0, reinterpret_cast<const uint8_t*>(bytes.constData()), 40, m_space), 0);
        QVERIFY(QFile::resize(path, left));
        const auto file = openStored(path, keys);
        QVERIFY(file);
        const uint8_t* found = nullptr;
        const ssize_t got = file->read(0, StoredFile::MostBytes, m_space, found);
        QVERIFY(got >= 0 && got <= std::max<qint64>(left - qint64(FileHeader::Bytes), 0));
        QVERIFY(std::all_of(found, found + std::min<ssize_t>(got, 32), [](uint8_t byte) { return byte == 'x'; }));
        QCOMPARE(file->write(0, reinterpret_cast<const uint8_t*>("new"), 3, m_space), 0);
        QCOMPARE(file->read(0, StoredFile::MostBytes, m_space, found), std::max<ssize_t>(got, 3));
        QCOMPARE(QByteArray(reinterpret_cast<const char*>(found), 3), "new");
    }
}

/** T3: the same work on a list of bytes in memory. */
void tst_vault_folder::randomWork()
{
    const MasterKeys keys = someKeys();
    QRandomGenerator random(20261228);
    for (int round = 0; round < 60; ++round)
    {
        const QString path = m_folder->filePath(QString::number(round));
        QByteArray truth;
        auto file = openStored(path, keys);
        const int range = round % 3 == 0 ? 200 : round % 3 == 1 ? 9000 : 400000;
        for (int step = 0; step < 150; ++step)
        {
            const int at = random.bounded(range);
            switch (random.bounded(6))
            {
            case 0: case 1: case 2:
            {
                QByteArray bytes(random.bounded(1, std::min(range, int(StoredFile::MostBytes)) + 1), Qt::Uninitialized);
                for (char& byte : bytes) { byte = char(random.bounded(256)); }
                QCOMPARE(file->write(uint64_t(at), reinterpret_cast<const uint8_t*>(bytes.constData()), size_t(bytes.size()), m_space), 0);
                if (truth.size() < at + bytes.size()) { truth.append(at + bytes.size() - truth.size(), '\0'); }
                truth.replace(at, bytes.size(), bytes);
                break;
            }
            case 3:
                QCOMPARE(file->setLength(uint64_t(at)), 0);
                if (truth.size() > at) { truth.truncate(at); }
                else { truth.append(at - truth.size(), '\0'); }
                break;
            case 4:
                file.reset();
                file = openStored(path, keys);
                QVERIFY(file);
                break;
            default:
            {
                const uint8_t* found = nullptr;
                const int wanted = random.bounded(1, int(StoredFile::MostBytes) + 1);
                const ssize_t got = file->read(uint64_t(at), size_t(wanted), m_space, found);
                QCOMPARE(got, std::clamp<qsizetype>(truth.size() - at, 0, wanted));
                QVERIFY(std::equal(found, found + got, reinterpret_cast<const uint8_t*>(truth.constData()) + at) || got == 0);
            }
            }
            struct stat now {};
            QCOMPARE(::fstat(file->number(), &now), 0);
            QCOMPARE(qint64(FileCipher::plainLength(uint64_t(now.st_size))), truth.size());
        }
    }
}

/** What a longer file has left behind its end does not come up again. */
void tst_vault_folder::growsOverWhatWasThere()
{
    const MasterKeys keys = someKeys();
    const auto file = openStored(m_folder->filePath(u"f"_s), keys);
    const QByteArray old(100, 'o');
    QCOMPARE(file->write(0, reinterpret_cast<const uint8_t*>(old.constData()), 100, m_space), 0);
    for (const int cut : { 53, 49, 48, 37 })
    {
        QCOMPARE(file->setLength(uint64_t(cut)), 0);
        const uint8_t byte = 'n';
        QCOMPARE(file->write(90, &byte, 1, m_space), 0);
        const uint8_t* found = nullptr;
        QCOMPARE(file->read(0, 200, m_space, found), 91);
        QCOMPARE(QByteArray(reinterpret_cast<const char*>(found), 91), QByteArray(cut, 'o') + QByteArray(90 - cut, '\0') + 'n');
        QCOMPARE(file->setLength(uint64_t(cut)), 0);
        QCOMPARE(file->setLength(100), 0);
        QCOMPARE(file->read(0, 200, m_space, found), 100);
        QCOMPARE(QByteArray(reinterpret_cast<const char*>(found), 100), QByteArray(cut, 'o') + QByteArray(100 - cut, '\0'));
    }
}

/** T4 in small: after a power cut a file can have its length and nothing else. It opens, and can be used again. */
void tst_vault_folder::isEmptyWhenTheFirstBlockIsLost()
{
    const MasterKeys keys = someKeys();
    const QString path = m_folder->filePath(u"f"_s);
    const QByteArray bytes(10000, 'x');
    QCOMPARE(openStored(path, keys)->write(0, reinterpret_cast<const uint8_t*>(bytes.constData()), 10000, m_space), 0);
    QFile raw(path);
    QVERIFY(raw.open(QIODevice::ReadWrite) && raw.write(QByteArray(FileHeader::Bytes, '\0')) == qint64(FileHeader::Bytes) && raw.flush());
    raw.close();

    auto file = openStored(path, keys);
    QVERIFY(file);
    const uint8_t* found = nullptr;
    QCOMPARE(file->length(), 0);
    QCOMPARE(file->read(0, StoredFile::MostBytes, m_space, found), 0);
    QCOMPARE(file->write(20, reinterpret_cast<const uint8_t*>("new"), 3, m_space), 0);
    file = openStored(path, keys);
    QCOMPARE(file->read(0, StoredFile::MostBytes, m_space, found), 23);
    QCOMPARE(QByteArray(reinterpret_cast<const char*>(found), 23), QByteArray(20, '\0') + "new");
}

/** A key that is missing, and a version that comes after this one: an error, and not a byte of it changes. */
void tst_vault_folder::keepsItsHandsOffWhatItCannotRead()
{
    const QString path = m_folder->filePath(u"f"_s);
    QCOMPARE(openStored(path, someKeys(2))->write(0, reinterpret_cast<const uint8_t*>("text"), 4, m_space), 0);
    const QByteArray before = read(path);
    int error = 0;
    QVERIFY(!openStored(path, someKeys(3), &error));
    QCOMPARE(error, -EACCES);
    QCOMPARE(read(path), before);

    QByteArray newer = before;
    newer[6] = 2;
    QVERIFY(write(path, newer));
    QVERIFY(!openStored(path, someKeys(2), &error));
    QCOMPARE(error, -EACCES);
    QCOMPARE(read(path), newer);
}

void tst_vault_folder::saysWhenThereIsNoRoom()
{
    const MasterKeys keys = someKeys();
    const QByteArray bytes(8192, 'x');
    const auto* const data = reinterpret_cast<const uint8_t*>(bytes.constData());
    const auto file = openStored(m_folder->filePath(u"f"_s), keys);
    const auto fresh = openStored(m_folder->filePath(u"g"_s), keys);
    QCOMPARE(file->write(0, data, 4096, m_space), 0);
    {
        const SizeLimit limit(4096 + 4096 + 100);
        QVERIFY(file->write(4096, data, 4096, m_space) < 0);
        QCOMPARE(file->write(0, data, 100, m_space), 0);    // There is room for that.
        const SizeLimit less(2000);
        QVERIFY(fresh->write(0, data, 10, m_space) < 0);    // Not even for the header.
    }
    const uint8_t* found = nullptr;
    QVERIFY(file->read(0, 4096, m_space, found) == 4096 && std::equal(found, found + 4096, data));
    // Once there is room again, both go on.
    QCOMPARE(file->write(4096, data, 4096, m_space), 0);
    QVERIFY(file->read(0, 9000, m_space, found) == 8192 && std::equal(found, found + 8192, data));
    QCOMPARE(fresh->write(0, data, 10, m_space), 0);
    QCOMPARE(fresh->read(0, 9000, m_space, found), 10);
}

/** What was missing once may be brought again, but nothing goes behind it before. */
void tst_vault_folder::storesNothingBehindAGap()
{
    const MasterKeys keys = someKeys();
    const QByteArray bytes(8192, 'x');
    const auto* const data = reinterpret_cast<const uint8_t*>(bytes.constData());
    const auto file = openStored(m_folder->filePath(u"f"_s), keys);
    QCOMPARE(file->write(0, data, 100, m_space), 0);
    QCOMPARE(file->write(20000, data, 100, m_space), 0);    // A hole that a program makes is none of ours.
    QVERIFY(!file->isShort());
    QCOMPARE(file->setLength(4096), 0);
    const auto failToWrite = [&] { const SizeLimit limit(4096 + 4096 + 2048); return file->write(4096, data, 8192, m_space) < 0; };
    QVERIFY(failToWrite());
    QVERIFY(file->isShort());
    const qint64 length = file->length();
    QVERIFY(length >= 4096 && length <= 4096 + 2048);

    QVERIFY(file->write(12288, data, 4096, m_space) < 0);
    QVERIFY(file->setLength(16384) < 0);
    QCOMPARE(file->write(0, data, 200, m_space), 0);        // Further to the front it goes on.
    QCOMPARE(file->length(), length);
    QVERIFY(file->isShort());
    for (const int at : { 4096, 12288 }) { QCOMPARE(file->write(uint64_t(at), data, 8192, m_space), 0); }
    QCOMPARE(file->length(), 20480);
    QVERIFY(!file->isShort());

    QCOMPARE(file->setLength(4096), 0);
    QVERIFY(failToWrite());
    QCOMPARE(file->setLength(4000), 0);                     // Whoever cuts it off there knows how long it is.
    QVERIFY(!file->isShort());
    QCOMPARE(file->write(12288, data, 4096, m_space), 0);
}

// ------------------------------------------------------------------------------------------------------------ messages

/** The kernel would not send most of these. What comes from there is looked at all the same. */
void tst_vault_folder::looksAtEveryMessage()
{
    const QString folder = m_folder->filePath(u"f"_s);
    QVERIFY(QDir().mkpath(folder));
    PlayedKernel kernel(folder);
    QVERIFY(kernel.isUp());
    const auto bytesOf = [](const auto& body) { return PlayedKernel::bytesOf(body); };
    const auto message = [&](quint32 what, quint64 node, const QByteArray& body) { return kernel.message(what, node, body); };
    const auto send = [&](const QByteArray& bytes) { return kernel.send(bytes); };
    const auto answer = [&] { return kernel.answer(); };
    const auto errorOf = [](const QByteArray& bytes) { return PlayedKernel::errorOf(bytes); };

    // Something that is there, so that the wrong ones have something to be wrong about.
    fuse_create_in create {};
    create.flags = O_RDWR;
    QVERIFY(send(message(FUSE_CREATE, FUSE_ROOT_ID, bytesOf(create) + QByteArray("file\0", 5))));
    QCOMPARE(errorOf(answer()), 0);
    fuse_write_in write {};
    write.size = 5;
    QVERIFY(send(message(FUSE_WRITE, 2, bytesOf(write) + "hello")));
    QCOMPARE(errorOf(answer()), 0);
    // More than has come along, names that lead out of the folder, and none at all.
    write.size = 5000;
    QVERIFY(send(message(FUSE_WRITE, 2, bytesOf(write) + "hello")));
    QVERIFY(errorOf(answer()) < 0);
    for (const QByteArray& name : { QByteArray("..\0", 3), QByteArray(".\0", 2), QByteArray("../x\0", 5), QByteArray("/etc\0", 5), QByteArray("\0", 1), QByteArray("open"),
                                    QByteArray(), QByteArray(300, 'n') + '\0' })
    {
        QVERIFY(send(message(FUSE_LOOKUP, FUSE_ROOT_ID, name)));
        QVERIFY(errorOf(answer()) < 0);
        QVERIFY(send(message(FUSE_UNLINK, FUSE_ROOT_ID, name)));
        QVERIFY(errorOf(answer()) < 0);
        QVERIFY(send(message(FUSE_CREATE, FUSE_ROOT_ID, bytesOf(create) + name)));
        QVERIFY(errorOf(answer()) < 0);
        QVERIFY(send(message(FUSE_RENAME2, FUSE_ROOT_ID, bytesOf(fuse_rename2_in { FUSE_ROOT_ID, 0, 0 }) + QByteArray("file\0", 5) + name)));
        QVERIFY(errorOf(answer()) < 0);
    }
    // Whoever is not one of our threads.
    QByteArray foreign = message(FUSE_OPEN, 2, bytesOf(fuse_open_in {}));
    reinterpret_cast<fuse_in_header*>(foreign.data())->pid = quint32(::getppid());
    QVERIFY(send(foreign));
    QCOMPARE(errorOf(answer()), -EACCES);

    QRandomGenerator random(20261228);
    for (int i = 0; i < 40000; ++i)
    {
        QByteArray body(random.bounded(i % 50 == 0 ? 5000 : 90), Qt::Uninitialized);
        for (char& byte : body) { byte = char(random.bounded(3) == 0 ? random.bounded(256) : random.bounded(5) == 0 ? 'a' + random.bounded(3) : 0); }
        const quint32 what = random.bounded(60u);
        // Mostly numbers that exist.
        const quint64 node = random.bounded(20) == 0 ? random.generate64() : quint64(random.bounded(8));
        if (what == FUSE_DESTROY) { continue; }
        QByteArray wrong = message(what, node, body);
        if (random.bounded(100) == 0) { wrong.truncate(random.bounded(wrong.size()) + 1); }
        QVERIFY(send(wrong));
        QVERIFY(send(message(FUSE_STATFS, FUSE_ROOT_ID, {})));
        QCOMPARE(errorOf(answer()), 0);
    }
    // Qt can't delete every name that has come into being here.
    QVERIFY(std::filesystem::remove_all(folder.toStdString()) > 1 && QDir().mkpath(folder));
    // And nothing outside.
    QCOMPARE(QDir(m_folder->path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot), QStringList { u"f"_s });
}

/** What the kernel has accepted may find no room later, and the browser does not look at the error as it closes a file: it put an empty file in the
 *  place of the old one. Past the cache it hears of that in time. One way for all who have the file open. */
void tst_vault_folder::writesPastTheCacheWithLittleRoom()
{
    const auto restore = qScopeGuard([] { freeBytes = 0; });
    const QString folder = m_folder->filePath(u"f"_s);
    QVERIFY(QDir().mkpath(folder));
    PlayedKernel kernel(folder);
    QVERIFY(kernel.isUp());
    // How the kernel is told to treat it, or an error.
    const auto make = [&](const char* name) -> int
    {
        fuse_create_in create {};
        create.flags = O_RDWR;
        if (!kernel.send(kernel.message(FUSE_CREATE, FUSE_ROOT_ID, PlayedKernel::bytesOf(create) + QByteArray(name) + '\0'))) { return -1; }
        const QByteArray said = kernel.answer();
        fuse_open_out opened {};
        if (PlayedKernel::errorOf(said) != 0 || said.size() < qsizetype(sizeof opened)) { return -1; }
        std::memcpy(&opened, said.constData() + said.size() - sizeof opened, sizeof opened);
        return int(opened.open_flags);
    };
    const auto open = [&](quint64 node, int how) -> int
    {
        fuse_open_in given {};
        given.flags = quint32(how);
        if (!kernel.send(kernel.message(FUSE_OPEN, node, PlayedKernel::bytesOf(given)))) { return -1; }
        const QByteArray said = kernel.answer();
        fuse_open_out opened {};
        if (PlayedKernel::errorOf(said) != 0 || said.size() < qsizetype(sizeof opened)) { return -1; }
        std::memcpy(&opened, said.constData() + said.size() - sizeof opened, sizeof opened);
        return int(opened.open_flags);
    };
    const auto close = [&](quint64 node) { return kernel.send(kernel.message(FUSE_RELEASE, node, PlayedKernel::bytesOf(fuse_release_in {}))) && PlayedKernel::errorOf(kernel.answer()) == 0; };
    constexpr quint64 Megabyte = 1024 * 1024;

    freeBytes = 1000 * Megabyte;
    QCOMPARE(make("first"), int(FOPEN_KEEP_CACHE));         // The second node, after the top.
    freeBytes = Megabyte;
    QCOMPARE(open(2, O_WRONLY), int(FOPEN_KEEP_CACHE));     // As the one who has it open.
    QVERIFY(close(2) && close(2));
    QCOMPARE(open(2, O_RDONLY), int(FOPEN_KEEP_CACHE));     // Whoever only reads loses nothing.
    QVERIFY(close(2));
    QCOMPARE(open(2, O_WRONLY), int(FOPEN_DIRECT_IO));
    QCOMPARE(make("second"), int(FOPEN_DIRECT_IO));
    freeBytes = 1000 * Megabyte;
    QCOMPARE(open(2, O_RDWR), int(FOPEN_DIRECT_IO));
    QVERIFY(close(2) && close(2));
    QCOMPARE(open(2, O_RDWR), 0);                           // What the kernel may still remember of it is older than what was written.
    QVERIFY(close(2));
    QCOMPARE(open(2, O_RDWR), int(FOPEN_KEEP_CACHE));
}

/** Past the cache a program hears that there was no room, and goes on where the file ended before. A log of a database that has half of what was
 *  refused in it, behind something shorter, counts as damaged. */
void tst_vault_folder::keepsNothingOfWhatWasRefused()
{
    const auto restore = qScopeGuard([] { freeBytes = 0; });
    freeBytes = 1;
    const QString folder = m_folder->filePath(u"f"_s);
    QVERIFY(QDir().mkpath(folder));
    PlayedKernel kernel(folder);
    QVERIFY(kernel.isUp());
    fuse_create_in create {};
    create.flags = O_RDWR;
    QVERIFY(kernel.send(kernel.message(FUSE_CREATE, FUSE_ROOT_ID, PlayedKernel::bytesOf(create) + QByteArray("log") + '\0')));
    QCOMPARE(PlayedKernel::errorOf(kernel.answer()), 0);    // The second node, after the top.
    const auto write = [&](quint64 at, const QByteArray& bytes)
    {
        fuse_write_in given {};
        given.offset = at;
        given.size = quint32(bytes.size());
        return kernel.send(kernel.message(FUSE_WRITE, 2, PlayedKernel::bytesOf(given) + bytes)) && PlayedKernel::errorOf(kernel.answer()) == 0;
    };
    const auto stored = [&] { return QFileInfo(folder + u"/log"_s).size(); };
    const QByteArray first(100, 'a');
    QVERIFY(write(0, first));
    {
        const SizeLimit limit(rlim_t(FileCipher::storedLength(4096)));
        QVERIFY(!write(100, QByteArray(8192, 'b')));
        QCOMPARE(stored(), qint64(FileCipher::storedLength(100)));
        QVERIFY(write(100, QByteArray(100, 'c')));
    }
    QCOMPARE(stored(), qint64(FileCipher::storedLength(200)));
    QVERIFY(write(20000, first));                           // A hole that a program makes is none of ours, also after that.
    const MasterKeys keys = someKeys();
    const auto file = openStored(folder + u"/log"_s, keys);
    const uint8_t* found = nullptr;
    QCOMPARE(file->read(0, 300, m_space, found), 300);
    QCOMPARE(QByteArray(reinterpret_cast<const char*>(found), 300), first + QByteArray(100, 'c') + QByteArray(100, '\0'));
}

// ----------------------------------------------------------------------------------------------------------- the mount

/** T3: files, folders, holes, renames and deleted files that are still open, side by side with a folder of the system. */
void tst_vault_folder::isAFolderLikeAnyOther()
{
    const QString plain = m_folder->filePath(u"plain"_s);
    QVERIFY(QDir().mkpath(plain));
    // Another number makes another test: COMMSHUB_TEST_SEED=1 COMMSHUB_TEST_ROUNDS=500 before a release.
    QRandomGenerator random(quint32(qEnvironmentVariableIntegerValue("COMMSHUB_TEST_SEED").value_or(20261228)));
    const qint64 rounds = qEnvironmentVariableIntegerValue("COMMSHUB_TEST_ROUNDS").value_or(6);
    for (qint64 round = 0; round < rounds; ++round)
    {
        VaultMount shown;
        if (!mount(shown)) { return; }
        const QStringList roots { plain, shown.path() };
        struct Open { int numbers[2]; };
        QList<Open> open;
        // Does the same in both, and the outcome has to be the same.
        const auto same = [&](const auto& work) -> bool
        {
            qint64 results[2];
            for (int i = 0; i < 2; ++i)
            {
                errno = 0;
                const qint64 done = work(roots[i], i);
                results[i] = done < 0 ? -errno : done;
            }
            if (results[0] != results[1]) { qWarning("%lld and %lld", results[0], results[1]); }
            return results[0] == results[1];
        };
        const auto name = [&] { return (random.bounded(3) ? QString() : u"d%1/"_s.arg(random.bounded(3))) + u"f%1"_s.arg(random.bounded(6)); };
        const auto in = [](const QString& root, const QString& what) { return QFile::encodeName(root + u'/' + what); };
        for (int step = 0; step < 700; ++step)
        {
            const QString one = name();
            const QString two = name();
            const int at = random.bounded(random.bounded(2) ? 300 : 300000);
            QByteArray bytes(random.bounded(1, random.bounded(2) ? 100 : 200000), char(random.bounded(1, 256)));
            const int which = open.isEmpty() ? 0 : random.bounded(int(open.size()));
            const int what = random.bounded(14);
            if (what <= 2 && open.size() < 12)
            {
                const int flags = O_RDWR | O_CLOEXEC | (random.bounded(3) ? O_CREAT : 0) | (random.bounded(4) ? 0 : O_TRUNC) | (random.bounded(6) ? 0 : O_EXCL);
                Open opened {};
                QVERIFY(same([&](const QString& root, int i) { opened.numbers[i] = ::open(in(root, one).constData(), flags, 0600); return opened.numbers[i] < 0 ? -1 : 0; }));
                if (opened.numbers[0] >= 0) { open.append(opened); }
            }
            else if (what <= 6 && !open.isEmpty())
            {
                QVERIFY(same([&](const QString&, int i) { return ::pwrite(open[which].numbers[i], bytes.constData(), size_t(bytes.size()), at); }));
            }
            else if (what == 7 && !open.isEmpty())
            {
                QVERIFY(same([&](const QString&, int i) { return ::ftruncate(open[which].numbers[i], at); }));
            }
            else if (what == 8 && !open.isEmpty())
            {
                QByteArray got[2];
                QVERIFY(same([&](const QString&, int i) { got[i].fill('?', 5000); return ::pread(open[which].numbers[i], got[i].data(), 5000, at); }));
                QVERIFY(got[0] == got[1]);
                QVERIFY(same([&](const QString&, int i) { return ::fdatasync(open[which].numbers[i]); }));
            }
            else if (what == 9 && !open.isEmpty())
            {
                QVERIFY(same([&](const QString&, int i) { return ::close(open[which].numbers[i]); }));
                open.removeAt(which);
            }
            else if (what == 10) { QVERIFY(same([&](const QString& root, int) { return ::rename(in(root, one).constData(), in(root, two).constData()); })); }
            else if (what == 11) { QVERIFY(same([&](const QString& root, int) { return ::unlink(in(root, one).constData()); })); }
            else if (what == 12)
            {
                const QString folder = u"d%1"_s.arg(random.bounded(3));
                const bool make = random.bounded(3);
                QVERIFY(same([&](const QString& root, int) { return make ? ::mkdir(in(root, folder).constData(), 0755) : ::rmdir(in(root, folder).constData()); }));
            }
            else if (what == 13 && !open.isEmpty())
            {
                // The way LevelDB and SQLite read, and SQLite's helper file writes.
                QVERIFY(same([&](const QString&, int i) -> qint64
                {
                    struct stat now {};
                    if (::fstat(open[which].numbers[i], &now) != 0 || now.st_size == 0) { return -1; }
                    void* const memory = ::mmap(nullptr, size_t(now.st_size), PROT_READ | PROT_WRITE, MAP_SHARED, open[which].numbers[i], 0);
                    if (memory == MAP_FAILED) { return -1; }
                    const qint64 there = static_cast<const uchar*>(memory)[at % now.st_size];
                    static_cast<char*>(memory)[at % now.st_size] = 'M';
                    ::munmap(memory, size_t(now.st_size));
                    return there;
                }));
            }
        }
        QCOMPARE(everything(shown.path()), everything(plain));
        for (const Open& one : std::as_const(open)) { for (const int number : one.numbers) { ::close(number); } }
        shown.end();
        QVERIFY(shown.waitForEnd(10000));
        // Without the kernel's memory of it, from the disk.
        if (!mount(shown)) { return; }
        QCOMPARE(everything(shown.path()), everything(plain));
        // Names are not hidden, contents are.
        for (const auto& [path, bytes] : everything(vault() + u"/profiles"_s).asKeyValueRange())
        {
            QVERIFY(bytes == "folder" || bytes.isEmpty() || (bytes.startsWith("CHUBv1") && QFileInfo(stored(path)).permission(QFile::ReadOwner | QFile::WriteOwner)));
            QVERIFY(!(QFileInfo(stored(path)).permissions() & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther)));
        }
        shown.end();
        QVERIFY(shown.waitForEnd(10000));
    }
}

/** Pages can keep a file with the time of its last change, and the browser refuses it when that has moved. */
void tst_vault_folder::keepsTimes()
{
    VaultMount shown;
    if (!mount(shown)) { return; }
    const QString path = shown.path() + u"/f"_s;
    const int file = ::open(QFile::encodeName(path).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    QVERIFY(file >= 0);
    QCOMPARE(::write(file, "text", 4), 4);
    const timespec times[2] = { { 1234567890, 123456789 }, { 1111111111, 987654321 } };
    QCOMPARE(::futimens(file, times), 0);
    QCOMPARE(::close(file), 0);
    shown.end();
    QVERIFY(shown.waitForEnd(10000));
    if (!mount(shown)) { return; }
    struct stat now {};
    QCOMPARE(::stat(QFile::encodeName(path).constData(), &now), 0);
    QCOMPARE(qint64(now.st_mtim.tv_sec), 1111111111);
    QCOMPARE(qint64(now.st_mtim.tv_nsec), 987654321);
}

/** T5: neither another program of the same user nor one that we have started. */
void tst_vault_folder::letsNobodyElseIn()
{
    VaultMount shown;
    if (!mount(shown)) { return; }
    const QString folder = shown.path() + u"/gmail"_s;
    QVERIFY(QDir().mkpath(folder));
    QVERIFY(write(folder + u"/Cookies"_s, "secret"));
    const QString outside = m_folder->filePath(u"outside"_s);
    QVERIFY(write(outside, "anything"));
    QCOMPARE(othersMayRead(outside), 0);                    // The way of asking works.
    for (const QString& path : { shown.path(), folder, folder + u"/Cookies"_s, folder + u"/none"_s })
    {
        QCOMPARE(othersMayRead(path), 1);
        // By way of us it does not work either.
        QCOMPARE(othersMayRead(u"/proc/%1/root"_s.arg(::getpid()) + path), 1);
    }
    // What we have open and hand on works: our page processes get files like that.
    const int file = ::open(QFile::encodeName(folder + u"/Cookies"_s).constData(), O_RDWR);
    QVERIFY(file >= 0);
    const pid_t child = ::fork();
    if (child == 0)
    {
        char bytes[6];
        struct stat now {};
        const bool ok = ::fstat(file, &now) == 0 && now.st_size == 6 && ::pread(file, bytes, 6, 0) == 6 && std::memcmp(bytes, "secret", 6) == 0
                        && ::pwrite(file, "SECRET!", 7, 0) == 7 && ::ftruncate(file, 6) == 0 && ::fdatasync(file) == 0;
        ::_exit(ok ? 0 : 1);
    }
    int status = 0;
    QCOMPARE(::waitpid(child, &status, 0), child);
    QVERIFY(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    ::close(file);
    QCOMPARE(read(folder + u"/Cookies"_s), "SECRET");
    // From every one of our threads.
    QByteArray fromThread;
    std::thread([&] { fromThread = read(folder + u"/Cookies"_s); }).join();
    QCOMPARE(fromThread, "SECRET");
}

/** T5: the program closes its own memory later, and then nobody of the same user can look at its folder in /proc any more. */
void tst_vault_folder::letsUsInWithClosedMemory()
{
    QCOMPARE(::prctl(PR_SET_DUMPABLE, 0), 0);
    const auto open = qScopeGuard([] { ::prctl(PR_SET_DUMPABLE, 1); });
    VaultMount shown;
    if (!mount(shown)) { return; }
    QVERIFY(write(shown.path() + u"/f"_s, "text"));
    QCOMPARE(read(shown.path() + u"/f"_s), "text");
    QCOMPARE(othersMayRead(shown.path() + u"/f"_s), 1);
}

/**
 * T7: what a program writes is safe with the kernel at once, as with any other folder. If each piece had to wait for the helper, a kill
 * would leave half of it far more often, and Chromium throws a database away for that: 9 of 60 kills instead of 1 of 50.
 */
void tst_vault_folder::keepsAWriteWithoutTheHelper()
{
    VaultMount shown;
    if (!mount(shown)) { return; }
    const int file = ::open(QFile::encodeName(shown.path() + u"/f"_s).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    QVERIFY(file >= 0);
    QCOMPARE(::write(file, "one ", 4), 4);
    QCOMPARE(::kill(pid_t(shown.helper()), SIGSTOP), 0);
    std::atomic<ssize_t> written = 0;
    std::thread writer([&] { written = ::write(file, "two", 3); });
    const bool isKept = QTest::qWaitFor([&] { return written != 0; }, 2000);
    QCOMPARE(::kill(pid_t(shown.helper()), SIGCONT), 0);
    writer.join();
    ::close(file);
    QVERIFY(isKept);
    QCOMPARE(read(shown.path() + u"/f"_s), "one two");
}

/** T7: and in the vault a moment later, not when the kernel comes to it by itself, after 5 seconds or more. A renamed file is there at
 *  once, and Chromium lost what pages keep as files (OPFS) with every seventh kill of the helper: a name without contents. */
void tst_vault_folder::hasEverythingAMomentLater()
{
    constexpr int SoonMs = 3000;
    VaultMount shown;
    if (!mount(shown)) { return; }
    const auto sizeOf = [this](const char* name) { return QFileInfo(stored(QString::fromLatin1(name))).size(); };
    QVERIFY(QDir(shown.path()).mkpath(u"a/b"_s));
    const auto openIn = [&](const char* name) { return ::open(QFile::encodeName(shown.path() + u'/' + QString::fromLatin1(name)).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600); };
    const int top = openIn("f");
    const int deep = openIn("a/b/f");
    QVERIFY(top >= 0 && deep >= 0);
    qint64 expected = qint64(FileHeader::Bytes);
    // Again and again, also after a while of quiet, and in a folder that has been given another name.
    for (int round = 0; round < 3; ++round)
    {
        const QByteArray more(8192, char('a' + round));
        for (const int file : { top, deep }) { QCOMPARE(::write(file, more.constData(), std::size_t(more.size())), ssize_t(more.size())); }
        expected += more.size();
        QTRY_VERIFY_WITH_TIMEOUT(sizeOf("f") >= expected, SoonMs);
        QTRY_VERIFY_WITH_TIMEOUT(sizeOf(round < 2 ? "a/b/f" : "c/b/f") >= expected, SoonMs);
        QTest::qWait(200);
        if (round == 1) { QVERIFY(QDir(shown.path()).rename(u"a"_s, u"c"_s)); }
    }
    ::close(top);
    ::close(deep);
}

void tst_vault_folder::deletesNothingBeforeItHasWhatWasWritten_data()
{
    QTest::addColumn<bool>("isRename");
    QTest::newRow("deleted") << false;
    QTest::newRow("replaced") << true;
}

/** As with files that a page keeps: a database says which one counts, and the one before is deleted. Killed right behind that, the helper
 *  has either both or neither. */
void tst_vault_folder::deletesNothingBeforeItHasWhatWasWritten()
{
    QFETCH(const bool, isRename);
    for (int round = 0; round < 5; ++round)
    {
        VaultMount shown;
        if (!mount(shown)) { return; }
        const QString top = shown.path() + u'/';
        QVERIFY(write(top + u"old"_s, "text") && write(top + u"new"_s, "text"));
        const int database = ::open(QFile::encodeName(top + u"database"_s).constData(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        QVERIFY(database >= 0);
        QCOMPARE(::write(database, "old", 3), 3);
        QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(stored(u"database"_s)).size(), qint64(FileCipher::storedLength(3)), 3000);
        QTest::qWait(10 * round);
        QCOMPARE(::write(database, "new", 3), 3);
        if (isRename) { QCOMPARE(::rename(QFile::encodeName(top + u"new"_s).constData(), QFile::encodeName(top + u"old"_s).constData()), 0); }
        else { QVERIFY(QFile::remove(top + u"old"_s)); }
        QCOMPARE(::kill(pid_t(shown.helper()), SIGKILL), 0);
        ::close(database);
        QVERIFY(shown.waitForEnd(5000));

        VaultMount next;
        if (!mount(next)) { return; }
        QCOMPARE(read(next.path() + u"/database"_s), "oldnew");
        QVERIFY(QDir(vault()).removeRecursively());
    }
}

/** The one that brings what was written does not answer, because somebody has stopped it. */
void tst_vault_folder::waitsNotForEverToDelete()
{
    VaultMount shown;
    if (!mount(shown)) { return; }
    const QString top = shown.path() + u'/';
    for (int i = 0; i < 40; ++i) { QVERIFY(write(top + QString::number(i), "text")); }
    QFile children(u"/proc/%1/task/%1/children"_s.arg(shown.helper()));
    QVERIFY(children.open(QIODevice::ReadOnly));
    const pid_t other = children.readAll().trimmed().toInt();
    QVERIFY(other > 0);
    QCOMPARE(::kill(other, SIGSTOP), 0);
    QElapsedTimer clock;
    clock.start();
    for (int i = 0; i < 20; ++i) { QVERIFY(QFile::remove(top + QString::number(i))); }
    QVERIFY(clock.elapsed() >= 200);                        // The first one has waited, or this tests nothing.
    QVERIFY2(clock.elapsed() < 2000, qPrintable(QString::number(clock.elapsed())));
    QCOMPARE(::kill(other, SIGCONT), 0);
    for (int i = 20; i < 40; ++i) { QVERIFY(QFile::remove(top + QString::number(i))); }
    QCOMPARE(QDir(shown.path()).entryList(QDir::Files), QStringList());
    QCOMPARE(::kill(other, SIGKILL), 0);
    QVERIFY(write(top + u"last"_s, "text") && QFile::remove(top + u"last"_s));
}

/** The disk is full for a while, and a program that never asks writes on. With a gap in it, a database would count as damaged later on. */
void tst_vault_folder::leavesNoGapWhenThereWasNoRoom()
{
    QByteArray written;
    {
        VaultMount shown;
        if (!mount(shown)) { return; }
        const QByteArray path = QFile::encodeName(shown.path() + u"/log"_s);
        const auto append = [&](int from, int to)
        {
            const int log = ::open(path.constData(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
            for (int i = from; i < to; ++i)
            {
                const QByteArray piece(4096, char('a' + i));
                written += piece;
                if (::write(log, piece.constData(), std::size_t(piece.size())) != ssize_t(piece.size())) { return false; }
            }
            const bool isOnDisk = ::fdatasync(log) == 0;
            ::close(log);
            return isOnDisk;
        };
        QVERIFY(append(0, 2));
        const pid_t helper = pid_t(shown.helper());
        rlimit before {};
        QCOMPARE(::prlimit(helper, RLIMIT_FSIZE, nullptr, &before), 0);
        const rlimit full { rlim_t(FileCipher::storedLength(3 * 4096)), before.rlim_max };
        QCOMPARE(::prlimit(helper, RLIMIT_FSIZE, &full, nullptr), 0);
        QVERIFY(!append(2, 6));
        QCOMPARE(::prlimit(helper, RLIMIT_FSIZE, &before, nullptr), 0);
        QVERIFY(!append(6, 8));                             // Whoever asks hears it, also now.
    }
    VaultMount next;
    if (!mount(next)) { return; }
    const QByteArray stored = read(next.path() + u"/log"_s);
    QVERIFY2(stored.size() >= 3 * 4096 && stored.size() < written.size(), qPrintable(QString::number(stored.size())));
    QVERIFY(written.startsWith(stored));
}

/** T8: at the end the browser may still write, when nobody can open anything any more. */
void tst_vault_folder::goesOnWithWhatIsOpen()
{
    VaultMount first;
    if (!mount(first)) { return; }
    const QString path = first.path() + u"/f"_s;
    const int file = ::open(QFile::encodeName(path).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    QVERIFY(file >= 0);
    QCOMPARE(::write(file, "one ", 4), 4);
    const pid_t old = pid_t(first.helper());
    first.end();
    QTRY_VERIFY(!QFileInfo::exists(path));
    for (int i = 0; i < 20; ++i)
    {
        QCOMPARE(::write(file, "more", 4), 4);
        QCOMPARE(::fdatasync(file), 0);
        QTest::qWait(10);
    }
    QCOMPARE(::kill(old, 0), 0);
    // The next one waits until the last file is closed.
    std::jthread closing([file] { std::this_thread::sleep_for(std::chrono::milliseconds(500)); [[maybe_unused]] const ssize_t done = ::write(file, " end", 4); ::close(file); });
    VaultMount second;
    QElapsedTimer clock;
    clock.start();
    if (!mount(second)) { return; }
    QVERIFY(clock.elapsed() >= 400);
    QByteArray expected("one ");
    for (int i = 0; i < 20; ++i) { expected += "more"; }
    QCOMPARE(read(second.path() + u"/f"_s), expected + " end");
    QVERIFY(first.waitForEnd(1000));
}

/** A browser hangs, or leaves a file open and Comms Hub waits for the helper. What the kernel still keeps of it may not go with the helper. */
void tst_vault_folder::takesTheRestOfWhatIsNeverClosed()
{
    VaultMount first;
    if (!mount(first)) { return; }
    QFile file(first.path() + u"/f"_s);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Unbuffered));
    const QByteArray bytes(300'000, 'x');
    QCOMPARE(file.write(bytes), qint64(bytes.size()));
    first.end();
    QVERIFY(first.waitForEnd(9000));                        // Sooner than the next one gives up.
    VaultMount second;
    if (!mount(second)) { return; }
    QCOMPARE(read(second.path() + u"/f"_s), bytes);
}

/** The kernel has to hear the same length, whether it has opened the file or not. */
void tst_vault_folder::showsALostFileAsEmpty()
{
    {
        VaultMount shown;
        if (!mount(shown)) { return; }
        for (const QString& name : { u"/seen"_s, u"/added to"_s }) { QVERIFY(write(shown.path() + name, QByteArray(10000, 'x'))); }
    }
    for (const QString& name : { u"seen"_s, u"added to"_s })
    {
        QFile raw(stored(name));
        QVERIFY(raw.open(QIODevice::ReadWrite) && raw.write(QByteArray(FileHeader::Bytes, '\0')) == qint64(FileHeader::Bytes));
    }
    VaultMount shown;
    QVERIFY(mount(shown));
    QCOMPARE(QFileInfo(shown.path() + u"/seen"_s).size(), 0);
    QCOMPARE(read(shown.path() + u"/seen"_s), "");
    QFile more(shown.path() + u"/added to"_s);
    QVERIFY(more.open(QIODevice::Append) && more.write("new") == 3);
    more.close();
    QCOMPARE(read(more.fileName()), "new");
    shown.end();
    QVERIFY(shown.waitForEnd(3000));
    QVERIFY(mount(shown));
    QCOMPARE(read(shown.path() + u"/added to"_s), "new");
}

/** T8: at the end of a session and with Ctrl+C, everybody gets the signal at once. */
void tst_vault_folder::takesNoNoticeOfSignals()
{
    VaultMount shown;
    if (!mount(shown)) { return; }
    for (const int number : { SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGPIPE }) { QCOMPARE(::kill(pid_t(shown.helper()), number), 0); }
    QTest::qWait(100);
    QVERIFY(write(shown.path() + u"/f"_s, "text"));
    QCOMPARE(::getsid(pid_t(shown.helper())), pid_t(shown.helper())); // And the one from the terminal does not even reach it.
    const QString path = shown.path();
    shown.end();
    QVERIFY(shown.waitForEnd(3000));
    QCOMPARE(QFileInfo(stored(u"f"_s)).size(), qint64(FileCipher::storedLength(4)));
    if (::geteuid() == 0) { return; }                       // Nothing is closed for root.
    // A browser that is late writes nothing in the clear, not even by making all folders of the path anew.
    QVERIFY(!QDir().mkpath(path + u"/late"_s));
    QVERIFY(!write(path + u"/late"_s, "text"));
}

/** T8: two at once would each write from its own memory. */
void tst_vault_folder::waitsForTheOneBefore()
{
    VaultMount first;
    if (!mount(first)) { return; }
    VaultMount second;
    QElapsedTimer clock;
    clock.start();
    const VaultMount::Result result = second.start(vault(), someKeys());
    QCOMPARE(result.problem, VaultMount::Problem::InUse);
    QVERIFY(clock.elapsed() >= 9000);
    QVERIFY(write(first.path() + u"/f"_s, "text"));         // The first one has not noticed anything.
    first.end();
    QCOMPARE(second.start(vault(), someKeys()).problem, VaultMount::Problem::None);
    QCOMPARE(read(second.path() + u"/f"_s), "text");
}

void tst_vault_folder::comesBackAfterAKill_data()
{
    QTest::addColumn<QString>("who");
    QTest::newRow("the helper") << u"helper"_s;
    QTest::newRow("the program") << u"program"_s;
    QTest::newRow("both") << u"both"_s;
}

/** T8: whoever is killed, the next start finds what was there and leaves no dead mount behind. */
void tst_vault_folder::comesBackAfterAKill()
{
    QFETCH(QString, who);
    {
        VaultMount trial;
        if (!mount(trial)) { return; }
    }
    QProcess writer;
    startSelf(writer, { WriteSwitch, vault() });
    QVERIFY(writer.waitForReadyRead(20000));
    const QList<QByteArray> said = writer.readLine().trimmed().split(' ');
    QCOMPARE(said.size(), 2);
    const pid_t helper = said[0].toInt();
    const QString place = QFile::decodeName(said[1]);
    QVERIFY(helper > 0);
    QTRY_VERIFY(QFileInfo(stored(u"log"_s)).size() > 100000);
    QVERIFY(QFileInfo(place).isDir());                      // The kernel remembers that for a while, even without a helper.
    if (who != "program"_L1) { QCOMPARE(::kill(helper, SIGKILL), 0); }
    if (who != "helper"_L1) { writer.kill(); }
    if (who == "helper"_L1) { QTRY_COMPARE_WITH_TIMEOUT(::access(QFile::encodeName(place).constData(), F_OK), -1, 5000); }
    if (who == "helper"_L1) { writer.kill(); }
    QVERIFY(writer.waitForFinished(20000));

    VaultMount next;
    if (!mount(next)) { return; }
    QCOMPARE(next.path(), place);
    // Lines of equal length, in order. The last one may be cut off, and nothing else.
    const QByteArray log = read(next.path() + u"/log"_s);
    QVERIFY(log.size() > 90000);
    for (qsizetype i = 0; (i + 1) * 16 <= log.size(); ++i) { QCOMPARE(log.sliced(i * 16, 16), QByteArray::number(i).rightJustified(15, '0') + '\n'); }
    QVERIFY(write(next.path() + u"/new"_s, "text"));
    QCOMPARE(read(next.path() + u"/new"_s), "text");
    QFile mounts(u"/proc/self/mounts"_s);
    QVERIFY(mounts.open(QIODevice::ReadOnly));
    QCOMPARE(mounts.readAll().count(QFile::encodeName(next.path())), 1);
}

/** Some systems do not let us take a mount away again. Without another place there would be no way into the program any more. */
void tst_vault_folder::goesAroundWhatStaysMounted()
{
    const auto line = [](const QByteArray& place) { return "89 245 0:59 / " + place + " rw,nosuid - fuse.comms-hub comms-hub rw,user_id=1000\n"; };
    const QString wanted = u"/home/an na/höhle\\/open"_s;
    const QByteArray others = line("/") + line("/home/an") + line("/home/an na/höhle/open") + line("/home/an\\040na/höhle\\134/open/more") + "not a line\n\n";
    QCOMPARE(VaultMount::placesFor(wanted, {}), QStringList { wanted });
    QCOMPARE(VaultMount::placesFor(wanted, others), QStringList { wanted });
    const QByteArray dead = others + line("/home/an\\040na/höhle\\134/open");
    QCOMPARE(VaultMount::placesFor(wanted, dead), (QStringList { wanted, wanted + u"-2"_s }));
    const QByteArray both = dead + line("/home/an\\040na/höhle\\134/open-2") + line("/home/an\\040na/höhle\\134/open-4");
    QCOMPARE(VaultMount::placesFor(wanted, both), (QStringList { wanted, wanted + u"-2"_s, wanted + u"-3"_s }));

    VaultMount one;
    if (!mount(one)) { return; }
    QFile mounts(u"/proc/self/mountinfo"_s);
    QVERIFY(mounts.open(QIODevice::ReadOnly));
    QCOMPARE(VaultMount::placesFor(one.path(), mounts.readAll()).size(), 2);
}

/** It was shown in the data folder, because there was no runtime folder, and everybody was killed. */
void tst_vault_folder::clearsAwayWhatIsDeadElsewhere()
{
    const QByteArray runtime = qgetenv("XDG_RUNTIME_DIR");
    const auto restore = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", runtime); });
    const QString place = vault() + u"/open"_s;
    const auto isMounted = [&]
    {
        QFile mounts(u"/proc/self/mountinfo"_s);
        return mounts.open(QIODevice::ReadOnly) && VaultMount::placesFor(place, mounts.readAll()).size() > 1;
    };
    VaultMount shown;
    qunsetenv("XDG_RUNTIME_DIR");
    if (!mount(shown)) { return; }
    QCOMPARE(shown.path(), place);
    QVERIFY(write(place + u"/f"_s, "text"));
    QCOMPARE(::kill(pid_t(shown.helper()), SIGKILL), 0);
    shown.end();
    QVERIFY(shown.waitForEnd(5000) && isMounted());
    qputenv("XDG_RUNTIME_DIR", runtime);
    if (!mount(shown)) { return; }
    QVERIFY(shown.path() != place);
    QVERIFY(!isMounted());
    QVERIFY(!QFileInfo::exists(place));
    shown.end();
    QVERIFY(shown.waitForEnd(5000));
}

/** The helper was stopped for a while as it was asked for its keys. What it says later is not its end, and Comms Hub would start again. */
void tst_vault_folder::isNotOverWhenAnAnswerIsLate()
{
    VaultMount shown;
    if (!mount(shown)) { return; }
    const pid_t helper = pid_t(shown.helper());
    QCOMPARE(shown.keys().size(), std::size_t(1));
    QCOMPARE(::kill(helper, SIGSTOP), 0);
    const auto goOn = qScopeGuard([&] { ::kill(helper, SIGCONT); });
    QVERIFY(shown.keys().empty());
    QCOMPARE(::kill(helper, SIGCONT), 0);
    pollfd waiting { shown.socket(), POLLIN, 0 };
    int found = 0;
    do { found = ::poll(&waiting, 1, 10000); } while (found < 0 && errno == EINTR);
    QCOMPARE(found, 1);
    QVERIFY(shown.isServing());
    QVERIFY(!shown.hasEnded());
    QCOMPARE(::poll(&waiting, 1, 0), 0);                    // Thrown away.
    QCOMPARE(shown.keys().size(), std::size_t(1));
    QCOMPARE(::kill(helper, SIGKILL), 0);
    do { found = ::poll(&waiting, 1, 10000); } while (found < 0 && errno == EINTR);
    QVERIFY(shown.hasEnded() && !shown.isServing());
}

/** T8: by the user, or by a system that takes the runtime folder away. The browser must not go on in the folder below, and what it writes from
 *  then on does not count: it would strike out the files that it does not find any more. */
void tst_vault_folder::endsWhenItsMountIsTakenAway()
{
    VaultMount shown;
    if (!mount(shown)) { return; }
    const QString path = shown.path();
    QFile open(path + u"/open"_s);
    QVERIFY(open.open(QIODevice::WriteOnly) && open.write("text") == 4 && open.flush());
    QCOMPARE(QProcess::execute(u"fusermount3"_s, { u"-u"_s, u"-z"_s, path }), 0);
    pollfd waiting { shown.socket(), POLLIN, 0 };
    int found = 0;
    do { found = ::poll(&waiting, 1, 5000); } while (found < 0 && errno == EINTR); // Qt hears late of the program that has ended.
    QCOMPARE(found, 1);
    QVERIFY(::geteuid() == 0 || !write(path + u"/f"_s, "text"));
    open.write("more");                                     // It may work or not.
    open.close();
    QVERIFY(shown.waitForEnd(5000));
    if (!mount(shown)) { return; }
    QVERIFY(write(path + u"/f"_s, "text"));
    QCOMPARE(read(path + u"/open"_s), "text");
    shown.end();
    QVERIFY(shown.waitForEnd(5000));                        // Nobody waits any more after the last test.
}

// ------------------------------------------------------------------------------------------------------ other programs

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList arguments = app.arguments();
    if (arguments.value(1) == ReadSwitch)
    {
        const int file = ::open(QFile::encodeName(arguments.value(2)).constData(), O_RDONLY | O_CLOEXEC);
        const int folder = ::open(QFile::encodeName(arguments.value(2)).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        const bool isListed = !QDir(arguments.value(2)).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty();
        return file >= 0 || folder >= 0 || isListed ? 0 : 1;
    }
    if (arguments.value(1) == WriteSwitch)
    {
        VaultMount shown;
        if (shown.start(arguments.value(2), someKeys()).problem != VaultMount::Problem::None) { return 1; }
        const int file = ::open(QFile::encodeName(shown.path() + u"/log"_s).constData(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
        std::printf("%d %s\n", int(shown.helper()), QFile::encodeName(shown.path()).constData());
        std::fflush(stdout);
        for (qint64 i = 0;; ++i)
        {
            const QByteArray line = QByteArray::number(i).rightJustified(15, '0') + '\n';
            if (::write(file, line.constData(), size_t(line.size())) != line.size()) { ::pause(); }
            if (i % 5000 == 0) { ::usleep(1000); }
        }
    }
    const QTemporaryDir runtime;                            // An empty folder stays there after each mount.
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()));
    tst_vault_folder test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_vault_folder.moc"
