/**
 * @file tst_vault_file.cpp
 * @brief vault.json and its copy, the cryptography under it, and the files in the encrypted folder on Linux.
 *
 * The expected bytes come from other programs: Python's hmac and hashlib, the reference implementation of Argon2, and AES-XTS
 * worked out by hand from plain AES.
 */
#include "vault/Crypto.h"
#include "vault/PrivateFile.h"
#include "vault/VaultFile.h"
#include "vault/VaultKeeper.h"
#ifdef Q_OS_UNIX
#include "vault/FileCipher.h"

#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <array>
#include <cstring>
#include <new>
#include <numeric>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

template <class Array>
Array counting(int first)
{
    Array bytes {};
    std::iota(bytes.begin(), bytes.end(), static_cast<typename Array::value_type>(first));
    return bytes;
}

SecretKey keyOf(int first)
{
    SecretKey key;
    std::iota(key.data(), key.data() + SecretKey::Bytes, std::uint8_t(first));
    return key;
}

QByteArray hex(const void* data, std::size_t bytes) { return QByteArray(static_cast<const char*>(data), qsizetype(bytes)).toHex(); }
QByteArray hex(const SecretKey& key) { return hex(key.data(), SecretKey::Bytes); }

#ifdef Q_OS_UNIX
/** Where these bytes are now. Never kept: an assignment gives the memory back, and libcrypto would go on writing there. */
std::uint8_t* raw(QByteArray& bytes) { return reinterpret_cast<std::uint8_t*>(bytes.data()); }
#endif

/** A vault with these keys, under keyOf(9). */
VaultFile vaultWith(const MasterKeys& masters)
{
    VaultFile file;
    file.id = u"0123456789abcdef0123456789abcdef"_s;
    file.unlock = { { u"by"_s, u"file"_s }, { u"file"_s, u"/somewhere"_s } };
    if (!file.wrap(masters, keyOf(9))) { qFatal("No key could be wrapped"); }
    return file;
}

bool same(const MasterKeys& a, const MasterKeys& b)
{
    return std::ranges::equal(a, b, [](const MasterKey& x, const MasterKey& y) { return x.id == y.id && x.key == y.key; });
}

QByteArray contentOf(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("not there");
}

void put(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) { qFatal("Cannot write %s", qPrintable(path)); }
}

/** Every file below a folder and what is in it. */
QMap<QString, QByteArray> everythingIn(const QString& folder)
{
    QMap<QString, QByteArray> all;
    QDirIterator files(folder, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (files.hasNext())
    {
        const QString path = files.next();
        all.insert(path, contentOf(path));
    }
    return all;
}

} // namespace

class TestVaultFile final : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void otherProgramsGetTheSame();
    void whatWasChangedDoesNotOpen();
    void stretchingHasBounds_data();
    void stretchingHasBounds();
    void aKeyIsOverwritten();

    void aFileComesBackAsItWas();
    void aStrangeFileIsRefused_data();
    void aStrangeFileIsRefused();
    void onlyTheRightKeyFits();
    void severalKeys();

    void oneOfTwoCopiesIsEnough_data();
    void oneOfTwoCopiesIsEnough();
    void copiesThatDiffer();
    void neverANewKeyBesideOldData_data();
    void neverANewKeyBesideOldData();
    void anEmptyVaultKeepsNobodyOut();
    void startingAfreshDeletesNothing();
    void nowhereToWrite();
    void aFullDiskChangesNothing();
    void privateFiles();
    void whatNobodyWantsAnyMore();

#ifdef Q_OS_UNIX
    void contentsOfAFile();
    void blocksStandForThemselves();
    void lengths();
    void headers();
#endif

private:
    /** The key in a file, as on a system without a keyring. On Windows it is the account's. */
    VaultPlaces places() const { return { m_folder->filePath(u"vault"_s), m_folder->filePath(u"state/hub/"_s), m_folder->filePath(u"tmp/hub-"_s), {} }; }
    VaultAnswer open() const { return VaultKeeper(places(), m_never).open(); }
    QString vault(const QString& name = {}) const { return places().folder + u'/' + name; }

    std::unique_ptr<QTemporaryDir> m_folder;
    std::atomic<bool> m_never = false;
};

void TestVaultFile::init()
{
    m_folder = std::make_unique<QTemporaryDir>();
    QVERIFY(m_folder->isValid());
}

void TestVaultFile::otherProgramsGetTheSame()
{
    const auto salt = counting<crypto::FileSalt>(100);
    SecretKey key;
    QVERIFY(crypto::fileKey(keyOf(0), salt, 1, key));
    QCOMPARE(hex(key), "310ae78ab8131fc359e2d15d90aacdee40881c4440e76e83e87fa8dd7c65c15d"_ba);
    QVERIFY(crypto::fileKey(keyOf(0), salt, 2, key));
    QCOMPARE(hex(key), "47586d720c5794debec518844771d90a067fb1039a3b78a388abdcf87cf0ccfe"_ba);

    const std::string plain = "sixteen or more letters";
    std::array<std::uint8_t, 23 + crypto::TagBytes> sealed {};
    QCOMPARE(plain.size() + crypto::TagBytes, sealed.size());
    QVERIFY(crypto::seal(keyOf(0), counting<crypto::Nonce>(0), "hello", reinterpret_cast<const std::uint8_t*>(plain.data()), plain.size(), sealed.data()));
    QCOMPARE(hex(sealed.data(), sealed.size()), "346bae6fa080ac3be233b7e6de9b1d4defb3f34095092cf8dff81edb26f5fd26dfdb3772c7491a"_ba);

    crypto::Stretching how { crypto::Stretching::Kind::Pbkdf2Sha512, 0, 1000, 0, counting<std::array<std::uint8_t, 16>>(0) };
    QVERIFY(crypto::stretch("pass word", how, key));
    QCOMPARE(hex(key), "a0b73f20b8126d98ff0b91163f7b731be277616726010b1ce8665dc8e51c7b40"_ba);
    how = { crypto::Stretching::Kind::Argon2id, 64 * 1024, 3, 1, how.salt };
#ifdef Q_OS_WIN
    QVERIFY(!crypto::stretch("pass word", how, key));       // It has none, and says so.
#else
    QVERIFY(crypto::stretch("pass word", how, key));
    QCOMPARE(hex(key), "0464a46f987a98b755bc9f950cd180db08e264ab40999ee2aa6a7b2c9a797463"_ba);
#endif
    QVERIFY(crypto::newStretching(how) && crypto::isBearable(how));
}

void TestVaultFile::whatWasChangedDoesNotOpen()
{
    const QByteArray plain(100, 'p');
    std::array<std::uint8_t, 116> sealed {};
    const auto nonce = counting<crypto::Nonce>(0);
    QVERIFY(crypto::seal(keyOf(0), nonce, "with", reinterpret_cast<const std::uint8_t*>(plain.data()), 100, sealed.data()));
    std::array<std::uint8_t, 100> out {};
    QVERIFY(crypto::open(keyOf(0), nonce, "with", sealed.data(), sealed.size(), out.data()));
    QCOMPARE(hex(out.data(), out.size()), plain.toHex());
    for (std::uint8_t& byte : sealed)
    {
        byte ^= 1;
        QVERIFY(!crypto::open(keyOf(0), nonce, "with", sealed.data(), sealed.size(), out.data()));
        QCOMPARE(hex(out.data(), out.size()), QByteArray(100, '\0').toHex()); // Nor does anybody get to see it.
        byte ^= 1;
    }
    QVERIFY(!crypto::open(keyOf(1), nonce, "with", sealed.data(), sealed.size(), out.data()));
    QVERIFY(!crypto::open(keyOf(0), counting<crypto::Nonce>(1), "with", sealed.data(), sealed.size(), out.data()));
    QVERIFY(!crypto::open(keyOf(0), nonce, "wit", sealed.data(), sealed.size(), out.data()));
    for (std::size_t length = 0; length < sealed.size(); ++length) { QVERIFY(!crypto::open(keyOf(0), nonce, "with", sealed.data(), length, out.data())); }
    QVERIFY(crypto::open(keyOf(0), nonce, "with", sealed.data(), sealed.size(), sealed.data())); // In place.
    QCOMPARE(hex(sealed.data(), 100), plain.toHex());
}

void TestVaultFile::stretchingHasBounds_data()
{
    QTest::addColumn<bool>("isArgon");
    QTest::addColumn<quint32>("memoryKb");
    QTest::addColumn<quint32>("passes");
    QTest::addColumn<quint32>("lanes");
    QTest::addRow("no pass") << true << 65536u << 0u << 1u;
    QTest::addRow("21 passes") << true << 65536u << 21u << 1u;
    QTest::addRow("no memory") << true << 0u << 3u << 1u;
    QTest::addRow("over 1 GB") << true << 1024u * 1024u + 1u << 3u << 1u;
    QTest::addRow("no lane") << true << 65536u << 3u << 0u;
    QTest::addRow("too many lanes") << true << 65536u << 3u << 17u;
    QTest::addRow("no round") << false << 0u << 0u << 0u;
    QTest::addRow("over 20 million rounds") << false << 0u << 20'000'001u << 0u;
    QTest::addRow("as many as there can be") << false << 0u << 0xffffffffu << 0u;
}

void TestVaultFile::stretchingHasBounds()
{
    QFETCH(bool, isArgon);
    QFETCH(quint32, memoryKb);
    QFETCH(quint32, passes);
    QFETCH(quint32, lanes);
    SecretKey key;
    const crypto::Stretching how { isArgon ? crypto::Stretching::Kind::Argon2id : crypto::Stretching::Kind::Pbkdf2Sha512, memoryKb, passes, lanes, {} };
    QVERIFY(!crypto::stretch("x", how, key));
}

void TestVaultFile::aKeyIsOverwritten()
{
    alignas(SecretKey) unsigned char room[sizeof(SecretKey)] {};
    auto* key = new (room) SecretKey(keyOf(1));
    QCOMPARE(hex(room, sizeof room), hex(keyOf(1)));
    key->~SecretKey();
    QCOMPARE(hex(room, sizeof room), hex(SecretKey()));
}

void TestVaultFile::aFileComesBackAsItWas()
{
    const VaultFile file = vaultWith({ { 1, keyOf(50) } });
    const auto again = VaultFile::fromJson(file.toJson());
    QVERIFY(again);
    QVERIFY(*again == file);
    QVERIFY(same(again->unwrap(keyOf(9)).value(), { { 1, keyOf(50) } }));
    // As older and newer versions have to read it: this is a format, not only what we happen to write.
    const QJsonObject json = QJsonDocument::fromJson(file.toJson()).object();
    QCOMPARE(json.value(u"version"_s).toInt(), 1);
    QCOMPARE(json.value(u"keys"_s)[0][u"id"_s].toInt(), 1);
    QCOMPARE(QByteArray::fromBase64(json.value(u"keys"_s)[0][u"nonce"_s].toString().toLatin1()).size(), 12);
    QCOMPARE(QByteArray::fromBase64(json.value(u"keys"_s)[0][u"wrapped"_s].toString().toLatin1()).size(), 48);
    const auto old = VaultFile::fromJson(
        R"({"version":1,"id":"0123456789abcdef0123456789abcdef","unlock":{"by":"file"},"keys":[{"id":1,"nonce":"AAECAwQFBgcICQoL",)"
        R"("wrapped":"j8sc0AkoDNRdkEVYZTyuulsPXe8spoGj2IYHZvmM5lUHQa7e2MamvvQcR/zHvMWI"}]})");
    QVERIFY(old);
    QVERIFY(old->unwrap(keyOf(0)));
    QCOMPARE(hex(old->unwrap(keyOf(0))->at(0).key), hex(keyOf(200)));
}

void TestVaultFile::aStrangeFileIsRefused_data()
{
    QTest::addColumn<QByteArray>("json");
    const QJsonObject good = QJsonDocument::fromJson(vaultWith({ { 1, keyOf(50) } }).toJson()).object();
    const auto with = [&](const QString& name, const QJsonValue& value)
    {
        QJsonObject changed = good;
        changed.insert(name, value);
        return QJsonDocument(changed).toJson();
    };
    const auto withKey = [&](const QString& name, const QJsonValue& value)
    {
        QJsonObject key = good.value(u"keys"_s)[0].toObject();
        key.insert(name, value);
        return with(u"keys"_s, QJsonArray { key });
    };
    QTest::addRow("empty") << QByteArray();
    QTest::addRow("zeros") << QByteArray(400, '\0');
    QTest::addRow("cut off") << QJsonDocument(good).toJson().chopped(20);
    QTest::addRow("a list") << "[1,2]"_ba;
    QTest::addRow("version 0") << with(u"version"_s, 0);
    QTest::addRow("version 2") << with(u"version"_s, 2);
    QTest::addRow("version as a text") << with(u"version"_s, u"1"_s);
    QTest::addRow("short id") << with(u"id"_s, u"0123"_s);
    QTest::addRow("id with a path") << with(u"id"_s, u"../../../../0123456789abcdef0123"_s);
    QTest::addRow("id in capitals") << with(u"id"_s, u"0123456789ABCDEF0123456789ABCDEF"_s);
    QTest::addRow("no way to unlock") << with(u"unlock"_s, QJsonObject());
    QTest::addRow("no keys") << with(u"keys"_s, QJsonArray());
    QTest::addRow("key 0") << withKey(u"id"_s, 0);
    QTest::addRow("key below 0") << withKey(u"id"_s, -1);
    QTest::addRow("key number too large") << withKey(u"id"_s, qint64(0x100000000));
    QTest::addRow("short nonce") << withKey(u"nonce"_s, u"AAAA"_s);
    QTest::addRow("no nonce") << withKey(u"nonce"_s, QJsonValue());
    QTest::addRow("wrapped is not base64") << withKey(u"wrapped"_s, QString(64, u'!'));
    QTest::addRow("wrapped is too short") << withKey(u"wrapped"_s, QString(60, u'A'));
    QTest::addRow("wrapped is too long") << withKey(u"wrapped"_s, QString(68, u'A'));
    const QJsonValue key = good.value(u"keys"_s)[0];
    QTest::addRow("the same key twice") << with(u"keys"_s, QJsonArray { key, key });
    QJsonArray many;
    for (int i = 1; i <= 65; ++i)
    {
        QJsonObject one = key.toObject();
        one.insert(u"id"_s, i);
        many.append(one);
    }
    QTest::addRow("too many keys") << with(u"keys"_s, many);
}

void TestVaultFile::aStrangeFileIsRefused()
{
    QFETCH(QByteArray, json);
    QVERIFY(!VaultFile::fromJson(json));
}

void TestVaultFile::onlyTheRightKeyFits()
{
    const VaultFile file = vaultWith({ { 1, keyOf(50) } });
    QVERIFY(file.unwrap(keyOf(9)));
    QVERIFY(!file.unwrap(keyOf(10)));
    QVERIFY(!file.unwrap(SecretKey()));
    VaultFile changed = file;
    for (qsizetype i = 0; i < changed.keys[0].key.size(); ++i)
    {
        changed.keys[0].key[i] = char(changed.keys[0].key[i] ^ 0x10);
        QVERIFY(!changed.unwrap(keyOf(9)));
        changed.keys[0].key[i] = char(changed.keys[0].key[i] ^ 0x10);
    }
    QVERIFY(changed.unwrap(keyOf(9)));
    changed.keys[0].nonce[3] = char(changed.keys[0].nonce[3] ^ 1);
    QVERIFY(!changed.unwrap(keyOf(9)));
    // It belongs to this vault, this number and this place.
    changed = file;
    changed.id[0] = u'f';
    QVERIFY(!changed.unwrap(keyOf(9)));
    changed = file;
    changed.keys[0].id = 2;
    QVERIFY(!changed.unwrap(keyOf(9)));
    changed = file;
    changed.unlock.insert(u"by"_s, u"keyring"_s);
    QVERIFY(!changed.unwrap(keyOf(9)));
}

void TestVaultFile::severalKeys()
{
    const MasterKeys masters { { 1, keyOf(50) }, { 7, keyOf(60) }, { 0xffffffffu, keyOf(70) } };
    VaultFile file = vaultWith(masters);
    QVERIFY(file.keys[0].nonce != file.keys[1].nonce);
    const auto again = VaultFile::fromJson(file.toJson());
    QVERIFY(again && same(again->unwrap(keyOf(9)).value(), masters));
    std::swap(file.keys[0].key, file.keys[1].key);          // All or none.
    QVERIFY(!file.unwrap(keyOf(9)));
}

void TestVaultFile::oneOfTwoCopiesIsEnough_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<int>("damage");
    for (const QString& name : { u"vault.json"_s, u"vault.good.json"_s })
    {
        const QByteArray row = name.toLatin1();
        QTest::addRow("%s is gone", row.constData()) << name << -1;
        QTest::addRow("%s is empty", row.constData()) << name << 0;
        QTest::addRow("%s is cut off", row.constData()) << name << 100;
        QTest::addRow("%s is zeros", row.constData()) << name << -2;
        QTest::addRow("%s is a folder", row.constData()) << name << -3;
        QTest::addRow("a letter of the key in %s is another", row.constData()) << name << -4;
    }
}

void TestVaultFile::oneOfTwoCopiesIsEnough()
{
    QFETCH(QString, name);
    QFETCH(int, damage);
    const VaultAnswer first = open();
    QCOMPARE(first.state, VaultAnswer::State::Open);
    const QByteArray whole = contentOf(vault(name));
    put(vault(u"profiles/gmail/data/Cookies"_s), "x");
    if (damage == -1) { QVERIFY(QFile::remove(vault(name))); }
    if (damage >= 0) { put(vault(name), whole.first(damage)); }
    if (damage == -2) { put(vault(name), QByteArray(whole.size(), '\0')); }
    if (damage == -3) { QVERIFY(QFile::remove(vault(name)) && QDir().mkdir(vault(name))); }
    if (damage == -4)
    {
        const qsizetype at = whole.indexOf("wrapped") + 14;
        put(vault(name), QByteArray(whole).replace(at, 1, whole.at(at) == 'A' ? "B" : "A"));
    }

    const VaultAnswer now = open();
    QCOMPARE(now.state, VaultAnswer::State::Open);
    QVERIFY(same(now.keys, first.keys));
    if (damage == -3) { QVERIFY(QDir().rmdir(vault(name))); QCOMPARE(open().state, VaultAnswer::State::Open); }
    QCOMPARE(contentOf(vault(name)), whole);                // And both are there again.
}

void TestVaultFile::copiesThatDiffer()
{
    // Ended between the two: both open, and what vault.json says counts.
    const VaultFiles files(vault());
    const VaultFile old = vaultWith({ { 1, keyOf(50) } });
    QVERIFY(files.write(old, keyOf(9)));
    QVERIFY(files.areEqual());
    VaultFile newer = old;
    newer.unlock.insert(u"by"_s, u"keyring"_s);
    QVERIFY(newer.wrap({ { 1, keyOf(50) } }, keyOf(10)));
    put(vault(u"vault.good.json"_s), newer.toJson());
    QVERIFY(!files.areEqual());
    const QList<VaultFile> both = files.read();
    QCOMPARE(both.size(), 2);
    QVERIFY(both[0] == old && both[0].unwrap(keyOf(9)));
    QVERIFY(both[1] == newer && both[1].unwrap(keyOf(10)));
    QVERIFY(!files.write(newer, keyOf(9)));                 // One that its own key does not open is never let through to vault.json.
    QVERIFY(files.read()[0] == old);
}

void TestVaultFile::neverANewKeyBesideOldData_data()
{
    QTest::addColumn<QString>("data");
    QTest::addRow("a profile") << u"profiles/gmail/data/Cookies"_s;
    QTest::addRow("a profile that is on its way") << u"profiles/gmail.coming/x"_s;
    QTest::addRow("a hidden file") << u"profiles/.x"_s;
    QTest::addRow("a sealed profile") << u"gmail.sealed"_s;
    QTest::addRow("something of a later version") << u"whatever"_s;
}

void TestVaultFile::neverANewKeyBesideOldData()
{
    QFETCH(QString, data);
    QCOMPARE(open().state, VaultAnswer::State::Open);
    put(vault(data), "encrypted");
    const auto whole = everythingIn(m_folder->path());
    for (const QByteArray& damaged : { QByteArray(), QByteArray("{}"), QByteArray("gone") })
    {
        for (const QString& name : { u"vault.json"_s, u"vault.good.json"_s })
        {
            if (damaged == "gone") { QVERIFY(QFile::remove(vault(name))); }
            else { put(vault(name), damaged); }
        }
        const auto before = everythingIn(m_folder->path());
        const VaultAnswer answer = open();
        QCOMPARE(answer.state, VaultAnswer::State::Damaged);
        QVERIFY(answer.keys.empty());
        QCOMPARE(everythingIn(m_folder->path()), before);   // Nothing was touched, so whoever puts vault.json back has it all.
    }
    const QByteArray good = whole.value(QDir::cleanPath(vault(u"vault.json"_s)));
    put(vault(u"vault.json"_s), good);
    QCOMPARE(open().state, VaultAnswer::State::Open);

    // Whatever a later version makes of the file, it is not damaged, and that one can still open it.
    for (const auto& [from, to] : { std::pair("\"version\": 1", "\"version\": 2"), std::pair("\"by\": \"", "\"by\": \"new ") })
    {
        const QByteArray newer = QByteArray(good).replace(from, to);
        QVERIFY(newer != good);
        for (const QString& name : { u"vault.json"_s, u"vault.good.json"_s }) { put(vault(name), newer); }
        const VaultAnswer answer = open();
        QVERIFY(answer.isNewer && answer.keys.empty());
        QVERIFY(answer.state == VaultAnswer::State::Damaged || answer.state == VaultAnswer::State::NoKey);
        QCOMPARE(contentOf(vault(u"vault.json"_s)), newer);
    }
    put(vault(u"vault.json"_s), good);
    QCOMPARE(open().state, VaultAnswer::State::Open);

#ifdef Q_OS_UNIX
    // Nor when vault.json is whole and only its key has gone.
    QVERIFY(QDir(m_folder->filePath(u"state"_s)).removeRecursively());
    const auto before = everythingIn(m_folder->path());
    const VaultAnswer answer = open();
    QCOMPARE(answer.state, VaultAnswer::State::NoKey);
    QCOMPARE(answer.why, KeyAnswer::NotThere);
    QCOMPARE(answer.place, KeyPlace::KeyFile);
    QVERIFY(answer.file.startsWith(places().keyFile));      // For the words.
    QCOMPARE(everythingIn(m_folder->path()), before);
#endif
}

void TestVaultFile::anEmptyVaultKeepsNobodyOut()
{
    const VaultAnswer first = open();
    QCOMPARE(first.state, VaultAnswer::State::Open);
    QVERIFY(QDir().mkpath(vault(u"profiles"_s)));
    QVERIFY(QDir().mkpath(vault(u"open/1"_s)));
    put(vault(u"lock"_s), "");
    put(vault(u"vault.json"_s), "{");
    put(vault(u"vault.good.json"_s), "{");
    const VaultAnswer second = open();
    QCOMPARE(second.state, VaultAnswer::State::Open);
    QVERIFY(!same(second.keys, first.keys));
    QVERIFY(same(open().keys, second.keys));
#ifdef Q_OS_UNIX
    QVERIFY(QDir(m_folder->filePath(u"state"_s)).removeRecursively());
    QCOMPARE(open().state, VaultAnswer::State::Open);
#endif
}

void TestVaultFile::startingAfreshDeletesNothing()
{
    const VaultAnswer first = open();
    put(vault(u"profiles/gmail/data/Cookies"_s), "encrypted");
    const QString aside = putVaultAside(vault().chopped(1));
    QVERIFY(QFileInfo(aside).fileName().startsWith("vault-aside-2"_L1));
    QVERIFY(!QFileInfo::exists(vault()));
    const VaultAnswer second = open();
    QCOMPARE(second.state, VaultAnswer::State::Open);
    QVERIFY(!same(first.keys, second.keys));
    put(vault(u"profiles/gmail/data/Cookies"_s), "encrypted");
    const QString another = putVaultAside(vault().chopped(1));
    QVERIFY(!another.isEmpty() && another != aside);
    // Put back, it opens: its key has stayed.
    QVERIFY(QDir().rename(aside, vault().chopped(1)));
    QVERIFY(same(open().keys, first.keys));
    QVERIFY(putVaultAside(m_folder->filePath(u"not there"_s)).isEmpty());
}

void TestVaultFile::nowhereToWrite()
{
    // A file stands where a folder has to be. That stops everybody, an administrator, too.
    put(m_folder->filePath(u"vault"_s), "in the way");
    const VaultAnswer noFolder = open();
    QVERIFY(noFolder.state != VaultAnswer::State::Open && noFolder.keys.empty());
    QCOMPARE(contentOf(m_folder->filePath(u"vault"_s)), "in the way"_ba);
#ifdef Q_OS_UNIX
    QVERIFY(QFile::remove(m_folder->filePath(u"vault"_s)));
    put(m_folder->filePath(u"state"_s), "in the way");
    const VaultAnswer noState = open();
    QCOMPARE(noState.state, VaultAnswer::State::NotYet);    // Nothing is encrypted, so the program goes on as before.
    QVERIFY(noState.keys.empty());
    QVERIFY(QFile::remove(m_folder->filePath(u"state"_s)));
    QCOMPARE(open().state, VaultAnswer::State::Open);       // The next start tries again.
#endif
}

void TestVaultFile::aFullDiskChangesNothing()
{
#ifndef Q_OS_UNIX
    QSKIP("needs a limit on the size of files");
#else
    // Every write behind the first `limit` bytes of a file fails, as on a disk that is full.
    signal(SIGXFSZ, SIG_IGN);
    rlimit whole {};
    getrlimit(RLIMIT_FSIZE, &whole);
    const auto limitTo = [&](rlim_t bytes) { const rlimit limit { bytes, whole.rlim_max }; setrlimit(RLIMIT_FSIZE, &limit); };
    const VaultAnswer first = open();
    put(vault(u"profiles/gmail/data/Cookies"_s), "encrypted");
    const SecretText passphrase(u"a passphrase");
    const auto before = everythingIn(m_folder->path());
    for (const rlim_t limit : { 0, 1, 63, 64, 200, 300 })
    {
        limitTo(limit);
        const VaultChange changed = VaultKeeper(places(), m_never).usePassphrase(passphrase);
        limitTo(whole.rlim_cur);
        QCOMPARE(changed, VaultChange::Failed);
        QCOMPARE(everythingIn(m_folder->path()), before);
        QVERIFY(same(open().keys, first.keys));
    }
    // And the first start of all.
    for (const rlim_t limit : { 0, 10, 64, 200, 300 })
    {
        m_folder = std::make_unique<QTemporaryDir>();
        limitTo(limit);
        const VaultAnswer full = open();
        limitTo(whole.rlim_cur);
        QCOMPARE(full.state, VaultAnswer::State::NotYet);
        const auto left = everythingIn(m_folder->path());
        for (const QString& path : left.keys()) { QVERIFY2(!path.endsWith(".key"_L1), qPrintable(path)); }
        QCOMPARE(open().state, VaultAnswer::State::Open);
    }
#endif
}

void TestVaultFile::privateFiles()
{
    const QString path = m_folder->filePath(u"a/b/file"_s);
    QVERIFY(!writePrivateFile(path, "text"));
    QVERIFY(makePrivateFolder(m_folder->filePath(u"a/b"_s)));
    put(path + ".new"_L1, "left by a crash");
    QVERIFY(writePrivateFile(path, "text"));
    QVERIFY(writePrivateFile(path, "another"));
    QCOMPARE(contentOf(path), "another"_ba);
    QCOMPARE(everythingIn(m_folder->path()).size(), 1);
    SecretBytes bytes;
    QCOMPARE(readPrivateFile(path, 7, bytes), FileReading::Ok);
    QCOMPARE(QByteArrayView(bytes), "another"_ba);
    QCOMPARE(readPrivateFile(path, 6, bytes), FileReading::Failed);
    QCOMPARE(readPrivateFile(m_folder->filePath(u"none"_s), 6, bytes), FileReading::Missing);
    QCOMPARE(readPrivateFile(m_folder->path(), 6, bytes), FileReading::Failed);
#ifdef Q_OS_UNIX
    struct stat about {};
    QCOMPARE(::stat(QFile::encodeName(path).constData(), &about), 0);
    QCOMPARE(about.st_mode & 0777u, 0600u);
    QCOMPARE(::stat(QFile::encodeName(m_folder->filePath(u"a/b"_s)).constData(), &about), 0);
    QCOMPARE(about.st_mode & 0777u, 0700u);
    QCOMPARE(::mkfifo(QFile::encodeName(m_folder->filePath(u"pipe"_s)).constData(), 0600), 0);
    QCOMPARE(readPrivateFile(m_folder->filePath(u"pipe"_s), 6, bytes), FileReading::Failed); // And does not wait for ever.
    // Somebody has put a link there, and the file that it leads to is not touched.
    QVERIFY(QFile::link(path, m_folder->filePath(u"trap.new"_s)));
    QVERIFY(writePrivateFile(m_folder->filePath(u"trap"_s), "secret"));
    QCOMPARE(contentOf(path), "another"_ba);
#endif
    QVERIFY(deletePrivateFile(path));
    QVERIFY(deletePrivateFile(path));
}

/** The marks of whoever wants no encryption any more, and what may be deleted when. */
void TestVaultFile::whatNobodyWantsAnyMore()
{
    using Leaving = VaultFiles::Leaving;
    const VaultFiles files(vault());
    QCOMPARE(open().state, VaultAnswer::State::Open);
    const QString profile = vault(u"profiles/mail/data"_s);
    QVERIFY(QDir().mkpath(profile) && writePrivateFile(profile + u"/Cookies"_s, "encrypted"));
    QVERIFY(files.isThere() && files.hasData() && files.leaving() == Leaving::No);

    // As long as it is only a wish, nothing goes.
    QVERIFY(files.setLeaving(Leaving::Wanted));
    QCOMPARE(files.leaving(), Leaving::Wanted);
    QVERIFY(!files.clear() && !files.remove() && files.hasData());
    files.removeRemains();
    QVERIFY(files.isThere() && files.hasData());
    QVERIFY(files.setLeaving(Leaving::No));
    QCOMPARE(files.leaving(), Leaving::No);

    // Decided, and then it did not work after all. Both marks go.
    QVERIFY(files.setLeaving(Leaving::Wanted) && files.setLeaving(Leaving::Decided));
    QCOMPARE(files.leaving(), Leaving::Decided);
    QVERIFY(files.setLeaving(Leaving::No));
    QCOMPARE(files.leaving(), Leaving::No);
    QCOMPARE(open().state, VaultAnswer::State::Open);

    QVERIFY(files.setLeaving(Leaving::Decided));
    QVERIFY(files.clear() && !files.hasData());
    QVERIFY(files.isThere() && files.leaving() == Leaving::Decided); // With what is needed to find the key.
    QVERIFY(files.remove());
    QVERIFY(!QFileInfo::exists(vault()));

    // Ended by force at the very end, or a copy of which somebody has deleted the files: that is no vault.
    QVERIFY(QDir().mkpath(vault(u"open"_s)) && QDir().mkpath(vault(u"profiles"_s)) && writePrivateFile(vault(u"lock"_s), {}));
    files.removeRemains();
    QVERIFY(!QFileInfo::exists(vault()));
    // But what is encrypted stays, although nothing here can open it.
    QVERIFY(QDir().mkpath(profile) && writePrivateFile(profile + u"/Cookies"_s, "encrypted"));
    files.removeRemains();
    QVERIFY(QFileInfo::exists(profile + u"/Cookies"_s));
}

#ifdef Q_OS_UNIX
void TestVaultFile::contentsOfAFile()
{
    const auto salt = counting<crypto::FileSalt>(100);
    FileCipher cipher(keyOf(0), salt);
    QVERIFY(cipher.isReady());
    QByteArray plain(3 * 4096, '\0');
    for (qsizetype i = 0; i < plain.size(); ++i) { plain[i] = char(i * 7 + i / 256); }
    QByteArray bytes = plain;
    QVERIFY(cipher.encrypt(raw(bytes), 0, std::size_t(bytes.size())));
    QCOMPARE(bytes.first(32).toHex(), "190f94abbe7da80e98e4595904e907a0a858d99aacfc14efe8ece434b2f1f24b"_ba);
    QCOMPARE(bytes.sliced(4096, 16).toHex(), "2220fcae92691ab0099445df3970dfda"_ba);
    QCOMPARE(bytes.sliced(8192, 16).toHex(), "ad910b50ed133ad4368cabd1cb512e65"_ba);
    QCOMPARE(bytes.last(16).toHex(), "a62a5b377347400082b4ce4e1e0d1776"_ba);
    QVERIFY(cipher.decrypt(raw(bytes), 0, std::size_t(bytes.size())));
    QCOMPARE(bytes, plain);
    // Far behind what fits into 32 bits.
    const std::uint64_t far = ((std::uint64_t(1) << 33) + 5) * 4096;
    QVERIFY(cipher.encrypt(raw(bytes), far, 32));
    QCOMPARE(bytes.first(32).toHex(), "1028390c7ea2ffb09f2becd15cc99f9a6505d8a15f8ad13c29e7a39dd7297ce1"_ba);
    // Another file, another key.
    FileCipher other(keyOf(0), counting<crypto::FileSalt>(101));
    bytes = plain;
    QVERIFY(other.encrypt(raw(bytes), 0, 4096));
    QCOMPARE(bytes.first(16).toHex(), "75e393c450d090318abb5764e432e03e"_ba);
    QCOMPARE(bytes.sliced(4080, 16).toHex(), "59c9e6dc89e817cc338dbe9588c4d7ae"_ba);
    QCOMPARE(bytes.sliced(4096), plain.sliced(4096));       // Nothing behind what it was given.
    QVERIFY(!cipher.encrypt(raw(bytes), 16, 16));           // Not where a unit begins.
    QVERIFY(!cipher.encrypt(raw(bytes), 0, 17));
    FileCipher moved = std::move(other);
    QVERIFY(moved.isReady());
    QVERIFY(!moved.decrypt(raw(bytes), 4096, 15));
}

void TestVaultFile::blocksStandForThemselves()
{
    FileCipher cipher(keyOf(0), counting<crypto::FileSalt>(1));
    QByteArray plain(2 * 4096, 'a');
    QByteArray stored = plain;
    QVERIFY(cipher.encrypt(raw(stored), 0, std::size_t(stored.size())));

    // A block in the middle of a unit, written by itself: begins with the unit, and what comes before does not count.
    QByteArray part(4096 / 2 + 16, '?');
    part.replace(2048, 16, QByteArray(16, 'b'));
    QVERIFY(cipher.encrypt(raw(part), 4096, std::size_t(part.size())));
    stored.replace(4096 + 2048, 16, part.sliced(2048, 16));
    plain.replace(4096 + 2048, 16, QByteArray(16, 'b'));
    // Two that never reached the disk, and one that is torn.
    stored.replace(0, 16, QByteArray(16, '\0'));
    plain.replace(0, 16, QByteArray(16, '\0'));
    stored.replace(4096 + 4080, 16, QByteArray(16, '\0'));
    plain.replace(4096 + 4080, 16, QByteArray(16, '\0'));
    stored[3 * 16 + 1] = char(stored.at(3 * 16 + 1) ^ 1);
    QVERIFY(cipher.decrypt(raw(stored), 0, std::size_t(stored.size())));
    QVERIFY(stored.sliced(3 * 16, 16) != plain.sliced(3 * 16, 16));
    stored.replace(3 * 16, 16, plain.sliced(3 * 16, 16));
    QCOMPARE(stored, plain);
}

void TestVaultFile::lengths()
{
    const auto isRight = [](std::uint64_t length)
    {
        const std::uint64_t stored = FileCipher::storedLength(length);
        return stored >= FileHeader::Bytes + length && stored <= FileHeader::Bytes + length + 31 && FileCipher::plainLength(stored) == length;
    };
    for (std::uint64_t length = 0; length <= 10'000; ++length) { QVERIFY2(isRight(length), qPrintable(QString::number(length))); }
    for (const std::uint64_t length : { (std::uint64_t(1) << 32) - 1, std::uint64_t(1) << 32, (std::uint64_t(1) << 40) + 7 }) { QVERIFY(isRight(length)); }
    QCOMPARE(FileCipher::storedLength(0), std::uint64_t(4096));
    QCOMPARE(FileCipher::storedLength(16), std::uint64_t(4096 + 16));
    QCOMPARE(FileCipher::storedLength(17), std::uint64_t(4096 + 32 + 1));
    // Cut off anywhere it is never longer than what is stored.
    for (std::uint64_t stored = 0; stored < 4096 + 16; ++stored) { QCOMPARE(FileCipher::plainLength(stored), std::uint64_t(0)); }
    for (std::uint64_t stored = 4096 + 16; stored < 4096 + 5000; ++stored) { QVERIFY(FileCipher::plainLength(stored) <= stored - 4096); }
}

void TestVaultFile::headers()
{
    FileHeader header;
    QVERIFY(FileHeader::make(0x01020304, header));
    FileHeader another;
    QVERIFY(FileHeader::make(1, another) && another.salt != header.salt);
    std::uint8_t bytes[FileHeader::Bytes];
    header.salt = counting<crypto::FileSalt>(1);
    header.write(bytes);
    QCOMPARE(hex(bytes, 48), "4348554276310100"_ba "0403020100000000"_ba + hex(header.salt.data(), 32));
    QCOMPARE(hex(bytes + 48, FileHeader::Bytes - 48), QByteArray(FileHeader::Bytes - 48, '\0').toHex());

    std::uint8_t used[FileHeader::UsedBytes];
    const auto read = [&](FileHeader& into) { return FileHeader::read(used, into); };
    std::memcpy(used, bytes, sizeof used);
    FileHeader now;
    QCOMPARE(read(now), FileHeader::Reading::Ours);
    QCOMPARE(now.key, header.key);
    QVERIFY(now.salt == header.salt);
    used[6] = 2;
    QCOMPARE(read(now), FileHeader::Reading::Newer);        // Not to be made empty by an older Comms Hub.
    used[0] = 'X';
    QCOMPARE(read(now), FileHeader::Reading::Lost);
    std::memset(used, 0, sizeof used);
    QCOMPARE(read(now), FileHeader::Reading::Lost);
}
#endif

QTEST_GUILESS_MAIN(TestVaultFile)

#include "tst_vault_file.moc"
