/**
 * @file WebView2GuestFrames.h
 * @brief The line to a page for our own scripts: guest.js in every frame, and small ones in the main frame. None of them
 *        counts as a click. The questions themselves are in DevToolsInquiry; here is only what Edge has to do with it.
 */
#pragma once

#include "engine/common/DevToolsInquiry.h"
#include "engine/webview2/ComSupport.h"

#include <QObject>

#include <functional>
#include <memory>
#include <vector>

namespace hub::webview2
{

class GuestFrames final : public QObject
{
    Q_OBJECT

public:
    explicit GuestFrames(QObject* parent = nullptr);
    ~GuestFrames() override { clear(); }

    /** The page that everything below is about. Nothing is asked before the first question. */
    void setPage(const ComPtr<ICoreWebView2_14>& page);
    void add(ICoreWebView2Frame* frame);
    /** The main frame got a new document, so the count of frames starts over. */
    void documentReplaced() { m_tooMany = false; }
    /** Forgets the page, every frame and every open question. No callback runs after this. */
    void clear();

    /** `callback` runs once, never from inside this call, unless this object goes first. */
    void query(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback);
    /** Runs a script in the main frame. `answer` gets its value. It may never run. */
    void run(const QString& script, std::function<void(const QJsonValue& value)> answer);

private:
    struct Frame
    {
        Frame() = default;
        ~Frame()
        {
            scope.cancel();
            events.abandon();
        }
        Frame(const Frame&) = delete;
        Frame& operator=(const Frame&) = delete;

        ComPtr<ICoreWebView2Frame> object;
        Subscriptions events;
        CallbackScope scope;
    };

    void ended(const ICoreWebView2Frame* frame);
    bool send(const QString& session, const QString& method, const QJsonObject& parameters, DevToolsInquiry::Reply reply);
    void listen();
    template <class Hear>
    void listenTo(LPCWSTR event, Hear hear);

    ComPtr<ICoreWebView2_14> m_page;
    std::vector<std::unique_ptr<Frame>> m_frames; ///< Only counted: what Edge knows of has to be found by the inquiry as well.
    bool m_tooMany = false; ///< Some frames are not followed. Answers are then incomplete, which keeps the page awake.
    bool m_listening = false;
    Subscriptions m_events;
    DevToolsInquiry m_inquiry;
    CallbackScope m_scope;
};

} // namespace hub::webview2
