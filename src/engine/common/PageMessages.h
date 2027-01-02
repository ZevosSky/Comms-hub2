/**
 * @file PageMessages.h
 * @brief The boxes a page may raise, in both engines: alert, confirm, prompt and "Leave this page?".
 *
 * A page stands still until its box is answered. So a page that nobody can see is answered at once, a box goes with its page
 * or when that goes out of sight or to another window, and every message gets exactly one answer.
 *
 * Leaving is decided by two things: nothing that was typed is lost, and nobody is held. Out of sight a page stays when it
 * wants to go by itself, and goes when the app sends it away, because the app has asked before (HubApp::reloadService). In
 * front of somebody the box asks. When that is taken back the page stays, whoever wanted it to go: they can ask again.
 *
 * Frames of other sites, often adverts, are counted apart from the app: none of them can use up its boxes. One that goes on
 * and on is no longer asked whether it wants to be left either.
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
/**
 * Runs `end` when nobody sees the box of this page any more: the page is in another window than the one the box came up in, or something has
 * changed with it and `stays` says no. Windows ends a box with the window that it belongs to, and Qt goes on believing that it is open.
 */
void watchSight(QWidget& page, QWidget& box, std::function<bool()> stays, std::function<void()> end);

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
        /** Never null while isInFront() says yes. The box belongs to it. It stays in its window when a film takes the picture to one of its own. */
        std::function<QWidget*()> widget;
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
    /**
     * The app itself makes the page load something, or load again, or go back or forward. `again`: for the second time, because
     * the first had to wait for another answer of the user's. Whoever has agreed to leave then is not asked about it once more.
     */
    void appNavigates(bool again = false);

    static constexpr int MaxLength = 2000;                  ///< Of any text of the page's.

private:
    static constexpr int WindowMs = 30000;
    static constexpr int AppNavigationMs = 10000;           ///< The question about it comes at once, unless the page is busy.

    struct Asker
    {
        bool mayShow(qint64 now);

        RateLimiter shown { 4, WindowMs };
        bool muted = false;
    };

    std::optional<bool> decide(const Message& message);     ///< Empty: somebody has to be asked.
    Box* makeBox(const Message& message) const;
    bool isOwnOrigin(const QUrl& origin) const;
    QString speaker(const QUrl& origin) const;
    void settle(const Answer& answer);

    Page m_page;
    std::function<qint64()> m_clock;
    Asker m_own;
    Asker m_strangers;                                      ///< All together, for one site can have many names.
    RateLimiter m_leaves { 4, WindowMs };                   ///< Of the app itself. On its own: neither may use up the other's.
    std::optional<qint64> m_appNavigates;                   ///< Since when.
    bool m_hasAgreed = false;                               ///< To leave, for what the app wanted last.
    bool m_isAgain = false;                                 ///< See appNavigates().
    int m_changes = 0;                                      ///< Counts every box that opens, and that goes.
    QPointer<Box> m_box;
    std::function<void(const Answer&)> m_reply;             ///< Set while a box is open.
};

} // namespace hub
