/**
 * @file check.cpp
 * @brief Asks the program's own code whether users could install the files of a release. For release.yml, before there is one.
 *
 *   update-check <version> <folder>    The folder holds everything that will be in the release, proof.json included.
 *
 * 0: each file that a program would look for is there, and each file is proven. The same questions with something wrong in them
 * have to be refused, or else this check would say nothing.
 */
#include "update/Proof.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>

#include <cstdio>

using namespace hub::update;
using namespace Qt::StringLiterals;

namespace
{

int fail(const QString& text)
{
    std::fprintf(stderr, "%s\n", qPrintable(text));
    return 1;
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray hashOf(const QString& path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file) ? hash.result() : QByteArray();
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3) { return fail(u"update-check <version> <folder>"_s); }
    const QString version = QString::fromLocal8Bit(argv[1]);
    const QDir folder(QString::fromLocal8Bit(argv[2]));
    if (Source::ours().isTest) { return fail(u"This build trusts a key made for tests."_s); }
    if (!canProve()) { return fail(u"This build can prove nothing: no libcrypto, or no number of the repository in Source.cpp."_s); }

    const QByteArray bundle = read(folder.filePath(ProofFile));
    const Proof proof = readProof(bundle, version);
    if (proof.doubt != Doubt::None) { return fail(ProofFile + ": "_L1 + proof.reason); }
    for (const Package package : { Package::WindowsInstaller, Package::Archive, Package::Deb, Package::Rpm })
    {
        const QString name = fileName(package, version);
        if (!folder.exists(name)) { return fail(name + " is missing, and programs will look for it"_L1); }
    }
    int files = 0;
    for (const QString& name : folder.entryList(QDir::Files | QDir::Hidden | QDir::System))
    {
        if (name == ProofFile || name == "SHA256SUMS"_L1) { continue; }
        QByteArray hash = hashOf(folder.filePath(name));
        if (!proof.covers(name, hash)) { return fail(name + " is not proven"_L1); }
        hash[0] = char(hash.at(0) ^ 1);
        if (proof.covers(name, hash)) { return fail(u"A file that was changed counts as proven."_s); }
        ++files;
    }

    for (const QString& other : { u"0.0.1"_s, version + u'0', version + ".0"_L1 })
    {
        if (readProof(bundle, other).doubt == Doubt::None) { return fail("The proof also counts for "_L1 + other); }
    }
    for (const char* part : { "\"payload\":\"", "\"sig\":\"", "\"rawBytes\":\"" })
    {
        QByteArray changed = bundle;
        const qsizetype place = changed.indexOf(part);
        if (place < 0) { return fail(u"GitHub writes the proof in another way than before."_s); }
        char& letter = changed[place + qsizetype(qstrlen(part)) + 60];
        letter = letter == 'A' ? 'B' : 'A';
        if (readProof(changed, version).doubt == Doubt::None) { return fail(u"A proof that was changed still counts."_s); }
    }
    std::printf("%d files of %s are proven, signed at %s\n", files, qPrintable(version), qPrintable(proof.signedAt.toString(Qt::ISODate)));
    return 0;
}
