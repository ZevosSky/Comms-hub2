/**
 * @file tst_update_proof.cpp
 * @brief Whether a file of a release is genuine: each rule with one proof that breaks it, real proofs of others, and noise.
 *
 * tests/update/make_proof.py has made data/cases.json, with an authority of its own whose key it has thrown away.
 * data/vue-3.5.48.json is what GitHub has signed for that release of Vue, as registry.npmjs.org hands it out.
 */
#include "update/Certificate.h"
#include "update/Proof.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTest>

using namespace hub::update;
using namespace Qt::StringLiterals;

Q_DECLARE_METATYPE(hub::update::Doubt)

namespace
{

const QString Version = u"2.1.0"_s;
const QString Setup = u"Comms-Hub-Native-Setup.exe"_s;

QByteArray sha256(const QByteArray& text) { return QCryptographicHash::hash(text, QCryptographicHash::Sha256); }

QByteArray read(const QString& name)
{
    QFile file(QFINDTESTDATA("update/data/" + name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/** That of the real releases, but with the authority of the test and a number for the repository. */
Source testSource(const QByteArray& authority)
{
    Source source = Source::ours();
    source.repositoryId = "1";
    source.authorities = { authority };
    return source;
}

Source vue()
{
    Source source = Source::ours();
    source.repository = "vuejs/core";
    source.repositoryId = "137078487";
    source.environment = "Release";
    return source;
}

/** What is said when all but the list of files is as it should be. GitHub names the files for npm by their SHA-512 only. */
const QString AllButTheFiles = u"The proof has a list of files that this version cannot read."_s;

} // namespace

class UpdateProofTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init() { QTest::failOnWarning(); }
    void cases_data();
    void cases();
    void otherForms_data();
    void otherForms();
    void cutOff();
    void deep_data();
    void deep();
    void tooLarge();
    void files();
    void versions_data();
    void versions();
    void oneOfGitHub();
    void anotherSource_data();
    void anotherSource();
    void ourSource();
    void namesAndAddresses();
    void nothingFromOutside();
    void noise_data();
    void noise();
    void noiseInTheCertificate();

private:
    QByteArray m_good;
    QJsonArray m_cases;
    Source m_source;
    Proof m_proof; ///< Of m_good.
};

void UpdateProofTest::initTestCase()
{
    if (!hasLibrary())
    {
        // Such a build must never say yes. The rest needs a library to ask.
        QCOMPARE(int(readProof(read(u"vue-3.5.48.json"_s), u"3.5.48"_s, vue()).doubt), int(Doubt::Unknown));
        QVERIFY(!canProve());
        QSKIP("Built without libcrypto");
    }
    const QJsonObject data = QJsonDocument::fromJson(read(u"cases.json"_s)).object();
    m_cases = data["cases"_L1].toArray();
    m_source = testSource(QByteArray::fromBase64(data["authority"_L1].toString().toLatin1()));
    m_good = m_cases.first()["bundle"_L1].toString().toUtf8();
    m_proof = readProof(m_good, Version, m_source);
    QCOMPARE(m_proof.reason, QString());
    QCOMPARE(m_cases.size(), 119);
}

void UpdateProofTest::cases_data()
{
    QTest::addColumn<QString>("doubt");
    QTest::addColumn<QString>("reason");
    QTest::addColumn<QByteArray>("bundle");
    for (const QJsonValue& one : std::as_const(m_cases))
    {
        QTest::newRow(qPrintable(one["name"_L1].toString())) << one["doubt"_L1].toString() << one["reason"_L1].toString() << one["bundle"_L1].toString().toUtf8();
    }
}

void UpdateProofTest::cases()
{
    QFETCH(QString, doubt);
    QFETCH(QString, reason);
    QFETCH(QByteArray, bundle);
    const Proof proof = readProof(bundle, Version, m_source);
    // The reason as well: a proof that is refused for another one does not show that its own rule works.
    QCOMPARE(proof.reason, reason);
    QCOMPARE(int(proof.doubt), int(doubt == "none"_L1 ? Doubt::None : doubt == "wrong"_L1 ? Doubt::Wrong : Doubt::Unknown));
    QCOMPARE(proof.files.isEmpty(), proof.doubt != Doubt::None);
    QCOMPARE(proof.covers(Setup, sha256("setup")), proof.doubt == Doubt::None);
    // None of them is worth anything for the real program, not even the right one.
    QCOMPARE(int(readProof(bundle, Version, vue()).doubt), int(Doubt::Unknown));
    Source real = Source::ours();
    real.repositoryId = "1";
    QCOMPARE(int(readProof(bundle, Version, real).doubt), int(Doubt::Unknown));
}

void UpdateProofTest::otherForms_data()
{
    QTest::addColumn<QByteArray>("bundle");
    QTest::addColumn<QString>("reason");
    const QString form = u"The proof has a form that this version cannot read."_s;
    const auto with = [this](const char* what, const QByteArray& instead)
    {
        const qsizetype place = m_good.indexOf(what);
        Q_ASSERT(place >= 0);
        return QByteArray(m_good).replace(place, qsizetype(qstrlen(what)), instead);
    };
    const QByteArray payload = QJsonDocument::fromJson(m_good)["dsseEnvelope"_L1]["payload"_L1].toString().toUtf8();
    const QByteArray signature = m_good.mid(m_good.indexOf("{\"sig\""), m_good.indexOf(']', m_good.indexOf("{\"sig\"")) - m_good.indexOf("{\"sig\""));

    QTest::newRow("as it is") << m_good << QString();
    QTest::newRow("with room") << QJsonDocument::fromJson(m_good).toJson() << QString();
    QTest::newRow("with more in it") << with("{", "{\"later\":{\"mediaType\":[1,{}]},") << QString();
    QTest::newRow("another number of the form") << with("bundle.v0.3+json", "bundle.v0.4+json") << QString();

    QTest::newRow("nothing") << QByteArray() << u"There is no proof."_s;
    QTest::newRow("no JSON") << QByteArray("<html>Not Found</html>") << form;
    QTest::newRow("a list") << '[' + m_good + ']' << form;
    QTest::newRow("something behind it") << m_good + "{}" << form;
    QTest::newRow("twice") << m_good + '\n' + m_good << form;
    QTest::newRow("a zero byte in it") << with(",", QByteArray(",\0", 2)) << form;
    QTest::newRow("no UTF-8") << with("tlogEntries", "\xff\xfe") << form;
    QTest::newRow("another kind") << with("application/vnd.dev.sigstore.bundle", "application/json") << form;
    QTest::newRow("a kind that is a number") << with("\"application/vnd.dev.sigstore.bundle.v0.3+json\"", "3") << form;
    QTest::newRow("no certificate") << with("rawBytes", "bytes") << form;
    QTest::newRow("a certificate that is a list") << with("\"certificate\":", "\"certificate\":[],\"other\":") << form;
    QTest::newRow("no list of signatures") << with("[" + signature + "]", signature) << form;
    QTest::newRow("no signature") << with(signature, "") << form;
    QTest::newRow("two signatures") << with(signature, signature + ',' + signature) << form;
    QTest::newRow("a good signature and a bad one") << with(signature, signature + ",{\"sig\":\"AAAA\"}") << form;
    QTest::newRow("no text") << with(payload, "") << form;
    QTest::newRow("a text that is a number") << with('"' + payload + '"', "1e999") << form;
    QTest::newRow("a text in lines") << with(payload, payload.first(76) + "\\n" + payload.sliced(76)) << form;
    QTest::newRow("a text with a blank") << with(payload, payload + ' ') << form;
    QTest::newRow("a text with other letters") << with(payload, payload.first(8) + "\xc3\xa4" + payload.sliced(8)) << form;
    QTest::newRow("no kind of text") << with("payloadType", "type") << form;

    const QString unfit = u"The signature does not fit."_s;
    QTest::newRow("a signature that is a number") << with(signature, "{\"sig\":0}") << unfit;
    QTest::newRow("a signature that is a list") << with(signature, "{\"sig\":[" + signature + "]}") << unfit;
    QTest::newRow("a signature that is a text") << with(signature, "\"sig\"") << unfit;
    QTest::newRow("a signature that is no Base64") << with(signature, "{\"sig\":\"?\"}") << unfit;

    // Which of the two would count? The answer must not matter, so there is none.
    QTest::newRow("the text twice") << with("\"payload\":", "\"payload\":\"AAAA\",\"payload\":") << form;
    QTest::newRow("the text twice, the good one first") << with("\"payloadType\":", "\"payload\":\"AAAA\",\"payloadType\":") << form;
    QTest::newRow("the text twice, spelled differently") << with("\"payload\":", "\"pay\\u006coad\":\"AAAA\",\"payload\":") << form;
    QTest::newRow("the same text twice") << with("\"payload\":", "\"payload\":\"" + payload + "\",\"payload\":") << form;
    QTest::newRow("the certificate twice") << with("\"rawBytes\":", "\"rawBytes\":\"AAAA\",\"rawBytes\":") << form;
    QTest::newRow("the envelope twice") << with("\"dsseEnvelope\":", "\"dsseEnvelope\":{},\"dsseEnvelope\":") << form;
    QTest::newRow("something twice that is not used") << with("{", "{\"x\":{\"y\":1,\"y\":1},") << form;
}

void UpdateProofTest::otherForms()
{
    QFETCH(QByteArray, bundle);
    QFETCH(QString, reason);
    const Proof proof = readProof(bundle, Version, m_source);
    QCOMPARE(proof.reason, reason);
    QCOMPARE(int(proof.doubt), int(reason.isEmpty() ? Doubt::None : reason.contains("signature"_L1) ? Doubt::Wrong : Doubt::Unknown));
    if (reason.isEmpty()) { QCOMPARE(proof.files, m_proof.files); }
}

void UpdateProofTest::cutOff()
{
    for (qsizetype size = 0; size < m_good.size(); ++size)
    {
        const Proof proof = readProof(m_good.first(size), Version, m_source);
        QCOMPARE(int(proof.doubt), int(Doubt::Unknown));
        QVERIFY(proof.files.isEmpty());
    }
}

void UpdateProofTest::deep_data()
{
    QTest::addColumn<QByteArray>("open");
    QTest::addColumn<QByteArray>("close");
    QTest::newRow("lists") << QByteArray("[") << QByteArray("]");
    QTest::newRow("objects") << QByteArray("{\"a\":") << QByteArray("}");
    QTest::newRow("both") << QByteArray("[{\"a\":") << QByteArray("}]");
    QTest::newRow("never closed") << QByteArray("[") << QByteArray();
}

void UpdateProofTest::deep()
{
    QFETCH(QByteArray, open);
    QFETCH(QByteArray, close);
    for (const int depth : { 10, 500, 1000, 1023, 1024, 1025, 30000 })
    {
        const QByteArray bundle = QByteArray(m_good).insert(1, "\"x\":" + open.repeated(depth) + "0" + close.repeated(depth) + ',');
        const Proof proof = readProof(bundle, Version, m_source);
        // Qt reads up to 1024 levels. What it reads is harmless, and beyond that nothing is read.
        QVERIFY(proof.doubt == Doubt::None ? depth < 1024 && proof.files == m_proof.files : proof.files.isEmpty());
        if (depth == 10) { QCOMPARE(proof.doubt == Doubt::None, !close.isEmpty()); }
        if (depth > 1024) { QCOMPARE(int(proof.doubt), int(Doubt::Unknown)); }
    }
}

void UpdateProofTest::tooLarge()
{
    const qsizetype limit = 256 * 1024;
    QCOMPARE(readProof(m_good + QByteArray(limit - m_good.size(), ' '), Version, m_source).reason, QString());
    QCOMPARE(readProof(m_good + QByteArray(limit + 1 - m_good.size(), ' '), Version, m_source).reason, u"The proof is too large."_s);
    QElapsedTimer timer;
    timer.start();
    // The most names that fit in.
    const QByteArray names = "{\"x\":[" + QByteArray("{\"\":0},").repeated(limit / 8 - 10) + "0]}";
    QCOMPARE(int(readProof(names, Version, m_source).doubt), int(Doubt::Unknown));
    QVERIFY2(timer.elapsed() < 5000, qPrintable(QString::number(timer.elapsed())));
}

void UpdateProofTest::files()
{
    const QString deb = fileName(Package::Deb, Version);
    QCOMPARE(m_proof.files.size(), 2);
    QVERIFY(m_proof.covers(Setup, sha256("setup")));
    QVERIFY(m_proof.covers(deb, sha256("deb")));
    // An old proof beside a new file, a good file under the name of another, and a name that is not in it.
    QVERIFY(!m_proof.covers(Setup, sha256("setup of tomorrow")));
    QVERIFY(!m_proof.covers(Setup, sha256("deb")));
    QVERIFY(!m_proof.covers(deb, sha256("setup")));
    QVERIFY(!m_proof.covers(fileName(Package::Rpm, Version), sha256("rpm")));
    QVERIFY(!m_proof.covers(Setup.toLower(), sha256("setup")));
    // A hash that could not be made.
    QVERIFY(!m_proof.covers(Setup, {}));
    QVERIFY(!m_proof.covers(u"unknown"_s, {}));
    QVERIFY(!m_proof.covers(Setup, sha256("setup").first(31)));
    QVERIFY(!m_proof.covers(Setup, sha256("setup").toHex()));
    Proof doubted = m_proof;
    doubted.doubt = Doubt::Wrong;
    QVERIFY(!doubted.covers(Setup, sha256("setup")));
    QVERIFY(!Proof().covers(Setup, sha256("setup")));
    QVERIFY(!Proof().covers({}, {}));
}

void UpdateProofTest::versions_data()
{
    QTest::addColumn<QString>("version");
    QTest::addColumn<bool>("isOne");
    const auto row = [](const QString& version, bool isOne) { QTest::newRow(qPrintable(version.toHtmlEscaped())) << version << isOne; };
    for (const char* version : { "2.0.9", "2.1.1", "0.0.0", "10.20.30", "999999.999999.999999" }) { row(QString::fromLatin1(version), true); }
    for (const char* version : { "", "2.1", "2", "2.1.0.0", "2.1.00", "02.1.0", "2.1.0-beta", "v2.1.0", "2.1.0 ", " 2.1.0", "2.1.0\n", "2..0", "2.1.0/..", "../2.1.0", "2.1.-1",
                                 "2.1.+0", "2.1.0x", "2.1.0%2e", "2,1,0", "1234567.0.0", "2.1.0@refs", "\n2.1.0" }) { row(QString::fromLatin1(version), false); }
    row(u"2.1.\u0660"_s, false); // A zero in Arabic.
    row(u"\uff12.1.0"_s, false);
    QTest::newRow("a zero byte") << QStringLiteral("2.1.0\0") << false;
    QTest::newRow("a zero byte and more") << QStringLiteral("2.1.0\0.exe") << false;
}

/** The good proof belongs to 2.1.0, and to no other. */
void UpdateProofTest::versions()
{
    QFETCH(QString, version);
    QFETCH(bool, isOne);
    QCOMPARE(isVersion(version), isOne);
    const Proof proof = readProof(m_good, version, m_source);
    QCOMPARE(int(proof.doubt), int(isOne ? Doubt::Wrong : Doubt::Unknown));
    QCOMPARE(proof.reason, isOne ? u"It is for another version, or from another workflow."_s : u"This is no version."_s);
    QCOMPARE(fileName(Package::Archive, version).isEmpty(), !isOne);
    QCOMPARE(addressOf(Setup, version).isEmpty(), !isOne);
    QVERIFY(!isNewer(version, isOne ? version : u"0.0.0"_s));
    QVERIFY(isOne || !isNewer(Version, version));
}

/** Everything but the list of files, with a certificate of the real authority and in the form that GitHub writes. */
void UpdateProofTest::oneOfGitHub()
{
    const QByteArray bundle = read(u"vue-3.5.48.json"_s);
    QVERIFY(!bundle.isEmpty());
    QCOMPARE(readProof(bundle, u"3.5.48"_s, vue()).reason, AllButTheFiles);
    const QByteArray der = QByteArray::fromBase64(QJsonDocument::fromJson(bundle)["verificationMaterial"_L1]["certificate"_L1]["rawBytes"_L1].toString().toLatin1());
    const std::optional<Certificate> certificate = readCertificate(der);
    QVERIFY(certificate);
    QCOMPARE(certificate->from, QDateTime(QDate(2026, 12, 18), QTime(6, 44, 28), QTimeZone::UTC));
    QCOMPARE(certificate->to, certificate->from.addSecs(600));
    const Proof judged = judge(*certificate, u"3.5.48"_s, vue());
    QCOMPARE(int(judged.doubt), int(Doubt::None));
    QCOMPARE(judged.signedAt, certificate->from);
}

void UpdateProofTest::anotherSource_data()
{
    QTest::addColumn<QString>("version");
    QTest::addColumn<Source>("source");
    QTest::addColumn<QString>("reason");
    const auto row = [](const char* what, const QString& reason, auto change, const QString& version = u"3.5.48"_s)
    {
        Source source = vue();
        change(source);
        QTest::newRow(what) << version << source << reason;
    };
    const QString other = u"It is for another version, or from another workflow."_s;
    const QString nobody = u"The certificate comes from nobody that this version knows."_s;
    row("version", other, [](Source&) { }, u"3.5.47"_s);
    row("repository", other, [](Source& s) { s.repository = "vuejs/vue"; });
    row("workflow", other, [](Source& s) { s.workflow = ".github/workflows/ci.yml"; });
    row("environment", u"Nobody has approved it."_s, [](Source& s) { s.environment = "release"; });
    row("number", u"It comes from another repository of the same name."_s, [](Source& s) { s.repositoryId = "137078488"; });
    row("no number", u"This build cannot check updates."_s, [](Source& s) { s.repositoryId = "-"; });
    row("no authority", nobody, [](Source& s) { s.authorities.clear(); });
    row("an authority that is none", nobody, [](Source& s) { s.authorities = { "", "none" }; });
    row("a second authority after ours", AllButTheFiles, [this](Source& s) { s.authorities += m_source.authorities; });
    row("a second authority before ours", AllButTheFiles, [this](Source& s) { s.authorities = m_source.authorities + s.authorities; });
}

void UpdateProofTest::anotherSource()
{
    QFETCH(QString, version);
    QFETCH(Source, source);
    QFETCH(QString, reason);
    QCOMPARE(readProof(read(u"vue-3.5.48.json"_s), version, source).reason, reason);
}

void UpdateProofTest::ourSource()
{
    const Source& ours = Source::ours();
    if (ours.isTest) { QSKIP("A test build"); }
    QVERIFY(ours.mark.isEmpty());
    QCOMPARE(ours.latest.scheme(), u"https"_s);
    QCOMPARE(ours.latest.host(), u"api.github.com"_s);
    QVERIFY(ours.downloads.startsWith("https://github.com/"_L1 + QLatin1StringView(ours.repository) + "/releases/download/"_L1));
    // The name in the certificate is that of the file.
    if (!QFINDTESTDATA("../src/update").isEmpty()) { QVERIFY(QFile::exists(QFINDTESTDATA("../" + QString::fromLatin1(ours.workflow)))); }
    static const QRegularExpression number(uR"(\A(?:-|[1-9][0-9]+)\z)"_s);
    QVERIFY(number.match(QString::fromLatin1(ours.repositoryId)).hasMatch());
    QCOMPARE(canProve(), ours.repositoryId != "-");
    QVERIFY(!ours.authorities.isEmpty());
    for (const QByteArray& authority : ours.authorities)
    {
        const std::optional<Certificate> certificate = readCertificate(authority);
        QVERIFY(certificate && certificate->from.isValid() && certificate->to > certificate->from);
        // May sign certificates, but only for the ends of a chain: that begins 30 06 01 01 ff and sets the length 0.
        const bool isLast = std::ranges::any_of(certificate->extensions, [](const Extension& one) { return one.id == "2.5.29.19" && one.value.toHex() == "30060101ff020100"; });
        QVERIFY(isLast);
    }
}

void UpdateProofTest::namesAndAddresses()
{
    QCOMPARE(fileName(Package::WindowsInstaller, Version), Setup);
    QCOMPARE(fileName(Package::Archive, Version), u"comms-hub-native-2.1.0-linux-x86_64.tar.xz"_s);
    QCOMPARE(fileName(Package::Deb, Version), u"comms-hub-native_2.1.0_amd64.deb"_s);
    QCOMPARE(fileName(Package::Rpm, Version), u"comms-hub-native-2.1.0-1.x86_64.rpm"_s);
    if (!Source::ours().isTest)
    {
        QCOMPARE(addressOf(ProofFile, Version), QUrl(u"https://github.com/ZevosSky/Comms-hub2/releases/download/v2.1.0/proof.json"_s));
    }
    QVERIFY(isNewer(u"2.1.0"_s, u"2.0.9"_s));
    QVERIFY(isNewer(u"2.0.10"_s, u"2.0.9"_s));
    QVERIFY(isNewer(u"10.0.0"_s, u"9.9.9"_s));
    QVERIFY(!isNewer(u"2.0.9"_s, u"2.0.10"_s));
}

/** Nothing that a user, a program of theirs or a server can set reaches the code that decides. */
void UpdateProofTest::nothingFromOutside()
{
    const QString folder = QFINDTESTDATA("../src/update");
    if (folder.isEmpty()) { QSKIP("Without the sources"); }
    static const QRegularExpression outside(uR"(getenv|qEnvironmentVariable|qgetenv|QSettings|QProcess|QNetwork|QFile|QStandardPaths|arguments\(|argv)"_s);
    int files = 0;
    for (const QString& name : QDir(folder).entryList({ u"*.h"_s, u"*.cpp"_s, u"*.inc"_s }, QDir::Files))
    {
        // Other files of the update lie here, too. These are the ones that say what is genuine.
        if (!name.startsWith("Proof"_L1) && !name.startsWith("Source"_L1) && !name.startsWith("Certificate"_L1) && name != "authorities.inc"_L1) { continue; }
        QFile file(folder + u'/' + name);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY2(!outside.match(QString::fromUtf8(file.readAll())).hasMatch(), qPrintable(name));
        ++files;
    }
    QCOMPARE(files, 9);
}

namespace
{

/** 1 to 4 small changes, as a broken line or somebody with patience would make them. */
QByteArray withNoise(QByteArray text, QRandomGenerator& chance)
{
    static const QByteArray pieces[] = { "", "\"", "{", "}", "[", "]", ":", ",", "\\", "\\u0000", "null", "-1", "1e999", QByteArray(1, '\0'), "\xff", "\x30\x82", "\x0c\x84\xff\xff\xff\xff" };
    for (int i = chance.bounded(1, 5); i > 0 && !text.isEmpty(); --i)
    {
        const qsizetype place = chance.bounded(int(text.size()));
        const qsizetype size = qMin<qsizetype>(chance.bounded(1, 40), text.size() - place);
        switch (chance.bounded(6))
        {
        case 0: text[place] = char(text.at(place) ^ (1 << chance.bounded(8))); break;
        case 1: text[place] = char(chance.bounded(256)); break;
        case 2: text.remove(place, size); break;
        case 3: text.insert(place, text.mid(chance.bounded(int(text.size())), size)); break;
        case 4: text.insert(place, pieces[chance.bounded(int(std::size(pieces)))]); break;
        default: text.replace(place, size, text.mid(chance.bounded(int(text.size())), size)); break;
        }
    }
    return text;
}

/** COMMSHUB_NOISE sets how often. The seed is always the same, unless COMMSHUB_SEED says otherwise. */
int rounds() { return qEnvironmentVariableIsSet("COMMSHUB_NOISE") ? qEnvironmentVariableIntValue("COMMSHUB_NOISE") : 1000; }
quint32 seed() { return quint32(qEnvironmentVariableIsSet("COMMSHUB_SEED") ? qEnvironmentVariableIntValue("COMMSHUB_SEED") : 1); }

} // namespace

void UpdateProofTest::noise_data()
{
    QTest::addColumn<QStringList>("where");
    QTest::newRow("bundle") << QStringList();
    QTest::newRow("text") << QStringList { u"dsseEnvelope"_s, u"payload"_s };
    QTest::newRow("certificate") << QStringList { u"verificationMaterial"_s, u"certificate"_s, u"rawBytes"_s };
    QTest::newRow("signature") << QStringList { u"sig"_s };
}

/** Whatever is changed: it is refused, or the change meant nothing and the same files are proven. */
void UpdateProofTest::noise()
{
    QFETCH(QStringList, where);
    QRandomGenerator chance(seed());
    QJsonValue part = QJsonDocument::fromJson(m_good).object();
    if (where == QStringList { u"sig"_s }) { part = part["dsseEnvelope"_L1]["signatures"_L1][0]["sig"_L1]; }
    else { for (const QString& name : where) { part = part[name]; } }
    const QByteArray coded = part.toString().toUtf8();
    int accepted = 0;
    for (int i = 0; i < rounds(); ++i)
    {
        const QByteArray bundle = where.isEmpty() ? withNoise(m_good, chance)
                                                  : QByteArray(m_good).replace(coded, withNoise(QByteArray::fromBase64(coded), chance).toBase64());
        const Proof proof = readProof(bundle, Version, m_source);
        if (proof.doubt != Doubt::None)
        {
            QVERIFY(proof.files.isEmpty() && !proof.reason.isEmpty());
            continue;
        }
        QCOMPARE(proof.files, m_proof.files);
        QCOMPARE(proof.signedAt, m_proof.signedAt);
        accepted += bundle != m_good;
    }
    qInfo("%d of %d changes meant nothing", accepted, rounds());
}

/** What comes after the signature of the authority, with values that no authority would sign. */
void UpdateProofTest::noiseInTheCertificate()
{
    const QByteArray der = QByteArray::fromBase64(QJsonDocument::fromJson(m_good)["verificationMaterial"_L1]["certificate"_L1]["rawBytes"_L1].toString().toLatin1());
    const Certificate good = readCertificate(der).value_or(Certificate());
    QCOMPARE(int(judge(good, Version, m_source).doubt), int(Doubt::None));
    QRandomGenerator chance(seed());
    for (int i = 0; i < rounds(); ++i)
    {
        Certificate changed = good;
        Extension& extension = changed.extensions[chance.bounded(int(changed.extensions.size()))];
        const QByteArray before = extension.value;
        extension.value = withNoise(before, chance);
        const bool isRead = extension.id != "1.3.6.1.4.1.57264.1.20"; // The only one that no rule looks at.
        QCOMPARE(judge(changed, Version, m_source).doubt == Doubt::None, extension.value == before || !isRead);
    }
}

QTEST_GUILESS_MAIN(UpdateProofTest)
#include "tst_update_proof.moc"
