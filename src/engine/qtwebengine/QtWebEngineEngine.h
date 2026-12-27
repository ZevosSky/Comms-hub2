/**
 * @file QtWebEngineEngine.h
 * @brief Engine on Qt WebEngine: one isolated profile per app, created on demand and destroyed when nothing uses it.
 */
#pragma once

#include "engine/Engine.h"

#include <QSet>
#include <QThreadPool>

#include <map>
#include <vector>

namespace hub
{

class ProfileHost;

class QtWebEngineEngine final : public Engine
{
    Q_OBJECT
    Q_PROPERTY(int liveProfiles READ liveProfiles) ///< For tests and diagnostics.

public:
    QtWebEngineEngine(const QString& profileRoot, const QString& guestScript);
    ~QtWebEngineEngine() override;

    QString description() const override;
    bool reportsOrphanedDownloads() const override { return true; }
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate& delegate) override;
    void releaseProfile(const QString& serviceId) override;
    void deleteProfileData(const QString& serviceId, std::function<void(bool)> done) override;
    QList<qint64> sharedProcessIds() const override;

    int liveProfiles() const;

private:
    struct Slot
    {
        std::weak_ptr<ProfileHost> host; ///< Alive for as long as the engine or any page holds it.
        std::shared_ptr<ProfileHost> kept; ///< The engine's own hold. Empty once released.
        bool releaseWanted = false;
    };
    using Done = std::function<void(bool)>;

    std::shared_ptr<ProfileHost> hostFor(const QString& id);
    void letGo(const QString& id);
    void hostGone(const QString& id);
    void removeFolder(const QString& id);
    void folderRemoved(const QString& id, const QString& grave, bool ok);
    void emptyTrash();

    QString m_root;
    QString m_guestScript;
    std::map<QString, Slot> m_slots;              ///< Only profiles that are alive or being released.
    QSet<QString> m_seen;                         ///< Ids used since the start. Bounded by the number of apps.
    std::map<QString, std::vector<Done>> m_removals; ///< By id: data to delete once the profile is gone.
    std::map<QString, std::vector<Done>> m_removing; ///< By folder: being deleted right now.
    QThreadPool m_disk;                           ///< Deletes folders. Its destructor waits for the running job.
};

} // namespace hub
