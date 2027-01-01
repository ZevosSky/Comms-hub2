/**
 * @file Engine.h
 * @brief Creates web views. One per process; owns the shared browser process and the per-app profiles.
 */
#pragma once

#include "core/Types.h"
#include "engine/WebView.h"

#include <QStringList>

#include <functional>
#include <memory>

namespace hub
{

class ProfileStore;

struct EngineOptions
{
    QString profileRoot; ///< Folder that holds one profile per service id. Created 0700 on Linux.
    bool goesOn = false; ///< The program has only started itself again: what is meant for one session of a browser has not ended.
    /** Another place for one profile, by the name of its folder, see profileFolderOf(). Empty: they are all in profileRoot. */
    std::function<QString(const QString& folder)> rootOf = {};
    ProfileStore* store = nullptr; ///< Only on Windows: keeps the profiles encrypted while no page has them. Has to outlive the engine.
    /** Only on Linux: comms-hub-vault shows profileRoot. It is not made here, nor are its rights changed: where the mount has gone there is a
     *  closed folder, so that nobody writes into it in the clear. Then create() fails. */
    bool isMounted = false;
    bool isGuest = false; ///< Only for the self-test, with Edge: as another program would open the folder. It is content to share it.
    bool beginsNewLogs = true; ///< Only the self-test turns it off, to see what a browser that was ended by force does without: StorageLogs.h.
};

class Engine : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~Engine() override = default;

    /**
     * Must run before QApplication is constructed: engine command line and attributes. It must also strip engine
     * switches a caller could smuggle in (QTWEBENGINE_CHROMIUM_FLAGS, QTWEBENGINE_REMOTE_DEBUGGING,
     * QTWEBENGINE_DISABLE_SANDBOX, WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS, --remote-debugging-port in argv).
     */
    static void prepareProcess(int& argc, char** argv);

    /** Null with `error` set when the engine is unavailable (for example, no WebView2 runtime). */
    static std::unique_ptr<Engine> create(const EngineOptions& options, QString* error);

    /** The engine that create() would start, in the words of description(). Empty where only a running one can tell. */
    static QString installed();

    virtual QString description() const = 0; ///< "Qt WebEngine 6.140 (Chromium 140)", for About and the self-test.

    /** It lacks fixes that this version of Comms Hub knows of, see core/EngineAge.h. Never true of an engine that renews itself. */
    virtual bool lacksFixes() const { return false; }

    /** A page in the app's profile, profileOf(service.id). The delegate must outlive the view. */
    virtual std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate& delegate) = 0;

    /**
     * Drops an app's in-memory profile once the last view that uses it is gone, so a sleeping app costs nothing. Apps
     * that share a profile (see profileOf) do not disturb each other.
     * Sign-in data stays on disk. Safe to call at any time; it waits for views that still exist.
     */
    virtual void releaseProfile(const QString& serviceId) = 0;

    /**
     * Deletes sign-in data, cache and service workers of an app: everything in its profile. The caller makes sure that no
     * page uses it, and opens none in it before `done(ok)`. That runs once, or never if the engine goes first. The next
     * start then finishes what is left before any page opens, and also after a failure, unless the app was opened again
     * meanwhile: what is in there then may be new.
     */
    virtual void deleteProfileData(const QString& serviceId, std::function<void(bool)> done) = 0;

    /** Whether Pace::Slow is more than a word here. */
    virtual bool canSlowPages() const { return false; }

    /** As EngineOptions::store, for an engine that runs without one: the user wants the encryption from now on. */
    virtual void keepWith(ProfileStore& store) { Q_UNUSED(store) }

    /** The app is removed or gets another address: what was kept in memory for its next page is dropped. Files stay. */
    virtual void forgetSession(const QString& serviceId) { Q_UNUSED(serviceId) }

    /**
     * Has fresh sign-ins written to disk now. An engine may take half a minute over that, and the computer may be off by
     * then. `done` runs once, after a second at the latest, maybe before this returns, and not if the engine goes first.
     */
    virtual void writeSignIns(std::function<void()> done) { done(); }

    /**
     * For a program that is stuck and is about to start again, on any thread: ends the process of every page at once. Then the engine writes what
     * pages have given it to keep. What is in localStorage it may otherwise hold back for minutes.
     */
    virtual void endPages() {}

    /** The end of a download is reported through another page of the app when the one that started it has gone. */
    virtual bool reportsOrphanedDownloads() const { return false; }

    /** Engine processes that belong to no single page (browser, GPU, network). */
    virtual QList<qint64> sharedProcessIds() const = 0;

    /** The system has installed a newer engine, and the pages still run in the old one. See outdated(). */
    virtual bool isOutdated() const { return false; }
    /** Pages created from now on wait until every page from before is gone, and open in the newer engine. */
    virtual void restart() {}

signals:
    void outdated();
};

} // namespace hub
