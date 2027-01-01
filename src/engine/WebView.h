/**
 * @file WebView.h
 * @brief One live web page. Implemented by Qt WebEngine (Linux) and WebView2 (Windows).
 *
 * SECURITY CONTRACT, for every implementation:
 *  - The engine sandbox is never disabled. No --no-sandbox, no remote debugging port, no file access from pages.
 *  - Nothing native is exposed to page script: no host objects, no web channel, no message handler. guest.js observes;
 *    its answer is PULLED with queryGuestState() and treated as untrusted (bounded, type-checked). It also holds back
 *    sign-in dialogs nobody asked for. That is for the user's peace, not for security: a page can get around it.
 *  - A page that is not on screen never opens a dialog: HTTP sign-in is refused, certificates are never offered, and
 *    alert(), confirm(), prompt() and "Leave this page?" are answered at once (common/PageMessages.h).
 *  - Nothing the program does by itself counts as a click in the page. A click opens windows, other programs and more.
 *  - Requests the page makes (window, permission, external scheme) go to the delegate; no delegate means deny.
 *
 * OWNERSHIP CONTRACT:
 *  - Destroying a WebView destroys its widget, page and renderer, and releases every engine reference and callback.
 *  - No callback runs after destruction. Asynchronous completions are guarded (QPointer or a cancelled token).
 */
#pragma once

#include "core/Pace.h"
#include "core/Types.h"

#include <QObject>
#include <QPointer>
#include <QRect>

#include <functional>
#include <memory>

class QWidget;

namespace hub
{

class WebView;

/** What guest.js reports when asked. Untrusted: it only ever delays sleeping. */
struct GuestState
{
    bool answered = false;     ///< False: a frame did not reply in time (hung) or could not be asked. The others' word still counts.
    bool draft = false;        ///< An editor the user typed in still holds unsent text.
    int captures = 0;          ///< Live camera, microphone and screen tracks, and calls or streams the page receives.
    bool vetoesUnload = false; ///< A beforeunload handler objects. Only filled in when askUnload was true.
    bool watching = false;     ///< Something is running that somebody may be watching, with sound or without: a film, or a connection for data.
    bool sending = false;      ///< It was given a file within the last hour. Nobody can see from here when an upload is over.
    bool heldByBox = false;    ///< One of the page's boxes was open meanwhile. A page that waits for the user does not hang.

    bool holdsSomething() const { return draft || captures > 0 || sending || vetoesUnload; }
};

/** Refused: the site has answered with error 403, see refused(). InUse: another program has the files of the app's sign-in, so there is
 *  no page yet. NoRoom, Damaged and NoKey: the profile is kept encrypted and does not come back. With NoRoom the message is what it
 *  needs, such as "1.2 GB", with the other two there is none. */
enum class LoadFailure { Network, Certificate, Redirects, Refused, InUse, NoRoom, Damaged, NoKey, Other };

/** Why a download did not get to its end. */
enum class DownloadProblem { Unknown, ConnectionLost, DiskFull, NotWritable };

struct WebNotification
{
    QString title;             ///< Raw page text. Sanitise with NotificationPolicy before showing.
    QString body;
    QString tag;
    QUrl origin;
    bool silent = false;
    std::function<void()> click; ///< Safe to call late, or never; a no-op once the page is gone.
    std::function<void()> close;
};

/** A window.open(). Call exactly one of accept / nothing: destroying it unanswered blocks the window. */
struct NewWindowRequest
{
    QUrl url;
    bool userInitiated = false;
    std::optional<QRect> requestedGeometry;
    /**
     * popup comes from Engine::createView(service). Call it inside newWindow(): later, Qt WebEngine can only open the
     * address as an ordinary page without window.opener. Neither engine tells which frame of the page asked.
     */
    std::function<void(WebView* popup)> accept;
};

/** What is known of a download beside its name. */
struct DownloadOrigin
{
    QUrl url;                    ///< Where the file comes from. "blob:" and "data:" as well.
    bool isUnasked = false;      ///< Nobody has used the app's pages lately. Never set by Edge, see moreDownloads().
    std::function<void()> again; ///< Starts it once more after it was refused. Empty when that cannot be done.
};

/** Policy decisions. Called on the UI thread. Implemented by the app layer, never by the page's own engine code. */
class WebViewDelegate
{
public:
    virtual ~WebViewDelegate() = default;
    virtual void newWindow(WebView& source, std::shared_ptr<NewWindowRequest> request) = 0;
    /**
     * answer(true) grants. May be answered later, at most once; never answering denies when the view goes.
     * Camera and microphone: a yes given before this returns is a rule and may stand for the same request later. A yes
     * given later is meant for one use: the next request is asked about again. Qt WebEngine cannot do that for the page's
     * own site, where it would end what is running, so there it lasts until the next page.
     * Notifications are also asked about before a page loads, so that must never open a dialog. ScreenCapture comes only from
     * an engine with a picker of its own, which opens after a yes. See screenAsker().
     */
    virtual void permission(WebView& source, const QUrl& origin, Permission permission, std::function<void(bool)> answer) = 0;
    /**
     * A page wants to share the screen, and the box in which the user chooses what is ours: that choice is the yes, and there is
     * no other question. The rules for who may ask are those of permission(). Returns what the box says of who asks, or nothing
     * when it may not come up.
     */
    virtual QString screenAsker(WebView& source, const QUrl& origin) = 0;
    /** The user has chosen something there, and the page gets it. */
    virtual void screenChosen(WebView& source) = 0;
    virtual void notification(WebView& source, WebNotification notification) = 0;
    /** A non-web scheme the page navigated to (mailto:, msteams:). The engine has already cancelled it. */
    virtual void externalLink(WebView& source, const QUrl& url, bool userInitiated) = 0;
    /**
     * Top-level navigation started by the page itself. False cancels it. Only popups use this today. Qt WebEngine also tells
     * of blob: pages, which it never shows, whatever the answer.
     */
    virtual bool allowNavigation(WebView& source, const QUrl& url, bool userInitiated) = 0;
    /** Where to save a download. Empty cancels it. suggestedName is untrusted and already reduced to a file name. */
    virtual QString downloadPath(WebView& source, const QString& suggestedName, const DownloadOrigin& from = {}) = 0;
    /**
     * Only from Edge, which knows clicks and frames better: `origin` has saved a file and starts another without a new click. A yes
     * holds for all it saves until the page changes. Until there is an answer they wait.
     */
    virtual void moreDownloads(WebView& source, const QUrl& origin, std::function<void(bool)> answer) = 0;
    virtual void downloadFinished(WebView& source, const QString& path, bool ok, DownloadProblem problem = DownloadProblem::Unknown) = 0;
    /** The page asked to close itself (window.close()). */
    virtual void closeRequested(WebView& source) = 0;
    /** A key press inside the page. True: the app handled it and the page must not see it. */
    virtual bool keyPressed(WebView& source, int qtKey, Qt::KeyboardModifiers modifiers, bool autoRepeat) = 0;
};

class WebView : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~WebView() override = default;

    static constexpr int MaxAnswerMs = 3000; ///< See queryGuestState().

    /** The widget to place in a layout. Owned by this WebView; hosts must un-parent it, never delete it. */
    virtual QWidget* widget() = 0;

    /** http(s) only. Anything else is ignored. After a failure this asks the server again, but never sends a form again. */
    virtual void load(const QUrl& url) = 0;
    /**
     * Never sends a form again: when one led to the page, that stays as it is, and formHeld() says so. A page on screen may ask
     * "Leave this page?" for this, load(), back() and forward(). One that is not leaves without a question, so ask for what it
     * holds before.
     */
    virtual void reload(bool bypassCache) = 0;
    /** After formHeld(), and only when the user has agreed: the same once more, and the form is sent again. */
    virtual void reloadWithForm(bool bypassCache) = 0;
    virtual void back() = 0;
    virtual void forward() = 0;
    virtual bool canGoBack() const = 0;
    virtual bool canGoForward() const = 0;
    virtual QUrl url() const = 0;
    virtual QString title() const = 0;
    virtual bool isAudible() const = 0;

    virtual void setZoom(double factor) = 0;
    virtual void find(const QString& text, bool forward) = 0; ///< Empty text clears the highlight.
    virtual void pressFind() {} ///< Gives the page a Ctrl+F of its own. Many apps have a search that finds more than the page shows.
    virtual void openDevTools() = 0;
    virtual void focusPage() = 0;
    /** Ends full screen, if the page is in it. The page is back in its host when this returns. */
    virtual void leaveFullScreen() {}

    /**
     * Forgets the camera and microphone answers for the page shown now: the next request is asked about again. A capture that
     * is running may go on until the page ends it or is reloaded. For an engine that keeps no answers this is nothing.
     */
    virtual void forgetPermissions() {}

    /**
     * How fast the page may draw. Decided in core/Pace.h; an engine obeys and knows no reasons. A hidden page keeps running
     * (messages still arrive) but the engine trims its memory. One that has not been told anything runs at full speed.
     */
    virtual void setPace(Pace pace) = 0;
    /** Nobody hears the page, whatever it plays, until this is called with false. Good before the first load() and across pages. */
    virtual void setMuted(bool) {}

    /**
     * Asks every frame. The callback runs once, unless this view is destroyed first: after timeoutMs in which nothing was heard
     * at the latest. An engine that needs several steps hears something with each, and then it takes up to MaxAnswerMs.
     */
    virtual void queryGuestState(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback) = 0;

    /** Renderer processes serving this page, for memory figures. Empty when unknown. */
    virtual QList<qint64> processIds() const = 0;

    /** One of this view's callbacks is running, perhaps inside a dialog's event loop. An engine that cannot tell says yes. */
    virtual bool isInCall() const { return true; }

signals:
    void titleChanged(const QString& title);
    void urlChanged(const QUrl& url);                 ///< Includes in-page navigation.
    void navigating(const QUrl& url);                 ///< The main frame sets out for this address. Again for each one that a server sends it on to.
    void navigationCommitted(const QUrl& url);        ///< A new main-frame document replaced the old one. Never for the engine's own error page.
    void loadingChanged(bool loading);
    void historyChanged();
    void loadFailed(hub::LoadFailure kind, const QString& message);
    /**
     * The document that is there came with error 403 some seconds ago, is still there, and has nothing on it to use. It is a page like any
     * other and stays. One with nothing in it at all has not loaded: loadFailed().
     */
    void refused();
    void formHeld(bool bypassCache);                  ///< reload() has stopped: it would send a form again, perhaps an order.
    void rendererGone(const QString& reason);         ///< Crashed or killed. The view is dead; replace it.
    void audibleChanged(bool audible);
    void used();                                      ///< Somebody points, scrolls or types in the page. A few times a second at most.
    void pictureHeld();                               ///< The page would draw more than Pace::Slow lets it. A few times a second at most.
    void zoomChanged(double factor);                  ///< The user zoomed with Ctrl+wheel.
    void findResult(int active, int total);
    /** The page has got a window of its own for full screen, or is about to lose it. Its host may hide meanwhile. */
    void fullScreenChanged(bool on);
};

} // namespace hub
