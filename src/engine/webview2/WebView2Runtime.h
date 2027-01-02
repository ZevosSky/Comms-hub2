/**
 * @file WebView2Runtime.h
 * @brief The browser environment of this process: finds the installed runtime, creates the environment, opens
 *        controllers in named profiles, closes them, moves to a new version when Edge was updated, and knows which
 *        process serves which page.
 */
#pragma once

#include "engine/common/BrowserLife.h"
#include "engine/common/ProfileKeeper.h"
#include "engine/webview2/ComSupport.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace hub::webview2
{

/** Entry points of WebView2Loader.dll, taken from the copy beside this code and from nowhere else. */
struct LoaderApi
{
    decltype(&CreateCoreWebView2EnvironmentWithOptions) createEnvironment = nullptr;
    decltype(&GetAvailableCoreWebView2BrowserVersionString) availableVersion = nullptr;
};
std::optional<LoaderApi> loadLoader(QString* error);

/** Plain words for the errors a person can do something about; the hexadecimal code for the rest. */
QString describeError(HRESULT result);

/**
 * Whether Edge refuses because the browser of another program has the data folder. Ours has it for itself alone: otherwise any
 * program of the user could open the folder as well, and would simply be given the cookies. After a crash that browser is mostly
 * our own from before, which takes a moment to end. So whoever hears this asks again, every FolderAgainMs until folderPatienceMs().
 */
bool isFolderTaken(HRESULT result);
constexpr int FolderAgainMs = 250;

/** Of the self-test: another program that would like to have what is in the folder. It shares, and it asks only once. */
enum class Guest { No, Yes };

/** For every browser from now on, see GraphicsCard.h. All that share a data folder have to be told the same, or Edge refuses. */
void drawWithoutGraphicsCard(bool isWithout);
bool drawsWithoutGraphicsCard();

/** Joins the GUI thread's single-threaded apartment for as long as COM objects are held. */
class ComApartment
{
public:
    ComApartment() : m_result(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
    ~ComApartment()
    {
        if (SUCCEEDED(m_result)) { CoUninitialize(); }
    }
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;
    HRESULT result() const noexcept { return m_result; }

private:
    const HRESULT m_result;
};

class Closing;

/**
 * One browser environment. Everything with a page in it holds it, so an environment that only the Runtime still holds is
 * not in use. It stays on the version of Edge it was made with.
 */
struct Browser
{
    ComPtr<ICoreWebView2Environment10> environment;
    BrowserLife life;      ///< Of its process. The data folder is free for another version only when that has ended.
    UINT32 ended = 0;      ///< The last one that has,
    bool hasBroken = false; ///< and whether it did so by itself. Edge says that it did when the exit code is not 0.
    UINT32 told = 0;       ///< The last one that the log has a line of, see Runtime::tellThatItBroke().
    bool outdated = false; ///< Edge has installed a newer version since.
    Subscriptions events;
};

class Runtime final : public QObject
{
    Q_OBJECT

public:
    using Opened = std::function<void(HRESULT result, ICoreWebView2Controller* controller)>;

    Runtime(LoaderApi loader, QString userDataFolder, ProfileStore* store = nullptr, Guest guest = Guest::No, bool beginsNewLogs = true);
    ~Runtime() override;

    void keepWith(ProfileStore& store);        ///< See Engine::keepWith().
    HRESULT apartmentResult() const noexcept { return m_apartment.result(); }

    /** Starts creating the environment unless one exists or is on its way. Answers with one of the two signals. */
    void requestEnvironment();
    bool hasEnvironment() const noexcept { return static_cast<bool>(m_browser); }
    std::shared_ptr<Browser> browser() const noexcept { return m_browser; } ///< The one for new pages, or null.
    QString version() const { return m_version; }
    int folderPatienceMs() const noexcept { return m_guest == Guest::Yes ? 0 : 15'000; }

    /** Forgets an environment whose browser process died, unless it was replaced already: every page of a dead browser
     *  process reports it, and only the first report may count. */
    void discardEnvironment(const std::shared_ptr<Browser>& broken);
    /** Something did not work in it. Forgets it too, unless other pages live in it: theirs clearly works. */
    void discardUnusedEnvironment();

    bool isOutdated() const noexcept { return m_browser && m_browser->outdated; }
    /** Leaves the environment for the newest version of Edge. The next one comes when the old browser process has ended, not
     *  before: two versions cannot share the data folder. Every page in the old one has to be closed. */
    void leaveBrowser();

    /**
     * Opens a hidden controller in the named profile, parented to the parking window, once that is safe for the sign-ins
     * in it: see ProfileKeeper. `opened` runs once, later, unless closeSoon() comes first. The number names the request
     * and then the controller.
     */
    quint64 open(const std::shared_ptr<Browser>& browser, const QString& profile, ProfileKeeper::Purpose purpose, Opened opened);

    /** A hidden window that holds controllers while they have no visible home. */
    HWND parkingWindow() const noexcept { return m_parking; }

    /**
     * Nobody uses it from now on. The controller is closed on the next turn of the event loop at the earliest. Not at once,
     * because a view is often destroyed inside one of its own events, where Edge waits for us and refuses calls that must
     * leave the process. 0 is nothing.
     */
    void closeSoon(quint64 opened, ProfileKeeper::End end = ProfileKeeper::End::Closed);

    ProfileKeeper& profiles() noexcept { return *m_profiles; }

    /** Processes from the last snapshot. Asking starts a new one when it is old; nothing ever waits for it. */
    QList<qint64> rendererProcesses(quint32 mainFrameId);
    QList<qint64> sharedProcesses();

signals:
    void environmentReady();
    void environmentFailed(const QString& message, bool isFolderTaken);
    void outdated(); ///< A newer Edge is installed while pages are open in the old one.

private:
    /** Fails instead of falling back to Edge's default profile, which every app would then share. */
    HRESULT createController(Browser& browser, const QString& profile, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* completed);
    void askForEnvironment();
    LastBrowser lastBrowser() const;
    void beforeABrowserStarts() const;
    void onEnvironment(HRESULT result, ICoreWebView2Environment* environment);
    void onNewVersion(Browser& browser);
    void onProcessEnded(Browser& browser);
    void tellThatItBroke(Browser& browser, UINT32 process) const;
    void finishLeaving();
    void forgetEnvironment();
    void refused(HRESULT result);
    void fail(const QString& message, bool folderIsTaken = false);
    void closeRetired();
    CookieFile look(const QString& profile) const;
    void refreshProcesses();
    void onProcesses(HRESULT result, ICoreWebView2ProcessExtendedInfoCollection* processes);

    // Order matters: the apartment is left last, after every COM reference below has been released.
    const ComApartment m_apartment;
    const LoaderApi m_loader;
    const QString m_userDataFolder;
    ProfileStore* m_store;                     ///< Null: the profiles stay as they are.
    const Guest m_guest;
    const bool m_beginsNewLogs;                ///< See EngineOptions.
    HWND m_parking = nullptr;
    std::shared_ptr<Browser> m_browser;
    std::shared_ptr<Browser> m_leaving; ///< Its process is still ending. Meanwhile there is no m_browser.
    QTimer m_leaveTimeout;
    QString m_version;
    bool m_starting = false;
    QElapsedTimer m_startedAt;
    QTimer m_askAgain;
    std::unique_ptr<Closing> m_closing;        ///< Outlives the pages of m_profiles.
    std::unique_ptr<ProfileKeeper> m_profiles;
    std::vector<std::pair<quint64, ProfileKeeper::End>> m_retired;
    QHash<QString, QString> m_folders;         ///< Of the profiles, as Edge names them. Those that were open in this run.

    QHash<quint32, QList<qint64>> m_renderers; ///< Main frame id -> processes. Replaced as a whole.
    QList<qint64> m_shared;
    QElapsedTimer m_processesAsked;
    bool m_processesPending = false;

    CallbackScope m_scope; ///< Last, so it is cancelled before anything a callback touches goes away.
};

} // namespace hub::webview2
