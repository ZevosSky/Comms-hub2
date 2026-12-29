/**
 * @file VaultKeeper.h
 * @brief Opens the vault, makes one at the first start, and changes the place where its key is kept.
 *
 * EVERYTHING HERE WAITS: for the disk, the keyring, the processor and, when a keyring is locked, for the user. Vault.h does it on
 * a thread of its own.
 *
 * THE KEY IS NEVER IN ONE UNPROVED PLACE. At the first start it goes into a file. If there is a keyring that is open, it goes there
 * as well, but that one is on trial: some keep a secret only in memory, or write it seconds later, and a key that is gone takes
 * every sign-in with it. Once the keyring has been started again and still has the key, "by" becomes "keyring" and the file is
 * deleted. If it has forgotten it, the file stays for good. While there is a trial, the file lies outside of the home folder, so
 * that a backup of that one does not have it.
 *
 * NEVER A SECOND KEY. As long as anything lies in the vault that only its key can open, no new one is made, whatever is missing.
 *
 * NO KEY STAYS BEHIND. A place that could not be reached when its key was to be deleted is noted in vault.json, under "old", and asked again at
 * the next starts. The next vault takes over what the one before has noted.
 */
#pragma once

#include "vault/KeyStore.h"
#include "vault/SecretKey.h"
#include "vault/VaultFile.h"

#include <QJsonArray>
#include <QString>

#include <atomic>
#include <functional>
#include <optional>

namespace hub
{

struct VaultPlaces
{
    QString folder;                                         ///< Of vault.json and everything that is encrypted.
    /** What stands before "<id>.key", see KeyFile. */
    QString keyFile;
    QString trialKeyFile;                                   ///< The same, where there is no better place. Empty: the keeper finds one.
    KeyringPatience patience;
    bool hasKeyring = true;                                 ///< False: none is asked. For the self-test, whose key is worth nothing.
    std::function<void()> reached {};                       ///< For the tests, which end the program wherever this is called on the way out.

    static VaultPlaces standard(const QString& dataFolder);
};

/** Where the key is, for the words. */
enum class KeyPlace
{
    KeyFile,
    KeyFileOnTrial,                                         ///< In a keyring as well. It moves there once that has been started again.
    GnomeKeyring,
    KWallet,
    OtherKeyring,
    Windows,
    Passphrase,
};

struct VaultAnswer
{
    enum class State
    {
        Open,
        /** Nothing is encrypted so far, and there was no place for a key or for vault.json. Go on as before. */
        NotYet,
        NeedsPassphrase,                                    ///< Or the one that was given does not fit.
        /** Something is encrypted and its key is not to be had: `why` says more. Never go on with empty profiles. */
        NoKey,
        /** Something is encrypted, and neither copy of vault.json can be read. The same. */
        Damaged,
    };

    State state = State::NoKey;
    KeyPlace place = KeyPlace::KeyFile;
    KeyAnswer why = KeyAnswer::Here;
    bool hasNoPassword = false;                             ///< The keyring lies on the disk without a password.
    QString file;                                           ///< Of a key in a file.
    bool isNewer = false;                                   ///< It can't be opened because only a later version knows how.
    MasterKeys keys;                                        ///< Only when it is open.
};

/** What came of changing what opens the vault. Whatever it is, the vault opens: with the new one, or as before. */
enum class VaultChange
{
    Done,
    WrongPassphrase,                                        ///< The one of now, that is.
    Failed,                                                 ///< The key of now is not to be had, or the new one could not be kept.
};

class VaultKeeper
{
public:
    /** `stop`: from then on nothing waits for the keyring or the user any longer. */
    VaultKeeper(VaultPlaces places, const std::atomic<bool>& stop);
    ~VaultKeeper();

    /** At the first start up to 3 s for a keyring that does not answer, 9 s for one that falls silent in the middle, and for KWallet
     *  20 s at the very worst. Later: with a key file nothing but the disk, with a keyring up to 20 s until it is there, and for the
     *  user up to 10 minutes. */
    VaultAnswer open(const SecretText& passphrase = {});
    /** The same where the user wants a vault and there is none. What is left of one that was given up goes first, or this is NotYet. */
    VaultAnswer makeNew();

    /** After open(): the trial of a keyring, and clearing away. Asks nobody anything. Up to 20 s when a keyring falls silent. True:
     *  the place has changed, see place(). */
    bool settle();
    /** What is known now, without the keys. */
    VaultAnswer place() const;

    /** Both open the vault once more, with `before` if a passphrase opens it now, and never make a new one. The old key is deleted
     *  from where it was. If a keyring is locked at that moment, settle() does it later. */
    VaultChange usePassphrase(const SecretText& passphrase, const SecretText& before = {});
    VaultChange useThisComputer(const SecretText& before = {});
    /** For a start that is to need nothing but the disk. A keyring may be locked or gone by then, or have been reset while the program was
     *  running. `masters`: from whoever has them, because this does not ask for the key of now. Does nothing for a passphrase. False: all
     *  is as before. */
    bool keepInFile(const MasterKeys& masters);

    /** Once no profile is in it any more (VaultFiles::Leaving::Decided): deletes the vault with its key, wherever that is, and needs no
     *  passphrase for it. True: nothing is left. False: a keyring that has the key does not answer, for example, and it is worth calling
     *  this again at the next start. */
    bool dissolve() { return dissolve(nullptr); }

private:
    /** What is there. Nothing: there is no vault, or none that is worth keeping. */
    std::optional<VaultAnswer> openWhatIsThere(const SecretText& passphrase);
    VaultChange toChange(const std::optional<VaultAnswer>& now) const;
    VaultAnswer make(const QJsonArray& old = {});
    /** `left`: gets the keys that could not be deleted, and the vault goes all the same. */
    bool dissolve(QJsonArray* left);
    bool keepOnThisComputer(const QString& vault, SecretKey& key, QJsonObject& unlock);
    /** `id`: a new one from now on. Empty: the same as before. */
    bool moveTo(const MasterKeys& masters, const SecretKey& key, QJsonObject unlock, const QString& id = {});
    bool isCopy() const;
    bool becomeItsOwn();
    bool settleKeyring();
    bool forgetKey(const QString& id, const QJsonObject& unlock);
    /** Those that could not be deleted. */
    QJsonArray forgetKeys(const QJsonArray& all);
    void forgetOld();
    /** The keys of the vaults before this one, and with `isWithOwn` its own as well. */
    static QJsonArray oldOf(const VaultFile& file, bool isWithOwn);
    KeyAnswer fetch(const VaultFile& file, const SecretText& passphrase, const KeyCheck& fits, SecretKey& key);

    const VaultPlaces m_places;
    const std::atomic<bool>& m_stop;
    const VaultFiles m_files;
    VaultFile m_file;                                       ///< The one that has opened.
    SecretKey m_key;                                        ///< Its key, from open() to the end of settle().
    bool m_isOpen = false;
    bool m_hasNoPassword = false;
};

/** Where putVaultAside() would move it. */
QString asidePlaceFor(const QString& folder);
/** "Start afresh": moves the folder aside, with everything in it. Its key stays where it is. Returns the new place, or an empty text
 *  if it could not be moved. As quick as renaming a folder. */
QString putVaultAside(const QString& folder);

} // namespace hub
