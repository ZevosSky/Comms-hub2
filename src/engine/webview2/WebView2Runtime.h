/**
 * @file WebView2Runtime.h
 * @brief The browser environment of this process: finds the installed runtime, creates the environment, opens
 *        controllers in named profiles, closes them, moves to a new version when Edge was updated, and knows which
 *        process serves which page.
 */
#pragma once

#include "engine/webview2/ComSupport.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

#include <memory>
#include <optional>
#include <vector>

namespace hub::webview2
{

/** Entry points of WebView2Loader.dll, taken from the copy beside our executable and from nowhere else. */
struct LoaderApi
{
    decltype(&CreateCoreWebView2EnvironmentWithOptions) createEnvironment = nullptr;
    decltype(&GetAvailableCoreWebView2BrowserVersionString) availableVersion = nullptr;
};
std::optional<LoaderApi> loadLoader(QString* error);

/** Plain words for the errors a person can do something about; the hexadecimal code for the rest. */
QString describeError(HRESULT result);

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

/**
 * One browser environment. Everything with a page in it holds it, so an environment that only the Runtime still holds is
 * not in use. It stays on the version of Edge it was made with.
 */
struct Browser
{
    ComPtr<ICoreWebView2Environment10> environment;
    bool running = false;  ///< Its process may be running. The data folder is free for another version only when it is not.
    bool outdated = false; ///< Edge has installed a newer version since.
    Subscriptions events;
};

class Runtime final : public QObject
{
    Q_OBJECT

public:
    using ControllerHandler = ICoreWebView2CreateCoreWebView2ControllerCompletedHandler;

    Runtime(LoaderApi loader, QString userDataFolder);
    ~Runtime() override;

    HRESULT apartmentResult() const noexcept { return m_apartment.result(); }

    /** Starts creating the environment unless one exists or is on its way. Answers with one of the two signals. */
    void requestEnvironment();
    bool hasEnvironment() const noexcept { return static_cast<bool>(m_browser); }
    std::shared_ptr<Browser> browser() const noexcept { return m_browser; } ///< The one for new pages, or null.
    QString version() const { return m_version; }

    /** Forgets an environment whose browser process died, unless it was replaced already: every page of a dead browser
     *  process reports it, and only the first report may count. */
    void discardEnvironment(const std::shared_ptr<Browser>& broken);
    /** Something did not work in it. Forgets it too, unless other pages live in it: theirs clearly works. */
    void discardUnusedEnvironment();

    bool isOutdated() const noexcept { return m_browser && m_browser->outdated; }
    /** Leaves an outdated environment. The next one comes when the old browser process has ended, not before: two
     *  versions cannot share the data folder. Every page in the old one has to be closed. */
    void leaveOutdated();

    /**
     * Opens a hidden controller in the named profile, parented to the parking window. Fails instead of falling back
     * to Edge's default profile, which every app would then share.
     */
    HRESULT createController(Browser& browser, const QString& profile, ControllerHandler* completed);

    /** A hidden window that holds controllers while they have no visible home. */
    HWND parkingWindow() const noexcept { return m_parking; }

    /**
     * Closes a controller on the next turn of the event loop. Not at once, because a view is often destroyed inside
     * one of its own events, where Edge waits for us and refuses calls that must leave the process.
     */
    void closeSoon(ComPtr<ICoreWebView2Controller> controller);

    /** Processes from the last snapshot. Asking starts a new one when it is old; nothing ever waits for it. */
    QList<qint64> rendererProcesses(quint32 mainFrameId);
    QList<qint64> sharedProcesses();

signals:
    void environmentReady();
    void environmentFailed(const QString& message);
    void outdated(); ///< A newer Edge is installed while pages are open in the old one.
    void screensChanged(); ///< See Engine.

private:
    void onEnvironment(HRESULT result, ICoreWebView2Environment* environment);
    void onNewVersion(Browser& browser);
    void onProcessEnded(Browser& browser);
    void finishLeaving();
    void forgetEnvironment();
    void fail(const QString& message);
    void closeRetired();
    void refreshProcesses();
    void onProcesses(HRESULT result, ICoreWebView2ProcessExtendedInfoCollection* processes);

    // Order matters: the apartment is left last, after every COM reference below has been released.
    const ComApartment m_apartment;
    const LoaderApi m_loader;
    const QString m_userDataFolder;
    HWND m_parking = nullptr;
    std::shared_ptr<Browser> m_browser;
    std::shared_ptr<Browser> m_leaving; ///< Outdated, and its process is still ending. Meanwhile there is no m_browser.
    QTimer m_leaveTimeout;
    QString m_version;
    bool m_starting = false;
    QElapsedTimer m_startedAt;
    std::vector<ComPtr<ICoreWebView2Controller>> m_retired;

    QHash<quint32, QList<qint64>> m_renderers; ///< Main frame id -> processes. Replaced as a whole.
    QList<qint64> m_shared;
    QElapsedTimer m_processesAsked;
    bool m_processesPending = false;

    CallbackScope m_scope; ///< Last, so it is cancelled before anything a callback touches goes away.
};

} // namespace hub::webview2
