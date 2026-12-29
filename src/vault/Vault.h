/**
 * @file Vault.h
 * @brief The key to everything that is encrypted, for the thread of the windows: nothing here waits, except the destructor.
 *
 *     Vault vault(VaultPlaces::standard(paths.data));
 *     connect(&vault, &Vault::opened, …);      // vault.answer() says what came of it. Without State::Open or NotYet no engine starts.
 *     vault.open();
 *
 * Only for the copy of the program that holds SingleInstance. Two that make a vault at the same time would lose one of the keys.
 */
#pragma once

#include "vault/VaultKeeper.h"

#include <QObject>
#include <QThreadPool>

#include <atomic>
#include <functional>

namespace hub
{

class Vault final : public QObject
{
    Q_OBJECT

public:
    explicit Vault(VaultPlaces places, QObject* parent = nullptr);
    /** Gives up what is waiting and lets what is being written come to its end: a moment, a second while a passphrase is being
     *  worked on, up to 25 s when the session bus itself hangs. */
    ~Vault() override;

    /** opened() comes in any case, and never before this returns. How long that may take: see VaultKeeper::open(). Later the key
     *  may move by itself, see moved(). */
    void open(const SecretText& passphrase = {});
    void makeNew();                                         ///< Then opened() comes as well.
    /** Then changed() comes. `before`: the passphrase of now, if there is one. */
    void usePassphrase(const SecretText& passphrase, const SecretText& before = {});
    void useThisComputer(const SecretText& before = {});
    void keepInFile(MasterKeys keys);                       ///< See VaultKeeper::keepInFile(). Then kept() comes.
    void dissolve();                                        ///< See VaultKeeper::dissolve(). It has its turn after everything else.

    const VaultAnswer& answer() const { return m_answer; }
    /** For whoever has given them to where they are needed. The rest of the answer stays. */
    void forgetKeys() { m_answer.keys = {}; }

signals:
    void opened();
    void moved();                                           ///< Another place in answer(), for the words.
    void changed(VaultChange result);
    void kept(bool isDone);
    void asking(bool open);                                 ///< The desktop's own window for the keyring has come, or has gone again.

private:
    void run(std::function<void(VaultKeeper&)> work);
    void openWith(std::function<VaultAnswer(VaultKeeper&)> way);
    void setPlace(const VaultAnswer& place);

    VaultPlaces m_places;
    std::atomic<bool> m_stop = false;
    VaultAnswer m_answer;
    QThreadPool m_worker;                                   ///< One thread, so one after the other. Last: it uses the members above.
};

} // namespace hub
