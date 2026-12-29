/**
 * @file QtWebEngineEngine.h
 * @brief Engine on Qt WebEngine: one isolated profile per app, created on demand and destroyed when nothing uses it.
 */
#pragma once

#include "engine/Engine.h"

#include <QSemaphore>
#include <QSet>
#include <QThreadPool>
#include <QTimer>

#include <map>
#include <vector>

namespace hub
{

class ProfileHost;

class QtWebEngineEngine final : public Engine
{
    Q_OBJECT
    Q_PROPERTY(int liveProfiles READ liveProfiles) ///< For tests and diagnostics, as is the next one.
    Q_PROPERTY(QString drawing READ drawing)

public:
    QtWebEngineEngine(const QString& profileRoot, const QString& guestScript, bool goesOn);
    ~QtWebEngineEngine() override;

    QString description() const override { return installed(); }
    bool lacksFixes() const override;
    bool canSlowPages() const override { return true; }
    bool reportsOrphanedDownloads() const override { return true; }
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate& delegate) override;
    void releaseProfile(const QString& serviceId) override;
    void deleteProfileData(const QString& serviceId, std::function<void(bool)> done) override;
    void writeSignIns(std::function<void()> done) override;
    QList<qint64> sharedProcessIds() const override;

    int liveProfiles() const;
    QString drawing() const;

private:
    struct Slot
    {
        std::shared_ptr<ProfileHost> host; ///< Pages hold it as well. Empty once released.
        int leaving = 0;                   ///< Pages that went less than LeavingMs ago.
        bool releaseWanted = false;
    };
    using Done = std::function<void(bool)>;

    std::shared_ptr<ProfileHost> hostFor(const QString& id);
    void letGo(const QString& id);
    void pageGone(const QString& id);
    void hostGone(const QString& id);
    void removeFolder(const QString& id);
    void folderRemoved(const QString& id, const QString& grave, bool ok);
    void emptyTrash();
    void waitForPages();

    QString m_root;
    QString m_guestScript;
    const bool m_goesOn;                          ///< See EngineOptions.
    std::map<QString, Slot> m_slots;              ///< Only profiles that are alive or being released.
    QSet<QString> m_seen;                         ///< Ids used since the start. Bounded by the number of apps.
    std::map<QString, std::vector<Done>> m_removals; ///< By id: data to delete once the profile is gone.
    std::map<QString, std::vector<Done>> m_removing; ///< By folder: being deleted right now.
    QSet<QString> m_removed;                      ///< Ids whose folder has been taken away since the start, and that nobody has used again.
    QSemaphore m_quitting;                        ///< Free once the program ends: then nobody waits for late writes.
    QTimer m_trim;                                ///< Runs for a moment after a page has gone.
    QThreadPool m_disk;                           ///< Deletes folders. Its destructor waits for the running job.
};

} // namespace hub
