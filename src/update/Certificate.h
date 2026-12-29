/**
 * @file Certificate.h
 * @brief What Proof.cpp asks of the system's own library: read a certificate, check a signature. Not for other files.
 *
 * ProofWindows.cpp and ProofOpenSsl.cpp answer it. They judge nothing, so that both systems refuse the same: every rule stands
 * in Proof.cpp. ProofNone.cpp is for a Linux build without the headers of OpenSSL.
 */
#pragma once

#include "update/Proof.h"

#include <optional>

namespace hub::update
{

struct Extension
{
    QByteArray id;                ///< Such as "2.5.29.17".
    bool critical = false;
    QByteArray value;             ///< DER.
};

struct Certificate
{
    QByteArray issuer, subject;   ///< DER.
    QDateTime from, to;           ///< Invalid when unreadable.
    QByteArray keyKind, keyCurve; ///< The algorithm, such as "1.2.840.10045.2.1", and its parameters as DER.
    QByteArray key;               ///< For a curve: 4, x, y.
    QList<Extension> extensions;  ///< As they stand there, one that comes twice included.
};

bool hasLibrary();
/** Nothing when it is no certificate. What follows it may go unnoticed. */
std::optional<Certificate> readCertificate(const QByteArray& der);
/** Whether the key of `authority` has signed `certificate`. Both as DER. Says nothing about names, days and purposes. */
bool hasSigned(const QByteArray& authority, const QByteArray& certificate);
/** ECDSA on the curve P-256. `key` has 65 bytes as above, `hash` 32, and `signature` 64: the two numbers, r and s. */
bool fits(const QByteArray& key, const QByteArray& hash, const QByteArray& signature);

/** Every rule for a certificate whose signature is right. No doubt and no files when it keeps all of them. */
Proof judge(const Certificate& certificate, const QString& version, const Source& source);

} // namespace hub::update
