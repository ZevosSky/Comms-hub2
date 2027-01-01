/**
 * @file LivePage.h
 * @brief One page with its widget, windows and profile, kept in an order in which they can be taken apart safely.
 */
#pragma once

#include "engine/WebView.h"
#include "engine/common/PageMessages.h"
#include "engine/qtwebengine/FrameGate.h"

#include <QColor>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QWebEngineFrame>
#include <QWebEnginePage>
#include <QWebEngineView>
#include <QWidget>

#include <memory>
#include <optional>

namespace hub
{

class DevToolsWindow;
class FullScreenWindow;
class LivePage;
class PrintJob;
class ProfileHost;

/** The page. Holds the rules that apply whether or not anyone still listens to it. */
class GuestPage final : public QWebEnginePage
{
    Q_OBJECT

public:
    GuestPage(LivePage& live, QWebEngineProfile& profile);

    /** The address the main frame is on its way to, or else the one it shows. */
    QUrl destination() const { return m_destination.isEmpty() ? url() : m_destination; }
    /** The main frame wanted to go somewhere last and was not allowed to, so no new document comes of it. */
    bool wasRefused() const { return m_wasRefused; }
    /** Still loading, but already the page on screen. */
    bool hasArrived() const { return !m_destination.isEmpty() && m_destination == url(); }
    /** Another document is on its way. What the user does until it is there is not meant for it. */
    bool isLeaving() const { return m_isLeaving; }
    /** The document came of a link or an address, so that a reload sends no form. */
    bool isRepeatable() const { return m_isRepeatable; }
    /** A new document replaced the old one: message boxes may appear again, within the limit. */
    void documentChanged();
    /** The first navigation of a popup goes where window.open() said, and the app has already agreed to that. */
    void expectFirst(const QUrl& url) { m_expected = url; }
    /** The next navigation is the app's own. Call it right before. */
    void appNavigates() { m_messages.appNavigates(); }
    /** The same for a reload. Unless `withForm`, one that would send a form again goes no further than formHeld(). */
    void appReloads(bool withForm);
    const PageMessages& messages() const { return m_messages; }
    /** Ends the site and keeps only this object, for a queued call of the engine's that still uses it. */
    void empty();

signals:
    void formHeld();

protected:
    bool event(QEvent* event) override;
    QWebEnginePage* createWindow(WebWindowType type) override;
    QStringList chooseFiles(FileSelectionMode mode, const QStringList& oldFiles, const QStringList& acceptedMimeTypes) override;
    void javaScriptAlert(const QUrl& origin, const QString& message) override;
    bool javaScriptConfirm(const QUrl& origin, const QString& message) override;
    bool javaScriptPrompt(const QUrl& origin, const QString& message, const QString& defaultValue, QString* result) override;
    void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel level, const QString& message, int line, const QString& source) override;

private:
    void checkNavigation(QWebEngineNavigationRequest& request);
    bool mayHaveFolder(const QString& folder);
    PageMessages::Answer ask(const PageMessages::Message& message);

    LivePage& m_live;
    QUrl m_destination;
    QUrl m_givenUp; ///< On its way when a page that is being printed wanted to go on. Empty: nothing to load again.
    QUrl m_expected;
    QElapsedTimer m_clock;
    PageMessages m_messages;
    bool m_wasRefused = false;
    bool m_isLeaving = false;
    bool m_isRepeatable = false;
    bool m_nextIsRepeatable = false; ///< For the document that is on its way.
    bool m_holdsForm = false;        ///< See appReloads().
    bool m_isEmpty = false;
};

/** The widget that draws the page. Offers key presses to the app first and shows the right-click menu. */
class PageView final : public QWebEngineView
{
    Q_OBJECT

public:
    explicit PageView(LivePage& live);

    /** For engines that do not tell whether a click started a navigation. The browser's own rule for windows is the same. */
    bool wasJustUsed() const;
    bool wasUsedWithin(int ms) const;
    bool takePress(); ///< Whether there was a press just now that has not been taken yet: one is good for one print box.
    void pressFind();
    void stopCopying(); ///< The page has lost its right to write to the clipboard.
    FrameGate& gate() { return m_gate; }

protected:
    void childEvent(QChildEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    void noteInput(const QEvent& event);
    void noteUse();
    void allowCopying(bool allow);

    LivePage& m_live;
    QElapsedTimer m_lastInput;
    QElapsedTimer m_lastUse;
    bool m_isPressed = false;   ///< See takePress().
    bool m_forPageOnly = false; ///< A key on its way that the app has already had.
    QTimer m_copying; ///< Runs while the page may write to the clipboard.
    FrameGate m_gate { *this };
};

class LivePage final : public QObject
{
    Q_OBJECT

public:
    LivePage(std::shared_ptr<ProfileHost> profile, WebView& webView, WebViewDelegate& delegate, const QString& serviceName);
    ~LivePage() override;

    /**
     * Marks that a call from the engine is on the stack. The app may destroy the WebView during such a call, also from
     * inside a dialog the call opened. The page then lives on until the last of these calls has returned.
     */
    class Busy
    {
    public:
        explicit Busy(LivePage& page) : m_page(page) { ++m_page.m_calls; }
        ~Busy();
        Q_DISABLE_COPY_MOVE(Busy)

    private:
        LivePage& m_page;
    };

    /** The WebView is going: cuts every tie to it and the delegate, then destroys the page now or as soon as possible. */
    static void retire(std::unique_ptr<LivePage> page);

    bool isInCall() const { return m_calls > 0; }          ///< See Busy.
    WebView* webView() const { return m_webView; }         ///< Null once retired.
    WebViewDelegate* delegate() const { return m_delegate; } ///< Null once retired.
    const QString& serviceName() const { return m_serviceName; }

    ProfileHost& profile() const { return *m_profile; }
    GuestPage& page() const { return *m_page; }
    PageView& view() const { return *m_view; }
    /** What the app puts in its layout. Full screen moves the view out of it, so the app never notices. */
    QWidget& container() const { return *m_container; }

    /**
     * Somebody has this app in front of them. Not the same as a page that can be seen: until its first document has come,
     * and with it perhaps a request to sign in, the app keeps the page hidden behind words.
     */
    bool isOnScreen() const;

    QUrl currentUrl() const { return m_page->url(); }
    bool isPage(const QWebEnginePage* page) const { return page == m_page.get(); }

    /** `origin`: who asked for it, which can be a frame of another site. */
    void setFullScreen(bool on, const QUrl& origin = {});
    void leaveFullScreen();                                ///< Tells the page as well.
    bool isFullScreen() const { return m_fullScreen != nullptr; }
    /** What lies below a page that has no ground of its own. */
    void setGround(const QColor& ground);
    /** While it is printed that is white, whatever the window shows there. */
    void setOnPaper(bool on);
    void openDevTools();
    bool isInspected() const { return m_devTools != nullptr; }
    void print(const std::optional<QWebEngineFrame>& frame = {}); ///< Null: the whole page.
    bool isPrinting() const { return m_print != nullptr; }
    bool isNeededForPrint() const; ///< Another document would be printed, or none.
    bool isPrintOld() const { return m_print && m_isPrintOld; } ///< The page is about to go, and its print box with it.

    void noteLeaving(); ///< Another document is on its way.
    void noteCommit();
    /** A page may want to go on while it is being printed, as if print() had waited. It goes when that is over. */
    void goAfterPrint(const QUrl& url) { m_afterPrint = url; }
    /** A window that only ever started a download shows nothing: asks the app to close it. */
    void downloadStarted();

signals:
    void printed(); ///< The print is over, or it was cancelled.

private:
    static void end(std::unique_ptr<LivePage> page);

    const QString m_serviceName;
    // Members are destroyed from the last to the first: tools, view, page, and only then the hold on the profile they use.
    std::shared_ptr<ProfileHost> m_profile;
    std::unique_ptr<GuestPage> m_page;
    std::unique_ptr<QWidget> m_container;
    std::unique_ptr<PageView> m_view;
    std::unique_ptr<FullScreenWindow> m_fullScreen;
    std::unique_ptr<DevToolsWindow> m_devTools;
    std::unique_ptr<PrintJob> m_print;
    QColor m_ground = Qt::white;
    bool m_isOnPaper = false;
    QUrl m_afterPrint;
    bool m_isPrintOld = false; ///< It is about a document that is about to go.

    WebView* m_webView;
    WebViewDelegate* m_delegate;
    int m_calls = 0;
    bool m_retired = false;   ///< Ends with the last of the calls that are on the stack.
    bool m_committed = false;
};

} // namespace hub
