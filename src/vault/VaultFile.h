/**
 * @file VaultFile.h
 * @brief vault.json: the master keys, encrypted with a key that is kept somewhere else, and where that is.
 *
 *     { "version": 1, "id": "<32 letters>", "folder": { "path": "…", "number": "…" }, "unlock": { "by": "file", … },
 *       "keys": [ { "id": 1, "nonce": "…", "wrapped": "…" } ] }
 *
 * THE KEY CHECK. Each master key is sealed (AES-256-GCM), so a key that does not fit is noticed here and never gets as far as
 * opening a folder. Chromium takes what it reads with a wrong key for damaged, and empties the profile.
 *
 * TWO COPIES, vault.json and vault.good.json, both the same. They are written one after the other, so one of them is whole at any
 * time. In between they differ, and then both still open: the place of the old key is given up only after both are written.
 *
 * Whoever calls this waits for the disk. Only the copy of the program that holds SingleInstance may do that.
 */
#pragma once

#include "vault/SecretKey.h"

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <functional>
#include <optional>

namespace hub
{

struct VaultFile
{
    struct Wrapped
    {
        quint32 id = 0;
        QByteArray nonce;
        QByteArray key;                                     ///< Encrypted, with the tag behind it.
        bool operator==(const Wrapped&) const = default;
    };

    QString id;                                             ///< Tells this vault from every other one. 32 of 0-9 and a-f.
    /** Where the vault was when it got its id. Somewhere else and another one: somebody has copied the whole folder. */
    QJsonObject folder;
    QJsonObject unlock;                                     ///< "by" and what that place needs, see KeyStore.h.
    QList<Wrapped> keys;

    bool operator==(const VaultFile&) const = default;
    QString by() const;

    /** Nothing is taken from a file that is not right in every part. */
    static std::optional<VaultFile> fromJson(const QByteArray& json);
    QByteArray toJson() const;

    static QString newId();                                 ///< Empty: there were no random numbers to be had.
    static bool isId(const QString& text);
    /** Whenever `unlock` gets another "by", too: that is sealed with them. */
    bool wrap(const MasterKeys& masters, const SecretKey& with);
    /** Not set: this is not the key, or somebody has changed the file. All of them or none. */
    std::optional<MasterKeys> unwrap(const SecretKey& with) const;
};

/** The two copies in the vault's folder. */
class VaultFiles
{
public:
    /** `reached`: for the tests, which end the program wherever it is called. */
    explicit VaultFiles(QString folder, std::function<void()> reached = {});

    /** Those that can be read, vault.json first, and once if they are the same. */
    QList<VaultFile> read() const;
    /** Whether both are there and the same. */
    bool areEqual() const;
    /** Whether one of them comes from a later version, and says so. */
    bool isNewer() const;
    /** Both, and each is read again and opened before the next one is touched. False: what was there still opens with the old key,
     *  and with the new one, too, if one of them has been written. So neither may be given up. */
    bool write(const VaultFile& file, const SecretKey& with) const;
    /** Whether anything lies in the folder that only the master key can open. Then there is never a new key. Also true when the
     *  folder can't be looked at, or holds something that this version does not know. */
    bool hasData() const;

    /**
     * THIS IS THE SWITCH. The profiles are encrypted when there is a vault, and no line in the settings says so a second time: that could be
     * lost, or come from another copy. Without the folder it costs one look at the disk.
     */
    bool isThere() const;
    /** How far the user's wish to have no vault any more has come. */
    enum class Leaving
    {
        No,
        Wanted,                                             ///< The next start brings all profiles back. Until then everything is as before.
        Decided,                                            ///< All of them are back and count. What is still here is only to be deleted.
    };
    Leaving leaving() const;
    bool setLeaving(Leaving now) const;                     ///< True: it is on the disk.
    qint64 leavingFor() const;                              ///< How many days ago that was Decided.
    /** Everything but vault.json, its copy and what leaving() needs. Only once that is Decided. False: something is still there. */
    bool clear() const;
    /** And then the rest. False: something is still there. */
    bool remove() const;
    /** For a vault that could not be made: nothing of it stays. Does nothing where anything is encrypted. */
    void removeEmpty() const;
    /** Without a vault: what is left of one, because somebody has ended the program right then. */
    void removeRemains() const;

private:
    QString path(bool good) const;
    QString path(Leaving mark) const;
    std::optional<VaultFile> read(bool good) const;

    void step() const { if (m_reached) { m_reached(); } }

    QString m_folder;
    std::function<void()> m_reached;
};

} // namespace hub
