/**
 * @file WebView2Runtime.h
 * @brief The one browser environment of this process: finds the installed runtime, creates the environment, opens
 *        controllers in named profiles, closes them, and knows which process serves which page.
 */
#pragma once

#include "engine/webview2/ComSupport.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>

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
    bool hasEnvironment() const noexcept { return static_cast<bool>(m_environment); }
    ICoreWebView2Environment10* environment() const noexcept { return m_environment.get(); }
    QString version() const { return m_version; }

    /** Forgets a broken environment (its browser process died, or the runtime was updated), unless it was replaced
     *  already: every page of a dead browser process reports it, and only the first report may count. */
    void discardEnvironment(const ICoreWebView2Environment10* broken);

    /**
     * Opens a hidden controller in the named profile, parented to the parking window. Fails instead of falling back
     * to Edge's default profile, which every app would then share.
     */
    HRESULT createController(const QString& profile, ControllerHandler* completed);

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

private:
    void onEnvironment(HRESULT result, ICoreWebView2Environment* environment);
    void fail(const QString& message);
    void closeRetired();
    void refreshProcesses();
    void onProcesses(HRESULT result, ICoreWebView2ProcessExtendedInfoCollection* processes);

    // Order matters: the apartment is left last, after every COM reference below has been released.
    const ComApartment m_apartment;
    const LoaderApi m_loader;
    const QString m_userDataFolder;
    HWND m_parking = nullptr;
    ComPtr<ICoreWebView2Environment10> m_environment;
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
