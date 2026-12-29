/**
 * @file ProofWindows.cpp
 * @brief Certificates and signatures with Windows' own functions.
 */
#include "update/Certificate.h"

#include <QTimeZone>

#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>

#include <memory>

namespace hub::update
{

namespace
{

struct FreeContext { void operator()(const CERT_CONTEXT* context) const { CertFreeCertificateContext(context); } };
using ContextPtr = std::unique_ptr<const CERT_CONTEXT, FreeContext>;

ContextPtr parse(const QByteArray& der)
{
    return ContextPtr(CertCreateCertificateContext(X509_ASN_ENCODING, reinterpret_cast<const BYTE*>(der.constData()), DWORD(der.size())));
}

QByteArray bytesOf(const CRYPT_DATA_BLOB& blob) { return { reinterpret_cast<const char*>(blob.pbData), qsizetype(blob.cbData) }; }

QDateTime timeOf(const FILETIME& time)
{
    SYSTEMTIME parts {};
    if (!FileTimeToSystemTime(&time, &parts)) { return {}; }
    return { QDate(parts.wYear, parts.wMonth, parts.wDay), QTime(parts.wHour, parts.wMinute, parts.wSecond), QTimeZone::UTC };
}

} // namespace

bool hasLibrary() { return true; }

std::optional<Certificate> readCertificate(const QByteArray& der)
{
    const ContextPtr context = parse(der);
    if (!context) { return {}; }
    const CERT_INFO& info = *context->pCertInfo;
    Certificate result;
    result.issuer = bytesOf(info.Issuer);
    result.subject = bytesOf(info.Subject);
    result.from = timeOf(info.NotBefore);
    result.to = timeOf(info.NotAfter);
    result.keyKind = info.SubjectPublicKeyInfo.Algorithm.pszObjId;
    result.keyCurve = bytesOf(info.SubjectPublicKeyInfo.Algorithm.Parameters);
    const CRYPT_BIT_BLOB& key = info.SubjectPublicKeyInfo.PublicKey;
    result.key = QByteArray(reinterpret_cast<const char*>(key.pbData), qsizetype(key.cbData));
    for (DWORD i = 0; i < info.cExtension; ++i)
    {
        const CERT_EXTENSION& extension = info.rgExtension[i];
        result.extensions.append({ extension.pszObjId, extension.fCritical != FALSE, bytesOf(extension.Value) });
    }
    return result;
}

bool hasSigned(const QByteArray& authority, const QByteArray& certificate)
{
    const ContextPtr one = parse(authority);
    const ContextPtr other = parse(certificate);
    return one && other
        && CryptVerifyCertificateSignatureEx(0, X509_ASN_ENCODING, CRYPT_VERIFY_CERT_SIGN_SUBJECT_CERT, const_cast<CERT_CONTEXT*>(other.get()),
                                             CRYPT_VERIFY_CERT_SIGN_ISSUER_CERT, const_cast<CERT_CONTEXT*>(one.get()), 0, nullptr);
}

bool fits(const QByteArray& key, const QByteArray& hash, const QByteArray& signature)
{
    if (key.size() != 65 || hash.size() != 32 || signature.size() != 64) { return false; }
    const BCRYPT_ECCKEY_BLOB head { BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32 };
    QByteArray blob = QByteArray(reinterpret_cast<const char*>(&head), sizeof head) + key.sliced(1);
    QByteArray digest = hash; // These functions want memory that may be written.
    QByteArray numbers = signature;
    const auto data = [](QByteArray& bytes) { return reinterpret_cast<PUCHAR>(bytes.data()); };

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE publicKey = nullptr;
    // Imports only a point that lies on the curve.
    const bool isRight = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0
        && BCryptImportKeyPair(algorithm, nullptr, BCRYPT_ECCPUBLIC_BLOB, &publicKey, data(blob), ULONG(blob.size()), 0) == 0
        && BCryptVerifySignature(publicKey, nullptr, data(digest), ULONG(digest.size()), data(numbers), ULONG(numbers.size()), 0) == 0;
    if (publicKey) { BCryptDestroyKey(publicKey); }
    if (algorithm) { BCryptCloseAlgorithmProvider(algorithm, 0); }
    return isRight;
}

} // namespace hub::update
