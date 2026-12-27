/**
 * @file WebView2GuestFrames.h
 * @brief Follows the frames of a page and asks guest.js in each of them for unsent text, live capture and vetoes.
 */
#pragma once

#include "engine/WebView.h"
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
    using QObject::QObject;
    ~GuestFrames() override { clear(); }

    void add(ICoreWebView2Frame* frame);
    /** The main frame got a new document, so the count of frames starts over. */
    void documentReplaced() { m_tooMany = false; }
    /** Forgets every frame and every open question. No callback runs after this. */
    void clear();

    /** `callback` runs once, never from inside this call, unless this object goes first. */
    void query(const ComPtr<ICoreWebView2_14>& page, bool askUnload, int timeoutMs, std::function<void(GuestState)> callback);

private:
    struct Frame
    {
        ComPtr<ICoreWebView2Frame> object;
        Subscriptions events;
    };

    struct Query
    {
        GuestState state;
        int waiting = 0;
        std::function<void(GuestState)> callback;
    };

    template <class Target>
    void ask(const std::shared_ptr<Query>& query, Target* target, const ICoreWebView2Frame* frame, LPCWSTR script);
    void answer(const std::shared_ptr<Query>& query, const ICoreWebView2Frame* frame, HRESULT result, LPCWSTR json);
    void finish(const std::shared_ptr<Query>& query);
    bool isFollowed(const ICoreWebView2Frame* frame) const;

    std::vector<std::unique_ptr<Frame>> m_frames;
    std::vector<std::shared_ptr<Query>> m_queries;
    bool m_tooMany = false; ///< Some frames are not followed. Answers are then incomplete, which keeps the page awake.
    CallbackScope m_scope;
};

} // namespace hub::webview2
