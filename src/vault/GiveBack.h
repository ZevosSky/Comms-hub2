/**
 * @file GiveBack.h
 * @brief Moves all profiles out of the encrypted folder again, to where they lie without a vault. Linux: on Windows SealedProfiles does it.
 *
 * ALL OF THEM OR NONE. Each is copied beside its place first, compared byte by byte, and on the disk. When that has worked for all, the
 * caller writes down that it is decided (VaultFiles::setLeaving). Up to that moment the encrypted ones count, whatever lies here, and
 * whoever is interrupted starts over. From then on the copies count, and finish() gives them their names, if need be at the next start. Only
 * after that may anything encrypted be deleted.
 *
 * WHAT LIES ON THE DISK SAYS WHICH ONES THERE ARE, and not the mount: names are not encrypted. When the helper has gone, the folder that it
 * showed can be empty without any error, and whoever believed that would delete every sign-in. The same for what can't be looked into.
 *
 * Where an older Comms Hub has made a profile of the same name meanwhile, the rule of TakeOver.h says which one counts. The other one goes.
 *
 * Nobody may use a profile from before copyAll() until after finish(). Everything here waits for the disk.
 */
#pragma once

#include "vault/FolderCopy.h"
#include "vault/TakeOver.h"

#include <QString>
#include <QStringList>

#include <functional>

namespace hub
{

class GiveBack
{
public:
    /** For the tests, which end it after each of them. Some come once for each profile. */
    enum class Step { Emptied, Copied, OnDisk, Compared, OldGone, Named, Cleared };

    struct Result
    {
        enum class Outcome { Done, NoRoom, Failed, Stopped };
        Outcome outcome = Outcome::Done;
        QString profile {};                                 ///< Failed: the folder of the one that could not be copied.
        qint64 needed = 0;                                  ///< NoRoom: so much has to be free.
        QString why {};                                     ///< Of the system, in English.
    };

    /** `goOn` is asked again and again. False: stop where you are. */
    GiveBack(const TakeOver::Folders& folders, std::function<bool()> goOn);

    /** 0: there is room enough for all of them. Otherwise so much has to be free. */
    qint64 missing() const;
    Result copyAll();
    /** False: not all of them have got their names. Those that have not are still there, and undo() is right only while everything encrypted is. */
    bool finish();
    bool isToFinish() const;
    /** Deletes the copies that have no name yet. */
    void undo();

    std::function<bool(Step)> reached;                      ///< False: be gone, as if killed.

private:
    using Path = FolderCopy::Path;

    /** Those of `all` that are to be copied. */
    QStringList wanted(const QStringList& all) const;
    bool isShown(const QString& name);
    bool isReached(Step step) const { return !reached || reached(step); }

    const Path m_plain;
    const Path m_shown;
    const Path m_stored;
    const Path m_beside;                                    ///< The copies. In the folder of the profiles, which can be on a disk of its own.
    const std::function<bool()> m_goOn;
    FolderCopy m_copy;
};

} // namespace hub
