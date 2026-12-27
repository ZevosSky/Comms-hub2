/**
 * @file ProfileHost.h
 * @brief One app's isolated browser profile: storage, settings, the guest script, notifications and downloads.
 */
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

#include <memory>

class QWebEngineDownloadRequest;
class QWebEngineNotification;
class QWebEngineProfile;

namespace hub
{

class LivePage;

/**
 * Shared by the engine and by every page that uses the profile, because a page must be gone before its profile.
 * Whoever lets go last destroys it.
 */
class ProfileHost : public QObject
{
    Q_OBJECT

public:
    /** `freshStart`: first use since the app started. Cookies meant for one browser session end there. */
    ProfileHost(const QString& name, const QString& folder, const QString& guestScript, bool freshStart);
    ~ProfileHost() override;

    QWebEngineProfile& profile() { return *m_profile; }
    /** Empty: the engine's own identity, as an ordinary Chromium. */
    void setUserAgent(const QString& userAgent);

    void addPage(LivePage& page) { m_pages.append(&page); }
    void removePage(LivePage& page);
    const QList<LivePage*>& pages() const { return m_pages; }

    bool isDownloading() const { return m_downloads > 0; }
    void cancelDownloads();

signals:
    void downloadsFinished(); ///< The last running download ended.

private:
    void showNotification(std::unique_ptr<QWebEngineNotification> notification);
    void startDownload(QWebEngineDownloadRequest* download);
    void endDownload(QWebEngineDownloadRequest* download, const QPointer<LivePage>& source, bool ok);
    LivePage* pageShowing(const QUrl& origin) const;

    QString m_defaultUserAgent;
    std::unique_ptr<QWebEngineProfile> m_profile;
    std::unique_ptr<QObject> m_notices; ///< Parent of the notifications a click can still reach, oldest first.
    QList<LivePage*> m_pages;           ///< Not owned. Each removes itself.
    int m_downloads = 0;
};

} // namespace hub
