/**
 * @file ProfileHost.h
 * @brief One app's isolated browser profile: storage, settings, the guest script, notifications and downloads.
 */
#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include <memory>

class QWebEngineDownloadRequest;
class QWebEngineNotification;
class QWebEngineProfile;

namespace hub
{

class LivePage;
struct Service;

/** The names the engine knows the installed dictionaries by, for `languages` in their order. */
QStringList dictionariesFor(const QStringList& languages, const QStringList& folders);

/**
 * Shared by the engine and by every page that uses the profile, because a page must be gone before its profile. The engine
 * is the last to let go.
 */
class ProfileHost : public QObject
{
    Q_OBJECT

public:
    /**
     * `freshStart`: first use since the app started. Cookies meant for one browser session end there. Null when the engine
     * refuses, as it does for a folder that another profile still uses.
     */
    static std::shared_ptr<ProfileHost> open(const QString& name, const QString& folder, const QString& guestScript, bool freshStart);
    ~ProfileHost() override;

    QWebEngineProfile& profile() { return *m_profile; }
    /** For one of the apps that use this profile, before it gets a page. See userAgentFor(). */
    void setUserAgent(const Service& service);

    void writeCookies();
    void signInLeft(); ///< A page has left a sign-in page: written once, a little later.

    void addPage(LivePage& page) { m_pages.append(&page); }
    void removePage(LivePage& page);
    const QList<LivePage*>& pages() const { return m_pages; }

    bool isDownloading() const { return m_downloads > 0; }
    /** How long a download whose line was cut may stand still. Wi-Fi takes its time after the lid was opened. Shorter in tests. */
    static inline int downloadPatienceMs = 60000;
    void cancelDownloads();

    /** A page that is being printed keeps this profile until that is done, also when its window has closed. */
    bool isPrinting() const { return m_prints > 0; }
    void printStarted() { ++m_prints; }
    void printEnded() { --m_prints; }

signals:
    void downloadsFinished(); ///< The last running download ended.
    void pageGone();          ///< One of the pages lets go of this profile. Emitted by the page.

private:
    ProfileHost(std::unique_ptr<QWebEngineProfile> profile, const QString& guestScript, bool freshStart);

    void showNotification(std::unique_ptr<QWebEngineNotification> notification);
    void startDownload(QWebEngineDownloadRequest* download);
    void endDownload(QWebEngineDownloadRequest* download, const QPointer<LivePage>& source, bool ok);
    LivePage* pageShowing(const QUrl& origin) const;

    QString m_defaultUserAgent;         ///< The engine's own identity, as an ordinary Chromium.
    std::unique_ptr<QWebEngineProfile> m_profile;
    std::unique_ptr<QObject> m_notices; ///< Parent of the notifications a click can still reach, oldest first.
    QList<LivePage*> m_pages;           ///< Not owned. Each removes itself.
    QTimer m_signIn;
    int m_downloads = 0;
    QElapsedTimer m_lastDownload;       ///< Since the last one began, or tried to.
    int m_prints = 0;
};

} // namespace hub
