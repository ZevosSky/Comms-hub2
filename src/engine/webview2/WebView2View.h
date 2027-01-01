/**
 * @file WebView2View.h
 * @brief One page: a controller in its app's own profile, a host window, and every event Edge can raise about it.
 */
#pragma once

#include "core/RateLimiter.h"
#include "engine/WebView.h"
#include "engine/common/PageGround.h"
#include "engine/common/PageMessages.h"
#include "engine/common/RefusalWatch.h"
#include "engine/common/SignInDialog.h"
#include "engine/common/SignInWatch.h"
#include "engine/webview2/WebView2Downloads.h"
#include "engine/webview2/WebView2GuestFrames.h"
#include "engine/webview2/WebView2Host.h"
#include "engine/webview2/WebView2Notifications.h"
#include "engine/webview2/WebView2Runtime.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QUrl>

#include <memory>
#include <optional>
#include <vector>

namespace hub::webview2
{

/** A window.open() that Edge is holding until a view is ready to become the new window. */
struct HeldWindow
{
    std::shared_ptr<Browser> browser; ///< The opener's. Edge accepts no page from another environment.
    ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args;
    std::shared_ptr<PendingDecision> decision;
};

class View final : public WebView
{
    Q_OBJECT

public:
    /** Shares the runtime, so the browser objects of a view stay valid whichever of view and engine goes first. */
    View(std::shared_ptr<Runtime> runtime, QString profile, const Service& service, WebViewDelegate& delegate);
    ~View() override;

    QWidget* widget() override { return m_host; }
    void load(const QUrl& url) override;
    void reload(bool bypassCache) override;
    void reloadWithForm(bool bypassCache) override;
    void back() override;
    void forward() override;
    bool canGoBack() const override { return m_canGoBack; }
    bool canGoForward() const override { return m_canGoForward; }
    QUrl url() const override { return m_url; }
    QString title() const override { return m_title; }
    bool isAudible() const override { return m_audible; }
    void setZoom(double factor) override;
    void find(const QString& text, bool forward) override;
    void pressFind() override;
    void openDevTools() override;
    void focusPage() override;
    void leaveFullScreen() override;
    void setPace(Pace pace) override;
    void setMuted(bool muted) override;
    void queryGuestState(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback) override;
    QList<qint64> processIds() const override;

    /** Makes this view the window that another page opened. Only for a view that has not loaded anything. */
    void becomeWindow(HeldWindow held);

private:
    enum class Stage
    {
        Idle,     ///< Constructed; creation starts on the next turn of the event loop.
        Waiting,  ///< For the browser environment.
        Creating, ///< Controller requested, or guest.js being registered in it.
        Ready,
        Failed,   ///< load() or reload() tries again.
        Gone      ///< Its process died. The app replaces the view.
    };

    struct Failure
    {
        LoadFailure kind = LoadFailure::Other;
        QString message;
        bool mayBeQuestion = false; ///< The server may want a name and a password. Edge calls that a failure as well.
    };

    struct MediaRequest
    {
        QUrl origin;
        Permission permission = Permission::Camera;
        std::shared_ptr<PendingDecision> decision;
    };

    // Life of the controller
    void start();
    void createController();
    void onController(HRESULT result, ICoreWebView2Controller* controller);
    bool waitsForFolder();
    bool lockDown() const;
    void followColourScheme();
    void subscribe();
    void onReady();
    void openHeldWindow();
    void creationFailed(const QString& message, LoadFailure kind = LoadFailure::Other);
    void creationFailed(const StoreResult& trouble);
    void closePage();
    void forgetPage();

    // Host window
    void watch(Host* host);
    Host* activeHost() const;
    void attach();
    void park();
    void updateBounds();
    void updateVisibility();
    void awaitPicture();
    bool isInFront() const;
    void enterPage(Qt::FocusReason reason);
    void onGotFocus();
    void onFullScreenChanged();
    void closeFullScreen();

    // Navigation
    void navigate(const QUrl& url);
    void startReload(bool bypassCache, bool withForm);
    bool holdsForm(ICoreWebView2NavigationStartingEventArgs* args);
    bool startedByApp(ICoreWebView2NavigationStartingEventArgs* args, const QUrl& target, UINT64 id);
    void onNavigationStarting(ICoreWebView2NavigationStartingEventArgs* args);
    void offerNotifications(const QUrl& destination);
    void onFrameNavigationStarting(ICoreWebView2NavigationStartingEventArgs* args);
    void onContentLoading(ICoreWebView2ContentLoadingEventArgs* args);
    void onNavigationCompleted(ICoreWebView2NavigationCompletedEventArgs* args);
    std::optional<Failure> failureOf(ICoreWebView2NavigationCompletedEventArgs* args) const;
    void endLoading(const std::optional<Failure>& failure);
    void waitForQuestion();
    void onExternalScheme(ICoreWebView2LaunchingExternalUriSchemeEventArgs* args);
    void updateUrl();
    void updateHistory();
    void setLoading(bool loading);

    // Requests
    void onNewWindow(ICoreWebView2NewWindowRequestedEventArgs* args);
    std::optional<QRect> requestedGeometry(ICoreWebView2NewWindowRequestedEventArgs* args) const;
    void onPermission(ICoreWebView2PermissionRequestedEventArgs* args);
    void askMediaRequests();
    void onScreenCapture(ICoreWebView2ScreenCaptureStartingEventArgs* args);
    void onNotification(ICoreWebView2NotificationReceivedEventArgs* args);
    void onDownload(ICoreWebView2DownloadStartingEventArgs* args);
    void onScriptDialog(ICoreWebView2ScriptDialogOpeningEventArgs* args);
    void stayed();
    struct PasswordRequest
    {
        ComPtr<ICoreWebView2BasicAuthenticationRequestedEventArgs> args;
        std::shared_ptr<PendingDecision> decision;
    };
    void onPasswordRequest(ICoreWebView2BasicAuthenticationRequestedEventArgs* args);
    void askForPassword(const SignInDialog::Question& question, PasswordRequest request);
    void givePassword(const QString& user, const QString& password);
    void withdrawPasswordBox();
    std::shared_ptr<PendingDecision> remember(std::shared_ptr<PendingDecision> decision);

    // The rest
    void onProcessFailed(ICoreWebView2ProcessFailedEventArgs* args);
    void onKey(ICoreWebView2AcceleratorKeyPressedEventArgs* args);
    void onZoomChanged();
    void onFindChanged();
    void applyPace();
    PageGround* makeGround();
    /** For scripts that end with a number. */
    RefusalWatch::Ask asker();
    PageMessages::Page messagePage(const QString& name);

    /** Runs `call` once Edge's event has returned: the app may open dialogs, and Edge waits while an event runs. */
    template <class Call>
    void later(Call call)
    {
        QMetaObject::invokeMethod(this, std::move(call), Qt::QueuedConnection);
    }

    const std::shared_ptr<Runtime> m_runtime;
    const QString m_profile;
    const QString m_name;             ///< Of the app, for boxes.
    const QString m_userAgent;
    const bool m_builtIn;             ///< Its address never changes, and it may share its profile.
    WebViewDelegate& m_delegate;
    QPointer<Host> m_host;            ///< Owned: deleted by us, unless a window that still held it was destroyed first.
    std::unique_ptr<Host> m_fullScreen; ///< Exists only while the page shows an element in full screen.
    bool m_hostSteppedAside = false;  ///< The app hid the window behind full screen because of it.

    std::shared_ptr<Browser> m_browser;
    quint64 m_opened = 0;             ///< What the runtime calls our controller, also while it is still being opened.
    ProfileKeeper::End m_end = ProfileKeeper::End::Closed; ///< How the page came to its end.
    ComPtr<ICoreWebView2Controller3> m_controller;
    QRect m_toldBounds;               ///< What the page knows of its size. Empty: it is in another window now.
    ComPtr<ICoreWebView2_14> m_page;  ///< Set together with m_controller.
    ComPtr<ICoreWebView2Find> m_find;

    Stage m_stage = Stage::Idle;
    bool m_retried = false;
    QElapsedTimer m_folderAsked;      ///< Since somebody else was found to have the data folder.
    QTimer m_creationTimer;           ///< Edge normally answers or fails. If it does neither, the app must hear of it.
    QUrl m_pendingUrl;                ///< Latest address asked for before the page was ready.
    std::optional<HeldWindow> m_heldWindow;
    bool m_visible = false;
    int m_timesShown = 0;
    Pace m_pace = Pace::Full;
    bool m_muted = false;
    std::optional<double> m_zoom;     ///< What the app asked for. Unset: the browser's own zoom is left alone.

    QUrl m_url;
    SignInWatch m_signIn;
    QString m_title;
    bool m_canGoBack = false;
    bool m_canGoForward = false;
    bool m_audible = false;
    bool m_loading = false;

    UINT64 m_navigation = 0;          ///< The main-frame navigation under way, or 0.
    QUrl m_navigationUrl;
    bool m_becameDownload = false;    ///< It ended as a download, which Edge reports as a failed navigation.
    bool m_isLeaving = false;         ///< It has begun, and nothing of its document is there yet.
    bool m_isErrorPage = false;       ///< What it shows is Edge's own page, not one of the server's.
    UINT64 m_appNavigation = 0;       ///< The last navigation the app itself asked for.
    QUrl m_appTarget;                 ///< Its address, until Edge announces it.
    QUrl m_failedUrl;
    std::optional<Failure> m_untold;  ///< What the app hears when the question does not come. See waitForQuestion().
    QTimer m_questionTimer;
    bool m_holdsForm = false;         ///< The next reload is ours, and may not send a form again.
    bool m_bypassesCache = false;     ///< That reload.
    QElapsedTimer m_documentAge;

    QString m_findText;
    std::vector<MediaRequest> m_mediaRequests;
    QTimer m_mediaTimer;
    std::vector<std::weak_ptr<PendingDecision>> m_decisions;
    QPointer<SignInDialog> m_passwordBox;
    QString m_passwordHost;           ///< Who asks in it,
    std::vector<PasswordRequest> m_passwordRequests; ///< and what waits for the answer.
    bool m_asksAgain = false;         ///< The page is what its server shows after a no. Loaded again, it asks again.
    RateLimiter m_passwords { 3, 60000 };

    DownloadList m_downloads;
    GuestFrames m_frames;
    PageMessages m_messages;
    NotificationList m_notifications;
    Subscriptions m_events;
    PageGround* m_ground;             ///< A child.
    RefusalWatch* m_refusal;          ///< Another.
    CallbackScope m_scope;            ///< Last: cancelled before anything a callback touches goes away.
};

} // namespace hub::webview2
