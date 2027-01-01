/**
 * @file QtWebView.h
 * @brief WebView on Qt WebEngine: turns the engine's signals into WebView signals and delegate questions.
 */
#pragma once

#include "core/RateLimiter.h"
#include "engine/WebView.h"
#include "engine/common/PageGround.h"
#include "engine/common/RefusalWatch.h"
#include "engine/common/SignInWatch.h"
#include "engine/qtwebengine/GuestQuery.h"

#include <QElapsedTimer>
#include <QList>
#include <QWebEngineFrame>
#include <QWebEnginePermission>

#include <memory>
#include <optional>

class QAuthenticator;
class QWebEngineCertificateError;
class QWebEngineDesktopMediaRequest;
class QWebEngineFullScreenRequest;
class QWebEngineLoadingInfo;
class QWebEngineNewWindowRequest;
class QWebEngineWebAuthUxRequest;

namespace hub
{

class LivePage;
class ProfileHost;

class QtWebView final : public WebView
{
    Q_OBJECT

public:
    QtWebView(std::shared_ptr<ProfileHost> profile, const Service& service, WebViewDelegate& delegate);
    ~QtWebView() override;

    QWidget* widget() override;
    void load(const QUrl& url) override;
    void reload(bool bypassCache) override;
    void reloadWithForm(bool bypassCache) override;
    void back() override;
    void forward() override;
    bool canGoBack() const override;
    bool canGoForward() const override;
    QUrl url() const override;
    QString title() const override;
    bool isAudible() const override;
    void setZoom(double factor) override;
    void find(const QString& text, bool forward) override;
    void pressFind() override;
    void openDevTools() override;
    void focusPage() override;
    void leaveFullScreen() override;
    void forgetPermissions() override;
    void setPace(Pace pace) override;
    void setMuted(bool muted) override;
    void queryGuestState(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback) override;
    QList<qint64> processIds() const override;
    bool isInCall() const override;

private:
    struct Failure
    {
        LoadFailure kind = LoadFailure::Other;
        QString message;
    };

    template <typename Signal, typename Handler>
    void onPage(Signal signal, Handler handler);
    void connectPage();
    PageGround* makeGround();
    RefusalWatch* makeRefusalWatch();

    void startReload(bool bypassCache, bool withForm);
    void handleFormHeld();
    void handleLoading(const QWebEngineLoadingInfo& info);
    void commit();
    void commitAfterRefusal();
    void checkErrorPage(int status);
    void fail(const Failure& failure);
    void handleZoom(double factor);
    void handleNewWindow(QWebEngineNewWindowRequest& request);
    bool adopt(QWebEngineNewWindowRequest& request);
    void handleCertificateError(QWebEngineCertificateError error);
    void handleSignIn(const QUrl& url, QAuthenticator& answer, const QString& proxyHost);
    void handleFullScreen(QWebEngineFullScreenRequest request);
    void handlePrint(const std::optional<QWebEngineFrame>& frame = {});
    void handleSecurityKey(QWebEngineWebAuthUxRequest& request);
    void handleClose();
    void handlePermission(const QWebEnginePermission& permission);
    void answerCapture(const QWebEnginePermission& permission, bool allow, bool isRule);
    void setHandingOver(bool now);
    void handleScreenShare(const QWebEngineDesktopMediaRequest& request);
    /** Asks the delegate. `settle` runs at most once, and only while this page still shows the document that asked. */
    void ask(const QUrl& origin, Permission permission, std::function<void(bool)> settle);
    void offerNotifications(const QUrl& destination);

    WebViewDelegate& m_delegate;
    std::unique_ptr<LivePage> m_live;
    std::unique_ptr<QObject> m_async; ///< Context and parent of everything that calls back later. The first to go.
    PageGround* m_ground;             ///< A child of m_async.
    RefusalWatch* m_refusal;          ///< Another.
    SignInWatch m_signInWatch;
    std::shared_ptr<GuestQuery::Backlog> m_backlog = std::make_shared<GuestQuery::Backlog>();
    RateLimiter m_signIns { 3, 60000 };
    RateLimiter m_screenShares { 5, 60000 };
    RateLimiter m_prints { 3, 60000 };
    RateLimiter m_securityKeys { 5, 60000 };
    Pace m_pace = Pace::Hidden;       ///< As long as nobody has told it anything, Qt decides alone.
    QElapsedTimer m_clock;
    QList<QWebEnginePermission> m_captures;    ///< Camera and microphone: what the engine now allows without a question.
    QList<QWebEnginePermission> m_capturesOnce; ///< The same, but only as long as this document is shown.
    double m_zoom = 1.0;
    int m_document = 0;          ///< Counts main-frame documents, to recognise answers that come too late.
    std::optional<Failure> m_failure;     ///< Of the last load, as loadFailed() has told.
    std::optional<Failure> m_failureHeld; ///< Of the page that a reload did not get away from: see formHeld().
    bool m_loading = false;
    bool m_bypassesCache = false; ///< The last reload.
    bool m_commitPending = false;
    bool m_certificateRefused = false;
    bool m_closeAfterPrint = false;
    bool m_handingOver = false; ///< The engine is being given the screen or window the user has just picked.
};

} // namespace hub
