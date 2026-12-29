/**
 * @file Proof.h
 * @brief Decides whether a file is one that release.yml has built from the tag of a version, with the owner's approval.
 *
 * That is all that an update relies on. https, the release page and SHA256SUMS are not enough: whoever may exchange the files of
 * a release may exchange those as well. When release.yml has built the files, GitHub gives it a certificate for ten minutes that
 * says which repository, workflow, tag and environment is asking, and with that it signs the names and hashes of the files. The
 * result is proof.json, which lies beside them.
 *
 * Not looked at: the public log of all such signatures and its time stamps. They would show a third person a forgery later, and
 * they change their form more often than old programs can follow. So the certificate's ten minutes are not compared with
 * anything: a key stolen out of the running job would work for longer.
 */
#pragma once

#include "update/Source.h"

#include <QDateTime>
#include <QHash>

namespace hub::update
{

enum class Doubt
{
    None,
    Unknown, ///< Missing, unreadable, or signed by an authority that this version does not know: maybe it is only too old.
    Wrong    ///< It is about something else, or has been altered.
};

struct Proof
{
    Doubt doubt = Doubt::Unknown;
    QString reason;                   ///< A short sentence. Empty without a doubt.
    QDateTime signedAt;
    QHash<QString, QByteArray> files; ///< Name -> SHA-256, 32 bytes. Empty unless there is no doubt.

    /** The question to ask before a file is used. `sha256` has 32 bytes, so a hash that could not be made fits nothing. */
    bool covers(const QString& file, const QByteArray& sha256) const;
};

/** Reads proof.json, whoever it comes from. Any thread, no network, a few milliseconds. */
Proof readProof(const QByteArray& bundle, const QString& version, const Source& source = Source::ours());

/** False when this build can prove nothing. Then there is only the release page. */
bool canProve();

} // namespace hub::update
