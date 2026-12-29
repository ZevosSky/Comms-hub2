/**
 * @file ProofOpenSsl.cpp
 * @brief Certificates and signatures with libcrypto, on Linux.
 */
#include "update/Certificate.h"

#include <QTimeZone>

#include <openssl/ec.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/x509v3.h>

#include <memory>

namespace hub::update
{

namespace
{

template <auto Function> struct Freed { void operator()(auto* pointer) const { Function(pointer); } };
using X509Ptr = std::unique_ptr<X509, Freed<X509_free>>;
using KeyPtr = std::unique_ptr<EVP_PKEY, Freed<EVP_PKEY_free>>;

/** Qt's own https in this thread would take an error that is left behind for one of its own. */
struct NoErrorsLeft { ~NoErrorsLeft() { ERR_clear_error(); } };

const uchar* bytes(const QByteArray& data) { return reinterpret_cast<const uchar*>(data.constData()); }

X509Ptr parse(const QByteArray& der)
{
    const uchar* at = bytes(der);
    return X509Ptr(d2i_X509(nullptr, &at, long(der.size())));
}

/** The DER of a part. The caller's object may be null. */
template <typename Part> QByteArray derOf(const Part* part, int (*write)(const Part*, uchar**))
{
    uchar* text = nullptr;
    const int size = part ? write(part, &text) : -1;
    const QByteArray der(reinterpret_cast<const char*>(text), size > 0 ? size : 0);
    OPENSSL_free(text);
    return der;
}

QByteArray idOf(const ASN1_OBJECT* object)
{
    char id[128];
    const int size = OBJ_obj2txt(id, sizeof id, object, 1);
    return size > 0 && size < int(sizeof id) ? QByteArray(id, size) : QByteArray();
}

QDateTime timeOf(const ASN1_TIME* time)
{
    tm parts {};
    if (!ASN1_TIME_to_tm(time, &parts)) { return {}; }
    return { QDate(parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday), QTime(parts.tm_hour, parts.tm_min, parts.tm_sec), QTimeZone::UTC };
}

} // namespace

bool hasLibrary() { return true; }

std::optional<Certificate> readCertificate(const QByteArray& der)
{
    const NoErrorsLeft clean;
    const X509Ptr x509 = parse(der);
    if (!x509) { return {}; }
    Certificate result;
    result.issuer = derOf(X509_get_issuer_name(x509.get()), i2d_X509_NAME);
    result.subject = derOf(X509_get_subject_name(x509.get()), i2d_X509_NAME);
    result.from = timeOf(X509_get0_notBefore(x509.get()));
    result.to = timeOf(X509_get0_notAfter(x509.get()));

    ASN1_OBJECT* kind = nullptr;
    X509_ALGOR* algorithm = nullptr;
    const uchar* key = nullptr;
    int size = 0;
    if (X509_PUBKEY_get0_param(&kind, &key, &size, &algorithm, X509_get_X509_PUBKEY(x509.get())))
    {
        result.keyKind = idOf(kind);
        result.keyCurve = derOf(algorithm->parameter, i2d_ASN1_TYPE);
        result.key = QByteArray(reinterpret_cast<const char*>(key), size);
    }
    for (int i = 0; i < X509_get_ext_count(x509.get()); ++i)
    {
        X509_EXTENSION* extension = X509_get_ext(x509.get(), i);
        const ASN1_OCTET_STRING* value = X509_EXTENSION_get_data(extension);
        result.extensions.append({ idOf(X509_EXTENSION_get_object(extension)), X509_EXTENSION_get_critical(extension) != 0,
                                   QByteArray(reinterpret_cast<const char*>(ASN1_STRING_get0_data(value)), ASN1_STRING_length(value)) });
    }
    return result;
}

bool hasSigned(const QByteArray& authority, const QByteArray& certificate)
{
    const NoErrorsLeft clean;
    const X509Ptr one = parse(authority);
    const X509Ptr other = parse(certificate);
    EVP_PKEY* key = one ? X509_get0_pubkey(one.get()) : nullptr;
    return key && other && X509_verify(other.get(), key) == 1;
}

bool fits(const QByteArray& key, const QByteArray& hash, const QByteArray& signature)
{
    const NoErrorsLeft clean;
    if (key.size() != 65 || hash.size() != 32 || signature.size() != 64) { return false; }
    // What stands before the 65 bytes of every key on this curve.
    const QByteArray whole = QByteArray::fromHex("3059301306072a8648ce3d020106082a8648ce3d030107034200") + key;
    const uchar* at = bytes(whole);
    const KeyPtr publicKey(d2i_PUBKEY(nullptr, &at, long(whole.size())));

    const std::unique_ptr<ECDSA_SIG, Freed<ECDSA_SIG_free>> numbers(ECDSA_SIG_new());
    BIGNUM* r = BN_bin2bn(bytes(signature), 32, nullptr);
    BIGNUM* s = BN_bin2bn(bytes(signature) + 32, 32, nullptr);
    if (!numbers || !ECDSA_SIG_set0(numbers.get(), r, s))
    {
        BN_free(r);
        BN_free(s);
        return false;
    }
    const QByteArray der = derOf(numbers.get(), i2d_ECDSA_SIG);
    const std::unique_ptr<EVP_PKEY_CTX, Freed<EVP_PKEY_CTX_free>> context(publicKey ? EVP_PKEY_CTX_new(publicKey.get(), nullptr) : nullptr);
    return context && EVP_PKEY_verify_init(context.get()) == 1
        && EVP_PKEY_verify(context.get(), bytes(der), size_t(der.size()), bytes(hash), size_t(hash.size())) == 1;
}

} // namespace hub::update
