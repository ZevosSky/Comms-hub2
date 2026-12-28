/**
 * @file PageMessages.h
 * @brief The boxes a page may raise, in both engines: alert, confirm, prompt and "Leave this page?".
 *
 * A page stands still until its box is answered. So a page that nobody can see is answered at once, a box goes with its page
 * or when that goes out of sight, and every message gets exactly one answer.
 *
 * Leaving is decided by two things: nothing that was typed is lost, and nobody is held. Out of sight a page stays when it
 * wants to go by itself, and goes when the app sends it away, because the app has asked before (HubApp::reloadService). In
 * front of somebody the box asks.
 */
#pragma once

#include "core/RateLimiter.h"

#include <QPointer>
#include <QString>
#include <QUrl>
#include <QWidget>

#include <functional>
#include <optional>

namespace hub
{

class Box;

/** Whoever has the app open has this page before them, though it may still be hidden behind words until it has loaded. */
bool isInFront(const QWidget& page, const QWidget* fullScreen);

class PageMessages
{
public:
    enum class Kind { Alert, Confirm, Prompt, Leave };

    struct Message
    {
        Kind kind = Kind::Alert;
        QUrl origin;                                        ///< Of the frame that asks.
        QString text;
        QString suggestion;                                 ///< For a prompt.
    };

    struct Answer
    {
        bool yes = false;
        QString text;                                       ///< For a prompt.
    };

    /** What the engine knows. Asked only while a message is there. */
    struct Page
    {
        QString name;
        std::function<QUrl()> url;
        std::function<bool()> isInFront;
        std::function<QWidget*()> widget;                   ///< Never null while isInFront() says yes. The box belongs to it.
        std::function<void()> leaveFullScreen;              ///< The box lies over the window behind it.
        Qt::WindowModality modality = Qt::WindowModal;
    };

    PageMessages(Page page, std::function<qint64()> clock);
    ~PageMessages();
    Q_DISABLE_COPY_MOVE(PageMessages)

    /** `reply` runs exactly once: at once, when somebody has answered, or when the box is taken back. */
    void ask(const Message& message, std::function<void(const Answer&)> reply);
    /** Takes an open box back, which is a no. */
    void withdraw();
    /** Take the mark before a question to the page. Afterwards it tells whether a box has kept the page from answering. */
    int mark() const { return m_changes; }
    bool wasOpenSince(int mark) const { return m_box || m_changes != mark; }
    /** Another document, so boxes may appear again. One that is open stays: Qt WebEngine tells so late that it can be the new one's. */
    void documentChanged();
    /** The app itself makes the page load something, or load again, or go back or forward. */
    void appNavigates();

    static constexpr int MaxLength = 2000;                  ///< Of any text of the page's.

private:
    std::optional<bool> decide(Kind kind);                  ///< Empty: somebody has to be asked.
    Box* makeBox(const Message& message) const;
    bool isOwnOrigin(const QUrl& origin) const;
    QString speaker(const QUrl& origin) const;
    void settle(const Answer& answer);

    static constexpr int WindowMs = 30000;
    static constexpr int AppNavigationMs = 10000;           ///< The question about it comes at once, unless the page is busy.

    Page m_page;
    std::function<qint64()> m_clock;
    RateLimiter m_messages { 4, WindowMs };
    RateLimiter m_leaves { 4, WindowMs };                   ///< On its own: neither may use up the other's.
    bool m_muted = false;
    std::optional<qint64> m_appNavigates;                   ///< Since when.
    int m_changes = 0;                                      ///< Counts every box that opens, and that goes.
    QPointer<Box> m_box;
    std::function<void(const Answer&)> m_reply;             ///< Set while a box is open.
};

} // namespace hub
