/**
 * @file Proof.cpp
 * @brief Every rule that decides whether an update is genuine. What is not exactly as expected is refused.
 */
#include "update/Proof.h"

#include "update/Certificate.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace hub::update
{

using namespace Qt::StringLiterals;

namespace
{

constexpr qsizetype MaxProofBytes = 256 * 1024; // One of GitHub's has about 12 KB.

Proof unknown(const QString& reason) { return { Doubt::Unknown, reason, {}, {} }; }
Proof wrong(const QString& reason) { return { Doubt::Wrong, reason, {}, {} }; }

/** How many names stand in all objects of this value. */
qsizetype namesIn(const QJsonValue& value)
{
    qsizetype names = 0;
    for (const QJsonValue& part : value.toArray()) { names += namesIn(part); }
    const QJsonObject object = value.toObject();
    for (const QJsonValue& part : object) { names += 1 + namesIn(part); }
    return names;
}

/** Empty also when a name stands twice in one object: Qt would take one of the two, and another program maybe the other. */
QJsonObject objectFrom(const QByteArray& text)
{
    const QJsonObject object = QJsonDocument::fromJson(text).object();
    qsizetype colons = 0;
    bool inside = false; // Of a string.
    for (qsizetype i = 0; i < text.size(); ++i)
    {
        if (text.at(i) == '\\') { ++i; }
        else if (text.at(i) == '"') { inside = !inside; }
        else if (text.at(i) == ':' && !inside) { ++colons; }
    }
    return namesIn(object) == colons ? object : QJsonObject();
}

QByteArray fromBase64(const QJsonValue& value)
{
    const auto result = QByteArray::fromBase64Encoding(value.toString().toUtf8(), QByteArray::AbortOnBase64DecodingErrors);
    return result ? *result : QByteArray();
}

/** Takes a DER value of this kind from the front of `rest`. Its length has to be in the shortest form, and below 64 KB. */
std::optional<QByteArray> take(QByteArray& rest, uchar kind)
{
    const auto at = [&rest](qsizetype i) { return i < rest.size() ? qsizetype(static_cast<uchar>(rest.at(i))) : 0; };
    if (rest.isEmpty() || at(0) != kind) { return {}; }
    qsizetype start = 2;
    qsizetype size = at(1);
    qsizetype least = 0;
    if (size == 0x81) { start = 3; size = at(2); least = 0x80; }
    else if (size == 0x82) { start = 4; size = at(2) << 8 | at(3); least = 0x100; }
    else if (size >= 0x80) { return {}; }
    if (size < least || rest.size() < start + size) { return {}; }
    const QByteArray value = rest.sliced(start, size);
    rest.remove(0, start + size);
    return value;
}

/** The one value of this kind that `der` consists of. */
std::optional<QByteArray> only(QByteArray der, uchar kind)
{
    const std::optional<QByteArray> value = take(der, kind);
    return der.isEmpty() ? value : std::nullopt;
}

constexpr uchar Utf8Text = 0x0c;
constexpr uchar Number = 0x02;
constexpr uchar Sequence = 0x30;
constexpr uchar WebName = 0x86; // In a list of names.

/** The two numbers of an ECDSA signature, 32 bytes each. Nothing when they are not written as DER wants it. */
std::optional<QByteArray> numbersOf(const QByteArray& signature)
{
    std::optional<QByteArray> list = only(signature, Sequence);
    if (!list) { return {}; }
    QByteArray both;
    for (int i = 0; i < 2; ++i)
    {
        std::optional<QByteArray> number = take(*list, Number);
        if (!number || number->isEmpty() || static_cast<uchar>(number->front()) >= 0x80) { return {}; } // Below zero.
        if (number->front() == 0)
        {
            number->remove(0, 1);
            if (number->isEmpty() || static_cast<uchar>(number->front()) < 0x80) { return {}; } // Zero, or a needless zero.
        }
        if (number->size() > 32) { return {}; }
        both += number->rightJustified(32, '\0');
    }
    return list->isEmpty() ? std::optional(both) : std::nullopt;
}

/** Whether one of the authorities that we know has signed the certificate, at a time when it could. */
bool isFromAuthority(const QByteArray& der, const Certificate& certificate, const Source& source)
{
    if (!only(der, Sequence)) { return false; } // Not every library minds something that follows it.
    return std::ranges::any_of(source.authorities, [&](const QByteArray& one)
    {
        const std::optional<Certificate> authority = readCertificate(one);
        return authority && certificate.issuer == authority->subject && certificate.from.isValid()
            && certificate.from >= authority->from && certificate.from <= authority->to && hasSigned(one, der);
    });
}

} // namespace

Proof judge(const Certificate& certificate, const QString& version, const Source& source)
{
    QHash<QByteArray, QByteArray> says;
    for (const Extension& extension : certificate.extensions)
    {
        if (says.contains(extension.id)) { return unknown(u"The certificate says something twice."_s); }
        says.insert(extension.id, extension.value);
        // "Critical" means: whoever does not know this one must not trust the certificate.
        const bool known = extension.id == "2.5.29.15" || extension.id == "2.5.29.17" || extension.id == "2.5.29.37";
        if (extension.critical && !known) { return unknown(u"The certificate has a condition that this version does not know."_s); }
    }
    // For digital signatures only, for code only, and no word about being an authority itself.
    if (says.value("2.5.29.15") != QByteArray::fromHex("03020780") || says.value("2.5.29.37") != QByteArray::fromHex("300a06082b06010505070303")
        || says.contains("2.5.29.19"))
    {
        return unknown(u"The certificate is for another purpose."_s);
    }
    // An elliptic curve, and that is P-256.
    if (certificate.keyKind != "1.2.840.10045.2.1" || certificate.keyCurve != QByteArray::fromHex("06082a8648ce3d030107")
        || certificate.key.size() != 65 || certificate.key.front() != 4)
    {
        return unknown(u"The certificate has a key of another kind."_s);
    }

    const QByteArray place = "https://github.com/" + source.repository;
    const QByteArray tag = "refs/tags/v" + version.toLatin1();
    // Its only name: the workflow, and where that was started. Here the version becomes a part of the proof.
    const std::optional<QByteArray> names = only(says.value("2.5.29.17"), Sequence);
    if (!names) { return unknown(u"The certificate has no name."_s); }
    if (only(*names, WebName) != place + '/' + source.workflow + '@' + tag) { return wrong(u"It is for another version, or from another workflow."_s); }

    // What GitHub has said about the job, see docs/oid-info.md of sigstore/fulcio.
    const QByteArray github = "1.3.6.1.4.1.57264.1.";
    if (only(says.value(github + "23"), Utf8Text) != source.environment) { return wrong(u"Nobody has approved it."_s); }
    const struct { const char* id; QByteArray value; QString reason; } facts[] = {
        { "8", "https://token.actions.githubusercontent.com", u"It does not come from GitHub."_s },
        { "11", "github-hosted", u"It was not made on a machine of GitHub."_s },
        { "12", place, u"It comes from another repository."_s },
        { "15", source.repositoryId, u"It comes from another repository of the same name."_s },
        { "14", tag, u"It was not made from the tag of this version."_s },
    };
    for (const auto& fact : facts)
    {
        const std::optional<QByteArray> found = only(says.value(github + fact.id), Utf8Text);
        if (!found) { return unknown(u"The certificate leaves something out."_s); }
        if (*found != fact.value) { return wrong(fact.reason); }
    }
    return { Doubt::None, {}, certificate.from, {} };
}

Proof readProof(const QByteArray& bundle, const QString& version, const Source& source)
{
    if (!hasLibrary() || source.repositoryId == "-") { return unknown(u"This build cannot check updates."_s); }
    if (!isVersion(version)) { return unknown(u"This is no version."_s); }
    if (bundle.isEmpty()) { return unknown(u"There is no proof."_s); }
    if (bundle.size() > MaxProofBytes) { return unknown(u"The proof is too large."_s); }

    const QJsonObject root = objectFrom(bundle);
    const QByteArray der = fromBase64(root["verificationMaterial"_L1]["certificate"_L1]["rawBytes"_L1]);
    const QJsonObject envelope = root["dsseEnvelope"_L1].toObject();
    const QByteArray payload = fromBase64(envelope["payload"_L1]);
    const QByteArray kind = envelope["payloadType"_L1].toString().toUtf8();
    const QJsonArray signatures = envelope["signatures"_L1].toArray();
    if (!root["mediaType"_L1].toString().startsWith("application/vnd.dev.sigstore.bundle"_L1) || der.isEmpty() || payload.isEmpty()
        || kind != "application/vnd.in-toto+json" || signatures.size() != 1)
    {
        return unknown(u"The proof has a form that this version cannot read."_s);
    }

    const std::optional<Certificate> certificate = readCertificate(der);
    if (!certificate || !isFromAuthority(der, *certificate, source)) { return unknown(u"The certificate comes from nobody that this version knows."_s); }
    Proof proof = judge(*certificate, version, source);
    if (proof.doubt != Doubt::None) { return proof; }

    const std::optional<QByteArray> numbers = numbersOf(fromBase64(signatures.first()["sig"_L1]));
    const QByteArray message = "DSSEv1 " + QByteArray::number(kind.size()) + ' ' + kind + ' ' + QByteArray::number(payload.size()) + ' ' + payload;
    if (!numbers || !fits(certificate->key, QCryptographicHash::hash(message, QCryptographicHash::Sha256), *numbers))
    {
        return wrong(u"The signature does not fit."_s);
    }

    const QJsonObject statement = objectFrom(payload);
    // "Built", and not "looked at" or "tested": GitHub signs such statements, too.
    if (statement["_type"_L1].toString() != "https://in-toto.io/Statement/v1"_L1 || statement["predicateType"_L1].toString() != "https://slsa.dev/provenance/v1"_L1)
    {
        return unknown(u"The proof says something else than who has built it."_s);
    }
    QHash<QString, QByteArray> files;
    for (const QJsonValue& subject : statement["subject"_L1].toArray())
    {
        const QString name = subject["name"_L1].toString();
        const QByteArray text = subject["digest"_L1]["sha256"_L1].toString().toUtf8();
        const QByteArray hash = QByteArray::fromHex(text); // Skips what is no digit, hence the way back.
        if (name.isEmpty() || files.contains(name) || hash.size() != 32 || hash.toHex() != text) { files.clear(); break; }
        files.insert(name, hash);
    }
    if (files.isEmpty()) { return unknown(u"The proof has a list of files that this version cannot read."_s); }
    proof.files = files;
    return proof;
}

bool Proof::covers(const QString& file, const QByteArray& sha256) const
{
    return doubt == Doubt::None && sha256.size() == 32 && files.value(file) == sha256;
}

bool canProve()
{
    return hasLibrary() && Source::ours().repositoryId != "-";
}

} // namespace hub::update
