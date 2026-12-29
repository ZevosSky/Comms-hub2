/**
 * @file TakeOver.h
 * @brief Moves profiles that lie on the disk in the clear, from before there was a vault, into the encrypted folder. Linux.
 *
 * A FOLDER UNDER ITS OLD NAME COUNTS, so there is nothing to remember. The copy is made under another name, compared byte by byte and
 * on the disk before anything happens to the original. However this ends, the original is there and it starts over, or it is gone
 * and the copy is whole. Nobody may use the app's profile before take() has returned.
 *
 * An older Comms Hub that is used in between knows nothing of the encrypted profile, and makes a new one in the clear. Which of the two
 * holds the sign-ins nobody can say for sure: many pages keep theirs in ways of their own. So the encrypted one stays in use, unless the
 * other was used for more than a week. Whoever had no need to sign in there comes back within days, and until then the sign-ins from before
 * are still good. The one that is not used stays beside it for a while as "<name>.aside".
 *
 * Everything here waits for the disk.
 */
#pragma once

#include "vault/FolderCopy.h"

#include <QString>
#include <QStringList>

#include <filesystem>
#include <functional>

namespace hub
{

class TakeOver
{
public:
    struct Folders
    {
        QString plain;                                      ///< The profiles in the clear, one folder each.
        QString shown;                                      ///< The encrypted ones, as the mount shows them.
        QString stored;                                     ///< The same as they lie on the disk.
    };

    /** For the tests, which end it after each of them. */
    enum class Step { Emptied, Copied, Compared, PutAside, Renamed, Moved, Deleted };

    enum class Outcome
    {
        Done,
        Kept,
        NoRoom,                                             ///< `needed` bytes have to be free.
        Failed,
        Stopped,
    };

    struct Result
    {
        Outcome outcome = Outcome::Done;
        qint64 needed = 0;
        QString why;                                        ///< Of the system, in English.
    };

    /** `goOn` is asked again and again. False: stop where you are. */
    TakeOver(Folders folders, std::function<bool()> goOn);

    /** Profiles in the clear, see profilesIn(). */
    QStringList waiting() const;
    /** Whether take() would let the one in the clear count, and not an encrypted one of the same name. */
    bool wouldCount(const QString& name) const;
    /** Afterwards the profile is encrypted, or it lies in the clear as before and can be used there. Kept: there is an encrypted one that
     *  counts, and the one in the clear, of no use to anybody, could not be put beside it. It is still there. */
    Result take(const QString& name);
    /** Deletes what is left of earlier ones and of profiles that were to be deleted. Only what nobody needs any more. */
    void clearAway();
    /** The user wants everything gone that this profile has kept. `isPlain`: it is in use where it lies in the clear, and that part is
     *  not ours to delete. Otherwise the same holds for the encrypted one. */
    void forget(const QString& name, bool isPlain);
    /** For a start that has to finish that. Quick. */
    void markForDeletion(const QString& name) const;
    /** Whether forget() would find anything. */
    bool hasMore(const QString& name, bool isPlain) const;

    static constexpr int AsideDays = 30;
    /** So long an older Comms Hub has to use its own profile for that one to count. */
    static constexpr int OlderDays = 7;

    using Path = std::filesystem::path;
    /** Whether a profile in the clear takes the place of an encrypted one of the same name. */
    static bool counts(const Path& plain, const Path& encrypted);
    /** Those that hold something, by the name of their folder, and those that can't be looked into: they are none of their own, but whoever does
     *  something with one hears of it. Not those that were to be deleted. `error`: not 0, there may be more. */
    static QStringList profilesIn(const Path& root, int* error = nullptr);

    std::function<bool(Step)> reached;                      ///< False: be gone, as if killed.

private:
    bool isReached(Step step) const { return !reached || reached(step); }
    std::vector<Path> beside(const QString& name) const;

    const Path m_plain;
    const Path m_shown;
    const Path m_stored;
    const std::function<bool()> m_goOn;
    FolderCopy m_copy;
};

} // namespace hub
