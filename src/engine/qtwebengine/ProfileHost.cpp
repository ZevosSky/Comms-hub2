/**
 * @file ProfileHost.cpp
 * @brief Creates and configures a profile, and hands its notifications and downloads to the page they belong to.
 */
#include "engine/qtwebengine/ProfileHost.h"

#include "core/EngineAge.h"
#include "core/Languages.h"
#include "core/UrlPolicy.h"
#include "engine/qtwebengine/LivePage.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QLibraryInfo>
#include <QLocale>
#include <QNetworkCookie>
#include <QRegularExpression>
#include <QWebEngineCookieStore>
#include <QWebEngineDownloadRequest>
#include <QWebEngineNotification>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QWebEngineSettings>
#include <QtWebEngineCore/qtwebenginecoreglobal.h>
#include <QtWebEngineCoreVersion>
#include <algorithm>
#include <limits>
#if QTWEBENGINECORE_VERSION >= QT_VERSION_CHECK(6, 9, 0)
#include <QWebEngineProfileBuilder>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int HttpCacheBytes = 64 * 1024 * 1024; // Per profile, and there is one for nearly every app.
constexpr int MaxOpenNotices = 32;
constexpr int MaxLanguages = 5;
constexpr int DownloadAttempts = 12; // Within the patience.
constexpr int DownloadWaitMs = 15000; // For this long after a click any number of files may come.
constexpr int SignedInMs = 5000;

std::unique_ptr<QWebEngineProfile> createProfile(const QString& name, const QString& folder)
{
    const QString data = folder + "/data"_L1;
    const QString cache = folder + "/cache"_L1;
#if QTWEBENGINECORE_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    QWebEngineProfileBuilder builder;
    builder.setPersistentStoragePath(data);
    builder.setCachePath(cache);
    std::unique_ptr<QWebEngineProfile> profile(builder.createProfile(name));
#else
    auto profile = std::make_unique<QWebEngineProfile>(name);
    profile->setPersistentStoragePath(data);
    profile->setCachePath(cache);
#endif
    return profile;
}

DownloadProblem problemOf(const QWebEngineDownloadRequest& download)
{
    using Request = QWebEngineDownloadRequest;
    constexpr int ShorterThanAnnounced = 38; // Chromium's download_interrupt_reason_values.h. Qt has no name for it.
    switch (static_cast<int>(download.interruptReason()))
    {
    case Request::FileNoSpace: return DownloadProblem::DiskFull;
    case Request::FileFailed:
    case Request::FileAccessDenied: return DownloadProblem::NotWritable;
    case Request::NetworkFailed:
    case Request::NetworkTimeout:
    case Request::NetworkDisconnected:
    case Request::NetworkServerDown:
    case Request::ServerUnreachable:
    case ShorterThanAnnounced: return DownloadProblem::ConnectionLost;
    default: return DownloadProblem::Unknown;
    }
}

/** The user's languages for the spell checker, best first. With the writing as well: some dictionaries have it in their name. */
QStringList userLanguages()
{
    QStringList languages;
    for (const QString& language : QLocale::system().uiLanguages(QLocale::TagSeparator::Dash))
    {
        if (language == "C"_L1 || language.contains("POSIX"_L1) || languages.contains(language)) { continue; }
        languages.append(language);
        if (languages.size() == MaxLanguages) { break; }
    }
    return languages.isEmpty() ? QStringList { u"en-US"_s, u"en"_s } : languages;
}

/** Where Qt WebEngine looks for Hunspell dictionaries (*.bdic). It ships none itself. */
QStringList dictionaryFolders()
{
    // It looks nowhere else once this is set.
    if (const QString chosen = qEnvironmentVariable("QTWEBENGINE_DICTIONARIES_PATH"); !chosen.isEmpty()) { return { chosen }; }
    return { QCoreApplication::applicationDirPath() + "/qtwebengine_dictionaries"_L1,
             QLibraryInfo::path(QLibraryInfo::DataPath) + "/qtwebengine_dictionaries"_L1,
             u"/usr/share/hunspell-bdic"_s }; // Debian's and Ubuntu's own place.
}

void configure(QWebEngineSettings& settings)
{
    using S = QWebEngineSettings;

    // Pages cannot reach the disk, and nothing they get from it could reach the network.
    settings.setAttribute(S::LocalContentCanAccessFileUrls, false);
    settings.setAttribute(S::LocalContentCanAccessRemoteUrls, false);
    settings.setAttribute(S::NavigateOnDropEnabled, false);
    settings.setAttribute(S::AllowRunningInsecureContent, false);
    settings.setAttribute(S::AllowGeolocationOnInsecureOrigins, false);

    // The clipboard is read only after the permission question. While the first is on, a page may write to it at any time, also
    // one that nobody looks at. So it stays off here, and PageView turns it on for a page that was just clicked.
    settings.setAttribute(S::JavascriptCanAccessClipboard, false);
    settings.setAttribute(S::JavascriptCanPaste, false);

    // Private addresses stay out of WebRTC, and no request is made only to report or to guess ahead.
    settings.setAttribute(S::WebRTCPublicInterfacesOnly, true);
    settings.setAttribute(S::HyperlinkAuditingEnabled, false);
    settings.setAttribute(S::DnsPrefetchEnabled, false);
    settings.setAttribute(S::AutoLoadIconsForPage, false);

    // A background page must not pull its window forward or take the keyboard.
    settings.setAttribute(S::AllowWindowActivationFromJavaScript, false);
    settings.setAttribute(S::FocusOnNavigationEnabled, false);

    // Every window.open(), with or without a click, reaches newWindowRequested, where the app decides. With this off
    // the engine would drop some of them unseen, and nothing would open unasked either way.
    settings.setAttribute(S::JavascriptCanOpenWindows, true);

    // The built-in PDF viewer is the only plugin this engine has, and it needs the plugin switch as well as its own.
    settings.setAttribute(S::PluginsEnabled, true);
    settings.setAttribute(S::PdfViewerEnabled, true);

    // Stays off, although desktopMediaRequested is emitted all the same. While it is on, a page that names a source itself
    // (getUserMedia with chromeMediaSourceId "screen:-1:0") gets the whole X11 desktop, and nobody is asked. QtWebView
    // turns it on for the one call that passes on what the user picked.
    settings.setAttribute(S::ScreenCaptureEnabled, false);

    settings.setAttribute(S::FullScreenSupportEnabled, true); // Asks through fullScreenRequested.
    settings.setAttribute(S::PlaybackRequiresUserGesture, false); // Ring tones and message sounds.
    settings.setAttribute(S::ErrorPageEnabled, false);        // The app shows its own message.

    // Other schemes (mailto:) must come to LivePage's navigation check, which refuses every one of them and tells the
    // app. "Disallow" would drop them unseen. Accepting one there would make the engine open it by itself.
    settings.setUnknownUrlSchemePolicy(S::AllowAllUnknownUrlSchemes);
}

} // namespace

QStringList dictionariesFor(const QStringList& languages, const QStringList& folders)
{
    // Languages are named "en-US", the files of most distributions "en_US". The engine wants the name of the file.
    QHash<QString, QString> installed;
    for (const QString& folder : folders)
    {
        for (const QFileInfo& file : QDir(folder).entryInfoList({ u"*.bdic"_s }, QDir::Files))
        {
            const QString name = file.completeBaseName();
            installed.insert(QString(name).replace(u'_', u'-'), name);
        }
    }
    QStringList wanted;
    for (const QString& language : languages)
    {
        if (const QString name = installed.value(language); !name.isEmpty() && !wanted.contains(name)) { wanted.append(name); }
    }
    return wanted;
}

std::shared_ptr<ProfileHost> ProfileHost::open(const QString& name, const QString& folder, const QString& guestScript, bool freshStart)
{
    std::unique_ptr<QWebEngineProfile> profile = createProfile(name, folder);
    return profile ? std::shared_ptr<ProfileHost>(new ProfileHost(std::move(profile), guestScript, freshStart)) : nullptr;
}

ProfileHost::ProfileHost(std::unique_ptr<QWebEngineProfile> profile, const QString& guestScript, bool freshStart)
    : m_profile(std::move(profile)), m_notices(std::make_unique<QObject>())
{
    m_profile->setPersistentPermissionsPolicy(QWebEngineProfile::PersistentPermissionsPolicy::AskEveryTime);
    m_profile->setHttpCacheType(QWebEngineProfile::DiskHttpCache);
    m_profile->setHttpCacheMaximumSize(HttpCacheBytes);
    m_profile->setPushServiceEnabled(false);
    // For navigator.languages the engine takes the numbers out again.
    m_profile->setHttpAcceptLanguage(acceptLanguage(languagesForSites(QLocale::system().uiLanguages(QLocale::TagSeparator::Dash))));

    // An app that sleeps loses its profile object, and with it cookies that live only in memory: the user would have to
    // sign in again. So they go to disk, and are dropped when Comms Hub starts, which is when a browser would.
    m_profile->setPersistentCookiesPolicy(QWebEngineProfile::ForcePersistentCookies);
    if (freshStart) { m_profile->cookieStore()->deleteSessionCookies(); }

    static const QRegularExpression engineToken(u"\\s*\\bQtWebEngine/\\S+"_s);
    m_defaultUserAgent = m_profile->httpUserAgent().remove(engineToken).simplified();
    m_profile->setHttpUserAgent(m_defaultUserAgent);

    if (const QStringList dictionaries = dictionariesFor(userLanguages(), dictionaryFolders()); !dictionaries.isEmpty())
    {
        m_profile->setSpellCheckLanguages(dictionaries);
        m_profile->setSpellCheckEnabled(true);
    }

    configure(*m_profile->settings());

    QWebEngineScript script;
    script.setName(u"comms-hub-guest"_s);
    script.setSourceCode(guestScript);
    script.setInjectionPoint(QWebEngineScript::DocumentCreation);
    script.setWorldId(QWebEngineScript::MainWorld); // It has to see the page's own media calls.
    script.setRunsOnSubFrames(true);
    m_profile->scripts()->insert(script);

    m_profile->setNotificationPresenter([self = QPointer<ProfileHost>(this)](std::unique_ptr<QWebEngineNotification> notification)
    {
        if (self) { self->showNotification(std::move(notification)); }
    });
    connect(m_profile.get(), &QWebEngineProfile::downloadRequested, this, &ProfileHost::startDownload);

    m_signIn.setSingleShot(true);
    m_signIn.setInterval(SignedInMs);
    connect(&m_signIn, &QTimer::timeout, this, &ProfileHost::writeCookies);
}

ProfileHost::~ProfileHost()
{
    disconnect(m_profile.get(), nullptr, this, nullptr);
    cancelDownloads();
}

void ProfileHost::setUserAgent(const Service& service)
{
    const QString wanted = userAgentFor(service, m_defaultUserAgent, QString::fromLatin1(qWebEngineChromiumSecurityPatchVersion()));
    // The client hints (Sec-CH-UA) go on naming Chromium and its own version. QWebEngineClientHints has a switch for them, but it does nothing
    // in Qt WebEngine 6.12, so a user agent of another browser is only half a disguise.
    if (wanted != m_profile->httpUserAgent()) { m_profile->setHttpUserAgent(wanted); }
}

/**
 * Chromium takes half a minute to write a new cookie. It writes all of them at once after it was told to delete one, also when
 * there was none to delete. No address ends in "invalid".
 */
void ProfileHost::writeCookies()
{
    QNetworkCookie none("none");
    none.setDomain(u"nothing.comms-hub.invalid"_s);
    none.setPath(u"/"_s);
    m_profile->cookieStore()->deleteCookie(none, QUrl(u"https://nothing.comms-hub.invalid/"_s));
}

void ProfileHost::signInLeft()
{
    m_signIn.start();
}

void ProfileHost::removePage(LivePage& page)
{
    m_pages.removeOne(&page);
    // Without a page nobody could follow a click.
    if (m_pages.isEmpty()) { m_notices = std::make_unique<QObject>(); }
}

LivePage* ProfileHost::pageShowing(const QUrl& origin) const
{
    const QString wanted = url::originOf(origin);
    if (wanted.isEmpty()) { return nullptr; }
    for (LivePage* page : m_pages)
    {
        if (url::originOf(page->currentUrl()) == wanted) { return page; }
    }
    return nullptr;
}

void ProfileHost::showNotification(std::unique_ptr<QWebEngineNotification> notification)
{
    // Only the site a page of this app shows may notify, not a third-party frame inside it. Its service worker counts.
    const QPointer<LivePage> page = pageShowing(notification->origin());
    if (!page || !page->delegate())
    {
        notification->close();
        return;
    }

    QObjectList known = m_notices->children();
    for (QObject* child : std::as_const(known))
    {
        auto* earlier = qobject_cast<QWebEngineNotification*>(child);
        const bool replaced = earlier && !earlier->tag().isEmpty() && notification->matches(earlier);
        if (replaced || m_notices->children().size() >= MaxOpenNotices)
        {
            child->disconnect(this);
            if (earlier) { earlier->close(); }
            delete child;
        }
    }

    const QPointer<QWebEngineNotification> open = notification.release();
    open->setParent(m_notices.get());
    connect(open, &QWebEngineNotification::closed, this, [open] { if (open) { open->deleteLater(); } });

    WebNotification shown;
    shown.title = open->title();
    shown.body = open->message();
    shown.tag = open->tag();
    shown.origin = open->origin();
    shown.click = [open, page] { if (open && page && page->delegate()) { open->click(); } };
    shown.close = [open, page] { if (open && page && page->delegate()) { open->close(); } };

    const LivePage::Busy busy(*page);
    open->show(); // The page's "show" event.
    page->delegate()->notification(*page->webView(), std::move(shown));
}

void ProfileHost::startDownload(QWebEngineDownloadRequest* download)
{
    // A download that is not accepted by the end of this function is cancelled and deleted by the engine.
    LivePage* page = nullptr;
    for (LivePage* candidate : std::as_const(m_pages))
    {
        if (candidate->isPage(download->page())) { page = candidate; }
    }
    if (!page && !m_pages.isEmpty()) { page = m_pages.constFirst(); }
    if (!page || !page->delegate() || download->isSavePageDownload()) { return; }

    // The delegate may show a dialog. Meanwhile the page can close; Busy keeps it, and so this profile, until the end.
    const LivePage::Busy busy(*page);
    const QPointer<QWebEngineDownloadRequest> guard(download);
    const QString name = url::safeFileName(download->suggestedFileName());
    // Each file after a click, and each click since the last file: some servers need minutes to pack one. A window that was
    // opened for the download has seen no click itself, so any page of the app counts.
    const qint64 since = m_lastDownload.isValid() ? m_lastDownload.elapsed() : 0;
    const int reach = static_cast<int>(std::clamp<qint64>(since, DownloadWaitMs, std::numeric_limits<int>::max()));
    m_lastDownload.start();
    const bool isUnasked = std::ranges::none_of(m_pages, [reach](LivePage* one) { return one->view().wasUsedWithin(reach); });
    const DownloadOrigin from { download->url(), isUnasked,
        [self = QPointer<ProfileHost>(this), asker = QPointer<LivePage>(page), url = download->url(), name]
        {
            if (LivePage* const one = asker || !self ? asker.data() : self->m_pages.value(0)) { one->page().download(url, name); }
        } };
    const QString path = page->delegate()->downloadPath(*page->webView(), name, from);
    if (!guard) { return; }
    if (path.isEmpty() || !page->webView())
    {
        download->cancel();
        return;
    }

    const QFileInfo target(path);
    download->setDownloadDirectory(target.absolutePath());
    download->setDownloadFileName(target.fileName());

    ++m_downloads;
    const QPointer<LivePage> source(page);
    auto* again = new QTimer(download);
    again->setSingleShot(true);
    connect(again, &QTimer::timeout, download, &QWebEngineDownloadRequest::resume);
    connect(download, &QWebEngineDownloadRequest::stateChanged, this,
        [this, guard, source, again, reached = qint64(-1), patience = QDeadlineTimer()](QWebEngineDownloadRequest::DownloadState state) mutable
        {
            if (!guard) { return; }
            switch (state)
            {
            case QWebEngineDownloadRequest::DownloadCompleted: endDownload(guard, source, true); break;
            case QWebEngineDownloadRequest::DownloadCancelled: endDownload(guard, source, false); break;
            case QWebEngineDownloadRequest::DownloadInterrupted:
                // The engine leaves it at that, so what the network has broken off is asked for again. Whatever got further
                // than before starts the waiting over. A full disk or a locked folder is not worth any.
                if (guard->receivedBytes() > reached)
                {
                    reached = guard->receivedBytes();
                    patience.setRemainingTime(downloadPatienceMs);
                }
                if (guard->isFinished() || patience.hasExpired() || problemOf(*guard) != DownloadProblem::ConnectionLost) { endDownload(guard, source, false); }
                else { again->start(downloadPatienceMs / DownloadAttempts); }
                break;
            case QWebEngineDownloadRequest::DownloadRequested:
            case QWebEngineDownloadRequest::DownloadInProgress: again->stop(); break;
            }
        });
    download->accept();
    page->downloadStarted();
}

void ProfileHost::endDownload(QWebEngineDownloadRequest* download, const QPointer<LivePage>& source, bool ok)
{
    // Exactly once: finishing disconnects it. The engine never deletes an accepted request itself.
    download->disconnect(this);
    const QString path = QDir(download->downloadDirectory()).filePath(download->downloadFileName());
    const DownloadProblem problem = problemOf(*download); // Before cancelling, which is a reason of its own.
    if (!ok) { download->cancel(); } // Removes the partial file.
    download->deleteLater();
    --m_downloads;

    // A window opened only for the download may be closed by now: then the app hears it from another page.
    LivePage* page = source && source->delegate() ? source.data() : nullptr;
    if (!page && !m_pages.isEmpty()) { page = m_pages.constFirst(); }
    if (page && page->delegate())
    {
        const LivePage::Busy busy(*page);
        page->delegate()->downloadFinished(*page->webView(), path, ok, problem);
    }
    if (m_downloads == 0) { emit downloadsFinished(); }
}

void ProfileHost::cancelDownloads()
{
    for (QWebEngineDownloadRequest* download : m_profile->findChildren<QWebEngineDownloadRequest*>())
    {
        download->disconnect(this);
        if (!download->isFinished()) { download->cancel(); }
        download->deleteLater();
    }
    m_downloads = 0;
}

} // namespace hub
