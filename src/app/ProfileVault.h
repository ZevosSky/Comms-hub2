/**
 * @file ProfileVault.h
 * @brief Where the browser profiles are: in the encrypted folder, or in the clear as before where that is not possible.
 *
 *     ProfileVault vault(paths.profiles(), VaultPlaces::standard(paths.data), mount);
 *     vault.open();                            // opened() comes in any case. Only with Stage::Ready may there be an engine.
 *     Engine::create({ vault.root(), …, [&](const QString& folder) { return vault.rootOf(folder); } })
 *     vault.takeOver();                        // Profiles from before. No page may open in one of state().waiting until ready() has come.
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
    };

    Stage stage = Stage::Opening;
    Waits waits = Waits::ForKey;
    InClear inClear = InClear::NotHere;
    VaultMount::Problem mountProblem = VaultMount::Problem::None;
    QString mountDetail;                                    ///< Of the system, in English.
    VaultAnswer key;                                        ///< Everything but the keys themselves.

    QStringList waiting;                                    ///< Folders of profiles from before, still to be taken over. Their apps wait.
    /** Those that could not be. They are used as before, and the next start tries again. On Windows: once the app sleeps again. */
    QStringList leftInClear;
    qint64 neededBytes = 0;                                 ///< Not 0: so much has to be free for one of them.
    /** When the last thing that lay in the clear was deleted. Its traces can still be in free parts of the disk. */
    QDateTime clearedAt;
    /** Windows: too large. To wake them would take too long, so they are encrypted only when the program ends. */
    QStringList onlyAtEnd;
    QStringList unreadable;                                 ///< Windows: what is encrypted of these is damaged, or its key is not there.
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
    void ready(const QString& folder);                      ///< This profile may be used now, see rootOf().
    void changed();                                         ///< Something else in state().
    void keyChanged(VaultChange result);
    /** The helper has gone, and with it every file of the browser. Nothing can be saved any more: end, and start again. */
    void stopped();

private:
    QString noKey() const;
    void finish(VaultState::Stage stage, VaultState::InClear inClear);
    void keyCame();
    void makeStore(MasterKeys keys);
    void withoutMount(const VaultMount::Result& result);
    void mounted(const QStringList& waiting, const QStringList& counting);
    void startNext();
    void taken(const QString& folder, int outcome, qint64 needed, const QString& why);

    const QString m_plain;
    const VaultPlaces m_places;
    VaultMount* const m_mount;
    VaultState m_state;
    bool m_mayBegin = true;                                 ///< To encrypt what is not. See leaveForNextTime().
    Vault m_vault;
    SealedProfiles::Times m_times;
    std::function<void(SealedProfile::Step)> m_reached;
    std::unique_ptr<SealedProfiles> m_store;
    QString m_next;
    QString m_running;                                      ///< Being taken over right now.
    std::atomic<bool> m_stop = false;                       ///< The program ends.
    std::atomic<bool> m_skip = false;                       ///< The one that is being taken over is to be forgotten.
    QThreadPool m_worker;                                   ///< One thread. Last: it uses the members above.
};

} // namespace hub
