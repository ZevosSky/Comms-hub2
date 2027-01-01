/**
 * @file UpdateInstall.h
 * @brief How a version gets onto this PC. Each kind of copy has its own way, see update::Copy; most have none, and get only a notice.
 */
#pragma once

#include "update/Source.h"

#include <QIODevice>
#include <QString>

#include <atomic>
#include <memory>

namespace hub
{

/** Everything here may be tried again after a failure, and a program that is ended at any moment leaves a whole version behind. */
class UpdateWay
{
public:
    virtual ~UpdateWay() = default;

    virtual update::Package package() const = 0;
    virtual qint64 maxBytes() const = 0;
    /** False: the system asks for a password, so it is done while the user waits, by finish(). */
    virtual bool isByItself() const { return true; }
    /** The version did not start on this PC, or the user has gone back from it. */
    virtual bool refuses(const QString& version) const = 0;
    /** The running version is new itself, and what open() clears away is the only way back from it. So not yet. */
    virtual bool isOnTrial() const { return false; }
    /** The version that is prepared and runs from the next start on, or empty. */
    virtual QString prepared() const = 0;

    /** Opens a file that nobody else can reach and clears away what an earlier attempt has left. An error in one sentence, or empty. */
    virtual QString open(const QString& version, const QByteArray& proof) = 0;
    virtual QIODevice* file() = 0;                          ///< From open() to prepare() or close().
    virtual QString folder() const = 0;                     ///< On the disk where it needs room.
    virtual int room() const { return 3; }                  ///< So many times the file, with the file itself.
    /**
     * On a thread of its own, once everything is written to file(). From here on nobody can exchange the file, and only now its hash is
     * taken. `isWrong` becomes true when it is not `sha256`. Ends early when `stop` is set.
     */
    virtual QString prepare(const QString& version, const QByteArray& sha256, const std::atomic_bool& stop, bool& isWrong) = 0;
    virtual void close() = 0;                               ///< Throws the file away.
    virtual void drop() = 0;                                ///< What is prepared does not count any more.
    /** Only when !isByItself(), on a thread of its own: installs the prepared one. `isCancelled`: the user did not want to in the end. */
    virtual QString finish([[maybe_unused]] const std::atomic_bool& stop, [[maybe_unused]] bool& isCancelled) { return {}; }
    /** On a thread of its own, once this version has shown that it runs: older ones that nobody needs any more go. */
    virtual void tidy() {}
};

/** Null when this copy can only point to the release page. `dataFolder` is the usual one of this user. */
std::unique_ptr<UpdateWay> makeUpdateWay(const QString& dataFolder);

/** SHA-256 of a whole open file, or empty. */
QByteArray hashOf(QIODevice& file, const std::atomic_bool& stop);

} // namespace hub
