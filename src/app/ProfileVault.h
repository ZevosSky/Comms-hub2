/**
 * @file ProfileVault.h
 * @brief Where the browser profiles are: in the clear, or in the encrypted folder once the user has asked for that.
 *
 *     ProfileVault vault(paths.profiles(), VaultPlaces::standard(paths.data), mount);
 *     if (vault.isThere()) { vault.open(); }   // opened() comes in any case. Only with Stage::Ready may there be an engine.
 *     Engine::create({ vault.root(), …, [&](const QString& folder) { return vault.rootOf(folder); } })
 *     vault.takeOver();                        // Profiles from before. No page may open in one of state().waiting until ready() has come.
 *
 * ON OR OFF is no line in the settings. There is a vault, or there is none, see VaultFiles::isThere(). Without one everything below costs
 * nothing and does nothing.
 *  - turnOn() makes one. On Linux the profiles move into it at the next start, because the browser is told once where they are.
 *  - turnOff() puts its key into a file on Linux, because a keyring can be locked or reset by the next start, and leaves a note in it. That start
 *    opens it as always, and brings every profile back before there is an engine: GiveBack.h for
 *    Linux, SealedProfiles::giveBack() for Windows. If one of them can't be brought back, all stay encrypted, and state().notGiven says why.
 *    Otherwise a second note says that it is decided, and then the vault and its key are deleted, if need be at a later start.
 *
 * NEVER WITHOUT WHAT IS THERE. Once something is encrypted and can't be opened, the program does not start with empty profiles, whose
 * first sign-in would make a second truth. As long as nothing is, whatever is missing only means: go on in the clear, as before.
 *
 * ON WINDOWS nobody can show Edge an encrypted folder. There each profile is encrypted while its app sleeps and when the program has ended,
 * and lies in the clear while the app is awake. store() does that:
 *
 *     Engine::create({ vault.root(), …, vault.store() })
 *     hub.reset();                             // At "Quit": the engine has to go first.
 *     vault.end(…);
 *
 * Elsewhere nothing is encrypted, and this says at once that all is ready.
 */
#pragma once

#include "ui/HubUi.h"
#include "vault/SealedProfiles.h"
#include "vault/Vault.h"
#include "vault/VaultMount.h"

#include <QDateTime>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QThreadPool>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>

namespace hub
{

/** All there is to know for the words. */
struct VaultState
{
    enum class Stage
    {
        Opening,
        Ready,
        // Something is encrypted and can't be opened. No engine may start:
        NeedsPassphrase,
        NoKey,
        Damaged,
        NoMount,
    };

    /** Ready, but all profiles lie in the clear, and why. */
    enum class InClear
    {
        No,
        Off,                                                ///< Nobody has asked for it.
        NotHere,                                            ///< Not on this system.
        NoMount,
        NoKeyPlace,
        NextTime,                                           ///< See leaveForNextTime().
        WhileAwake,                                         ///< Windows: only those of the apps that are awake, and those named below.
    };

    /** While it is opening: what for. */
    enum class Waits
    {
        ForKey,                                             ///< A moment, or a keyring that is slow to answer.
        ForUser,                                            ///< The desktop asks for the password of the keyring.
        ForMount,                                           ///< A moment, or a Comms Hub from before that is still ending.
        ToGiveBack,                                         ///< Everything is being decrypted.
    };

    /** The user wants no encryption any more, and it could not be done. All is as before. */
    struct NotGiven
    {
        QString folder;                                     ///< Of the profile that can't be decrypted. Empty: that was not the reason.
        qint64 neededBytes = 0;                             ///< Not 0: so much has to be free.
        QString why;                                        ///< Of the system, in English. Mostly empty.
        bool isInUse = false;                               ///< Another program has a file of it open.
    };

    Stage stage = Stage::Opening;
    Waits waits = Waits::ForKey;
    InClear inClear = InClear::NotHere;
    bool isLeaving = false;                                 ///< The next start brings all profiles back.
    bool hasLeft = false;                                   ///< This one has.
    std::optional<NotGiven> notGiven;                       ///< This one has tried.
    VaultMount::Problem mountProblem = VaultMount::Problem::None;
    QString mountDetail;                                    ///< Of the system, in English.
    VaultAnswer key;                                        ///< Everything but the keys themselves.

    QStringList waiting;                                    ///< Folders of profiles from before, still to be taken over. Their apps wait.
    /** Those that could not be. They are used as before, and the next start tries again. On Windows: every ten minutes while the app sleeps, or in a
     *  moment if only somebody else has a file of it open. */
    QStringList leftInClear;
    qint64 neededBytes = 0;                                 ///< Not 0: so much has to be free for one of them.
    /** When the last thing that lay in the clear was deleted. Its traces can still be in free parts of the disk. */
    QDateTime clearedAt;
    /** Windows: too large. To wake them would take too long, so they are encrypted only when the program ends. */
    QStringList onlyAtEnd;
    QStringList unreadable;                                 ///< Windows: what is encrypted of these is damaged, or its key is not there.
    /** Windows: they were to be encrypted when the program ended the last time, and were not. Whichever has been since is not in here any more. */
    QStringList leftAtEnd;
    QStringList elsewhere;                                  ///< Windows: Edge keeps these where nobody expects them, and there they stay in the clear.
};

/** For the words. */
DiskProtection::Obstacle obstacleOf(VaultMount::Problem problem);

class ProfileVault final : public QObject
{
    Q_OBJECT

public:
    /** `plain`: where the profiles are in the clear. `mount` has to outlive QApplication, because the browser writes until then.
     *  Null on Linux: nothing is encrypted. */
    ProfileVault(const QString& plain, VaultPlaces places, VaultMount* mount, QObject* parent = nullptr);
    ~ProfileVault() override;

    /** Whether there is anything to open. As long as there is not, state() is right without open(). One look at the disk. */
    bool isThere() const;
    /** Whether the user can have it on this system at all. */
    bool isPossible() const { return m_state.inClear != VaultState::InClear::NotHere; }
    /** Not while a new version may still have to give way to the one before, see leaveForNextTime(). */
    bool mayChange() const { return m_mayBegin; }
    /** Linux: what would be in the way, as far as that can be known without trying. */
    VaultMount::Result obstacle() const;
    /** Then turnedOn() comes, after some seconds if a keyring is silent. */
    void turnOn();
    /** Then roomFound() comes. */
    void lookForRoom();
    /** Not before mayChange(). Then turnedOff() comes, never before this returns. */
    void turnOff();

    /** How the profile of this app is called in all these lists. */
    static QString folderOf(const QString& serviceId);

    /**
     * Before open(): this version has only just come and may have to give way to the one before. That one may not know what is encrypted,
     * and would ask for every sign-in. So every profile that lies in the clear stays there.
     */
    void leaveForNextTime() { m_mayBegin = false; }
    /** This version stays. On Windows they are encrypted from now on, if some have been before. Otherwise the next start begins with it. */
    void goOn();
    /** For the self-test, and before open(). `reached`: see SealedProfiles. */
    void tryWith(const SealedProfiles::Times& times, std::function<void(SealedProfile::Step)> reached = {})
    {
        m_times = times;
        m_reached = std::move(reached);
    }
    void open(const SecretText& passphrase = {});
    /** Then keyChanged() comes. `before`: the passphrase of now, if there is one. No profile is written again. */
    void usePassphrase(const SecretText& passphrase, const SecretText& before = {});
    void useThisComputer(const SecretText& before = {});
    const VaultState& state() const { return m_state; }
    /** Why there can be no engine, for whoever sits in front of it, below "Comms Hub can't open your apps' data". */
    QString problem() const;
    /** Why there is no mount, as a part of a sentence, for a log. */
    static QString reason(VaultMount::Problem problem, const QString& detail);

    const QString& folder() const { return m_places.folder; } ///< Of everything that is encrypted, with its key.
    /** Linux: root() is what the helper shows, and nobody may make that folder or change its rights. */
    bool isMounted() const { return m_mount && m_state.inClear == VaultState::InClear::No; }
    /** It was, and the helper has gone since: as stopped(), for whoever can't wait for a signal. */
    bool hasStopped() const;
    /** "Start afresh": as putVaultAside(). The next open() makes a new vault, unless this system can't show one, or the user wants none. */
    QString putAside();
    bool isToEncryptAfresh() const;                         ///< Whether that is encrypted again after putAside(). Not if this system can't, or nobody wants it any more.
    QString root() const;
    /** Where this profile is. The same from ready() on until the program ends. */
    QString rootOf(const QString& folder) const;

    /** One after the other, `first` before all others. ready() comes for each of them. */
    void takeOver(const QStringList& first);
    void takeNext(const QString& folder);                   ///< Somebody looks at it.
    /**
     * Before the engine deletes a profile: everything else that is still there of it, wherever it is. `then` runs once, maybe
     * before this returns, and not if this object goes first. Then the next start finishes the job, with the engine's part.
     */
    void forget(const QString& folder, std::function<void()> then);

    /** Belongs to no app. 0: there is none. */
    qint64 helperProcess() const;

    /** For the engine. Null: it has nothing to do with the encryption, or there is none. */
    ProfileStore* store() const { return m_store.get(); }
    /** The user goes on without what is damaged. It is kept. */
    void setAside(const QString& folder);
    /** At "Quit", once the engine has gone. Waits, with an event loop, until everything is encrypted that can be, or until stopEnd(). */
    void end(std::chrono::milliseconds within);
    void stopEnd();

signals:
    void opened();
    /** False: the key could not be kept. True: on Linux the next start begins with it. On Windows store() is there, for the engine. */
    void turnedOn(bool isDone);
    /** True: the next start does it. False: there is nothing more to do, or it did not work and all is as before, see state(). */
    void turnedOff(bool needsStart);
    /** `missing`: so much has to be free, or 0. `damaged`: the profiles that a damaged file is kept of. It goes with the vault. */
    void roomFound(qint64 missing, const QStringList& damaged);
    void ready(const QString& folder);                      ///< This profile may be used now, see rootOf().
    void changed();                                         ///< Something else in state().
    void keyChanged(VaultChange result);
    /** The helper has gone, and with it every file of the browser. Nothing can be saved any more: end, and start again. */
    void stopped();

private:
    QString noKey() const;
    void finish(VaultState::Stage stage, VaultState::InClear inClear);
    void keyCame();
    void begin();
    bool leave();
    bool decide();
    bool giveBack();
    void notGivenBack(const VaultState::NotGiven& why);
    void finishLeaving();
    void left(bool isNews);
    void dissolve();
    SealedProfiles::Places sealedPlaces() const;
    void makeStore(MasterKeys keys);
    void withoutMount(const VaultMount::Result& result);
    void mounted(const QStringList& waiting, const QStringList& counting);
    void startNext();
    void taken(const QString& folder, int outcome, qint64 needed, const QString& why);

    const QString m_plain;
    const VaultPlaces m_places;
    VaultMount* const m_mount;
    VaultState m_state;
    bool m_mayBegin = true;                                 ///< To encrypt what is not, or to stop with it. See leaveForNextTime().
    bool m_isTurningOn = false;
    bool m_isTurningOff = false;
    bool m_isToMake = false;                                ///< See putAside().
    Vault m_vault;
    SealedProfiles::Times m_times;
    std::function<void(SealedProfile::Step)> m_reached;
    std::unique_ptr<SealedProfiles> m_store;
    QString m_next;
    QString m_running;                                      ///< Being taken over right now.
    std::atomic<bool> m_stop = false;                       ///< The program ends.
    std::atomic<bool> m_skip = false;                       ///< The one that is being taken over is to be forgotten.
    QThreadPool m_worker;                                   ///< One thread. Last: they use the members above.
    QThreadPool m_looker;                                   ///< For a look that is not to wait for the profile that is being taken over.
};

} // namespace hub
