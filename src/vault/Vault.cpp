/**
 * @file Vault.cpp
 * @brief See Vault.h.
 */
#include "vault/Vault.h"

#include <memory>
#include <utility>

namespace hub
{

Vault::Vault(VaultPlaces places, QObject* parent) : QObject(parent), m_places(std::move(places))
{
    m_worker.setMaxThreadCount(1);
    m_places.patience.onQuestion = [this](bool open) { QMetaObject::invokeMethod(this, [this, open] { emit asking(open); }, Qt::QueuedConnection); };
}

Vault::~Vault()
{
    m_stop = true;
    m_worker.clear();
    m_worker.waitForDone();
}

void Vault::run(std::function<void(VaultKeeper&)> work)
{
    m_worker.start([this, work = std::move(work)]
    {
        VaultKeeper keeper(m_places, m_stop);
        work(keeper);
    });
}

void Vault::setPlace(const VaultAnswer& place)
{
    m_answer.place = place.place;
    m_answer.hasNoPassword = place.hasNoPassword;
    m_answer.file = place.file;
}

// What a worker has found out comes to this thread as an event. When this object goes, such an event goes with it, and the keys in it.

void Vault::openWith(std::function<VaultAnswer(VaultKeeper&)> way)
{
    run([this, way = std::move(way)](VaultKeeper& keeper)
    {
        const auto answer = std::make_shared<VaultAnswer>(way(keeper));
        QMetaObject::invokeMethod(this, [this, answer]
        {
            m_answer = std::move(*answer);
            emit opened();
        }, Qt::QueuedConnection);
        if (!keeper.settle()) { return; }
        QMetaObject::invokeMethod(this, [this, place = keeper.place()]
        {
            setPlace(place);
            emit moved();
        }, Qt::QueuedConnection);
    });
}

void Vault::open(const SecretText& passphrase)
{
    openWith([passphrase](VaultKeeper& keeper) { return keeper.open(passphrase); });
}

void Vault::makeNew()
{
    openWith([](VaultKeeper& keeper) { return keeper.makeNew(); });
}

void Vault::keepInFile(MasterKeys keys)
{
    run([this, keys = std::move(keys)](VaultKeeper& keeper)
    {
        const bool isDone = keeper.keepInFile(keys);
        QMetaObject::invokeMethod(this, [this, isDone, place = keeper.place()]
        {
            if (isDone) { setPlace(place); }
            emit kept(isDone);
        }, Qt::QueuedConnection);
    });
}

void Vault::dissolve()
{
    run([](VaultKeeper& keeper) { keeper.dissolve(); });
}

void Vault::usePassphrase(const SecretText& passphrase, const SecretText& before)
{
    run([this, passphrase, before](VaultKeeper& keeper)
    {
        const VaultChange result = keeper.usePassphrase(passphrase, before);
        QMetaObject::invokeMethod(this, [this, result, place = keeper.place()]
        {
            if (result == VaultChange::Done) { setPlace(place); }
            emit changed(result);
        }, Qt::QueuedConnection);
    });
}

void Vault::useThisComputer(const SecretText& before)
{
    run([this, before](VaultKeeper& keeper)
    {
        const VaultChange result = keeper.useThisComputer(before);
        QMetaObject::invokeMethod(this, [this, result, place = keeper.place()]
        {
            if (result == VaultChange::Done) { setPlace(place); }
            emit changed(result);
        }, Qt::QueuedConnection);
    });
}

} // namespace hub
