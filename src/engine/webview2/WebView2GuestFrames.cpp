/**
 * @file WebView2GuestFrames.cpp
 * @brief Frame bookkeeping and the question to guest.js. Every answer is untrusted text from the page.
 */
#include "engine/webview2/WebView2GuestFrames.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

#include <algorithm>
#include <optional>

using namespace Qt::StringLiterals;

namespace hub::webview2
{

namespace
{

/** A page can create frames for ever. Each one followed costs two registrations in the browser. */
constexpr std::size_t MaxFrames = 400;
/** The honest answer is about 80 characters, plus quoting. */
constexpr std::size_t MaxAnswerLength = 512;
constexpr int MaxCaptures = 1000;
constexpr int MaxTimeoutMs = 60000;

constexpr auto AskScript =
    L"typeof window.__commsHubState==='function'?window.__commsHubState(false):null";
constexpr auto AskUnloadScript =
    L"typeof window.__commsHubState==='function'?window.__commsHubState(true):null";

/** ExecuteScript wraps the returned string in JSON once more, hence two rounds. */
std::optional<GuestState> parseAnswer(const QByteArray& json)
{
    const QJsonValue outer = QJsonDocument::fromJson('[' + json + ']').array().at(0);
    if (!outer.isString()) { return std::nullopt; }
    const QJsonDocument inner = QJsonDocument::fromJson(outer.toString().toUtf8());
    if (!inner.isObject()) { return std::nullopt; }
    const QJsonValue draft = inner["draft"_L1];
    const QJsonValue captures = inner["captures"_L1];
    const QJsonValue watching = inner["watching"_L1];
    const QJsonValue sending = inner["sending"_L1];
    const QJsonValue veto = inner["veto"_L1];
    if (!draft.isBool() || !captures.isDouble() || !watching.isBool() || !sending.isBool() || !veto.isBool()) { return std::nullopt; }

    GuestState state;
    state.answered = true;
    state.draft = draft.toBool();
    state.captures = static_cast<int>(std::clamp(captures.toDouble(), 0.0, static_cast<double>(MaxCaptures)));
    state.watching = watching.toBool();
    state.sending = sending.toBool();
    state.vetoesUnload = veto.toBool();
    return state;
}

} // namespace

void GuestFrames::add(ICoreWebView2Frame* frame)
{
    if (!frame) { return; }
    if (m_frames.size() >= MaxFrames)
    {
        m_tooMany = true;
        return;
    }

    auto followed = std::make_unique<Frame>();
    followed->object = ComPtr<ICoreWebView2Frame>(frame);
    const bool ends = followed->events.add<&ICoreWebView2Frame::add_Destroyed, &ICoreWebView2Frame::remove_Destroyed>(
        followed->object, m_scope, [this, frame](ICoreWebView2Frame*, IUnknown*)
        { std::erase_if(m_frames, [frame](const auto& known) { return known->object.get() == frame; }); });
    if (!ends)
    {
        // Without its end it could never be forgotten again.
        m_tooMany = true;
        return;
    }
    followed->events.add<&ICoreWebView2Frame7::add_FrameCreated, &ICoreWebView2Frame7::remove_FrameCreated>(
        followed->object.as<ICoreWebView2Frame7>(), m_scope,
        [this](ICoreWebView2Frame*, ICoreWebView2FrameCreatedEventArgs* args)
        {
            ComPtr<ICoreWebView2Frame> child;
            if (SUCCEEDED(args->get_Frame(child.put()))) { add(child.get()); }
        });
    m_frames.push_back(std::move(followed));
}

void GuestFrames::clear()
{
    m_scope.cancel();
    m_queries.clear();
    m_frames.clear();
}

bool GuestFrames::isFollowed(const ICoreWebView2Frame* frame) const
{
    return std::ranges::any_of(m_frames, [frame](const auto& known) { return known->object.get() == frame; });
}

template <class Target>
void GuestFrames::ask(const std::shared_ptr<Query>& query, Target* target, const ICoreWebView2Frame* frame, LPCWSTR script)
{
    // A hung page keeps the callback for as long as it hangs, so it must not keep the question itself alive.
    const auto completed = makeCallback<ICoreWebView2ExecuteScriptCompletedHandler>(
        m_scope, [this, frame, open = std::weak_ptr<Query>(query)](HRESULT result, LPCWSTR json)
        {
            if (const auto current = open.lock()) { answer(current, frame, result, json); }
        });
    ++query->waiting;
    if (!target || FAILED(target->ExecuteScript(script, completed.get())))
    {
        --query->waiting;
        query->state.answered = false;
    }
}

void GuestFrames::query(const ComPtr<ICoreWebView2_14>& page, bool askUnload, int timeoutMs,
                        std::function<void(GuestState)> callback)
{
    const auto query = std::make_shared<Query>();
    query->state.answered = page && !m_tooMany;
    query->callback = std::move(callback);
    m_queries.push_back(query);

    if (page)
    {
        const LPCWSTR script = askUnload ? AskUnloadScript : AskScript;
        ask(query, page.get(), nullptr, script);
        // A copy of the list: a call into the browser may let an event through that changes it.
        std::vector<ComPtr<ICoreWebView2Frame>> frames;
        frames.reserve(m_frames.size());
        for (const auto& known : m_frames) { frames.push_back(known->object); }
        for (const auto& frame : frames) { ask(query, frame.as<ICoreWebView2Frame2>().get(), frame.get(), script); }
    }

    const bool asked = query->waiting > 0;
    QTimer::singleShot(asked ? std::clamp(timeoutMs, 1, MaxTimeoutMs) : 0, this,
                       [this, open = std::weak_ptr<Query>(query)]
                       {
                           const auto current = open.lock();
                           if (!current) { return; }
                           current->state.answered = false;
                           finish(current);
                       });
}

void GuestFrames::answer(const std::shared_ptr<Query>& query, const ICoreWebView2Frame* frame, HRESULT result, LPCWSTR json)
{
    // The question may have ended while Edge still had this callback.
    if (!query->callback) { return; }
    --query->waiting;

    const std::size_t length = SUCCEEDED(result) && json ? wcsnlen(json, MaxAnswerLength + 1) : 0;
    const bool readable = length > 0 && length <= MaxAnswerLength;
    const QByteArray text = readable ? QStringView(json, static_cast<qsizetype>(length)).toUtf8() : QByteArray {};
    if (const std::optional<GuestState> guest = parseAnswer(text))
    {
        query->state.draft |= guest->draft;
        query->state.captures = std::min(MaxCaptures, query->state.captures + guest->captures);
        query->state.watching |= guest->watching;
        query->state.sending |= guest->sending;
        query->state.vetoesUnload |= guest->vetoesUnload;
    }
    else
    {
        // A child frame that may not run scripts has no guest.js and nothing to lose; one that went away meanwhile
        // has nothing either. Everything else counts as "no answer", which keeps the page awake.
        const bool nothingToLose = frame && ((SUCCEEDED(result) && text == "null") || !isFollowed(frame));
        if (!nothingToLose) { query->state.answered = false; }
    }
    if (query->waiting == 0) { finish(query); }
}

void GuestFrames::finish(const std::shared_ptr<Query>& query)
{
    const auto callback = std::exchange(query->callback, nullptr);
    const GuestState state = query->state;
    std::erase(m_queries, query);
    // Last: the callback may destroy the view, and this object with it.
    if (callback) { callback(state); }
}

} // namespace hub::webview2
