/**
 * @file VaultMount.h
 * @brief The folder in which the encrypted profiles can be read and written, on Linux: starts the helper that shows it, and ends it.
 *
 * Whoever owns this has to outlive the browser, which writes until QApplication has gone. If the program ends in any other way, the
 * helper notices, waits for the last writes and goes by itself.
 */
#pragma once

#include "vault/SecretKey.h"

#include <QString>

namespace hub
{

class VaultMount
{
public:
    enum class Problem
    {
        None,
        /** comms-hub-vault is not beside the program. */
        NoHelper,
        NoFuse,                                             ///< The system has no /dev/fuse, or not for us. As in most containers.
        NoFusermount,                                       ///< The package fuse3 is missing.
        Refused,                                            ///< `detail` says why, in the words of fusermount3.
        /** The helper of a Comms Hub from before has not ended. */
        InUse,
        BadFolder,
        OldKernel,
        HelperFailed,                                       ///< It has ended, or does not answer.
    };

    struct Result
    {
        Problem problem = Problem::None;
        QString detail;                                     ///< Of the system, in English. Mostly empty.
    };

    VaultMount() = default;
    ~VaultMount();
    VaultMount(const VaultMount&) = delete;
    VaultMount& operator=(const VaultMount&) = delete;

    /** What can be known without trying: for whether it is worth asking for a key. */
    static Result foreseen();
    /** Where to show it, one after the other. Some systems do not let us take a mount away again, for example without /etc/mtab. It then
     *  stays there, dead, until the user logs out, and each start needs a place of its own. `mountInfo`: /proc/self/mountinfo. */
    static QStringList placesFor(const QString& wanted, const QByteArray& mountInfo);
    /** Nobody needs a place for this vault any more. An empty folder stays there after each mount, see mountAt() in the helper. False: something
     *  is still mounted there, by one that was killed and whose helper writes the last of it. */
    static bool removePlaces(const QString& vault);
    /** Shows `<vault>/profiles`, `vault` being the folder of vault.json. Waits: mostly 20 ms, and up to 15 s for a helper from before. */
    Result start(const QString& vault, const MasterKeys& keys);
    /** Nothing in there may be open any more. Files that are go on working, but nothing new can be opened. */
    void end();
    /** After end(). False: it is still busy with something. The next one waits for it. */
    bool waitForEnd(int timeoutMs);

    bool isOpen() const { return m_socket >= 0; }
    /** Whether the folder is still there. Without the helper, or once somebody has taken the mount away, there is a closed one in its place, and
     *  what lies in that could look like nothing at all. For any thread, as long as nobody calls start() or end(). */
    bool isServing() const;
    /** What start() was given. The helper still has it, and Comms Hub itself keeps none. Empty: it does not answer. */
    MasterKeys keys() const;
    const QString& path() const { return m_path; }
    /** Can be read once the helper has ended by itself: see hasEnded(). */
    int socket() const { return m_socket; }
    /** On the thread that calls keys(). What that no longer waited for arrives on the socket as well, and is thrown away. */
    bool hasEnded() const;
    qint64 helper() const { return m_helper; }

private:
    int m_socket = -1;
    qint64 m_helper = 0;
    QString m_path;
};

} // namespace hub
