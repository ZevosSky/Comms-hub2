/**
 * @file ProofNone.cpp
 * @brief For a build without libcrypto: nothing is ever proven, so the program only points to the release page.
 */
#include "update/Certificate.h"

namespace hub::update
{

bool hasLibrary() { return false; }
std::optional<Certificate> readCertificate(const QByteArray&) { return {}; }
bool hasSigned(const QByteArray&, const QByteArray&) { return false; }
bool fits(const QByteArray&, const QByteArray&, const QByteArray&) { return false; }

} // namespace hub::update
