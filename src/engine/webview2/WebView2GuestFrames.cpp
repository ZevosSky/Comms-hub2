/**
 * @file WebView2GuestFrames.cpp
 * @brief Frame bookkeeping, and the DevTools commands and events of one page.
 */
#include "engine/webview2/WebView2GuestFrames.h"

#include <QJsonDocument>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub::webview2
{

namespace
{

/** An answer about 400 frames has some 200 kB. */
constexpr qsizetype MaxAnswerLength = 4'000'000;

QJsonObject readObject(QStringView json)
{
    return json.size() > MaxAnswerLength ? QJsonObject() : QJsonDocument::fromJson(json.toUtf8()).object();
}

} // namespace

GuestFrames::GuestFrames(QObject* parent)
    : QObject(parent),
      m_inquiry([this](const QString& session, const QString& method, const QJsonObject& parameters, DevToolsInquiry::Reply reply)
                { return send(session, method, parameters, std::move(reply)); },
                // One more than can be asked, so that the answer is never complete.
                [this] { return m_tooMany ? DevToolsInquiry::MaxFrames + 1 : static_cast<int>(m_frames.size()); })
{
}

void GuestFrames::setPage(const ComPtr<ICoreWebView2_14>& page)
{
    clear();
    m_page = page;
}

void GuestFrames::add(ICoreWebView2Frame* frame)
{
    if (!frame) { return; }
    // A page can create frames for ever. Each one followed costs two registrations in the browser.
    if (m_frames.size() >= DevToolsInquiry::MaxFrames)
    {
        m_tooMany = true;
        return;
    }

    auto followed = std::make_unique<Frame>();
    followed->object = ComPtr<ICoreWebView2Frame>(frame);
    const bool ends = followed->events.add<&ICoreWebView2Frame::add_Destroyed, &ICoreWebView2Frame::remove_Destroyed>(
        followed->object, followed->scope, [this, frame](ICoreWebView2Frame*, IUnknown*) { ended(frame); });
    if (!ends)
    {
        // Without its end it could never be forgotten again.
        m_tooMany = true;
        return;
    }
    followed->events.add<&ICoreWebView2Frame7::add_FrameCreated, &ICoreWebView2Frame7::remove_FrameCreated>(
        followed->object.as<ICoreWebView2Frame7>(), followed->scope,
        [this](ICoreWebView2Frame*, ICoreWebView2FrameCreatedEventArgs* args)
        {
            ComPtr<ICoreWebView2Frame> child;
            if (SUCCEEDED(args->get_Frame(child.put()))) { add(child.get()); }
        });
    m_frames.push_back(std::move(followed));
}

void GuestFrames::ended(const ICoreWebView2Frame* frame)
{
    const auto found = std::ranges::find_if(m_frames, [frame](const auto& known) { return known->object.get() == frame; });
    if (found == m_frames.end()) { return; }
    // Let go of only after the event, in which Edge itself still uses it.
    std::shared_ptr<Frame> gone = std::move(*found);
    m_frames.erase(found);
    QMetaObject::invokeMethod(this, [gone = std::move(gone)] {}, Qt::QueuedConnection);
}

void GuestFrames::clear()
{
    m_inquiry.clear();
    m_events.clear();
    m_listening = false;
    m_frames.clear();
    m_tooMany = false;
    m_page.reset();
}

void GuestFrames::query(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback)
{
    listen();
    m_inquiry.query(askUnload, timeoutMs, std::move(callback));
}

void GuestFrames::run(const QString& script, std::function<void(const QJsonValue& value)> answer)
{
    m_inquiry.evaluate(script, std::move(answer));
}

bool GuestFrames::send(const QString& session, const QString& method, const QJsonObject& parameters, DevToolsInquiry::Reply reply)
{
    if (!m_page) { return false; }
    const QString json = QString::fromUtf8(QJsonDocument(parameters).toJson(QJsonDocument::Compact));
    const auto completed = makeCallback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
        m_scope, [reply = std::move(reply)](HRESULT result, LPCWSTR answer)
        {
            const QJsonObject object = SUCCEEDED(result) && answer ? readObject(answer) : QJsonObject();
            reply(SUCCEEDED(result) ? &object : nullptr);
        });
    if (session.isEmpty()) { return SUCCEEDED(m_page->CallDevToolsProtocolMethod(wide(method), wide(json), completed.get())); }
    return SUCCEEDED(m_page->CallDevToolsProtocolMethodForSession(wide(session), wide(method), wide(json), completed.get()));
}

/** Not before somebody asks: until then a page has nothing to do with DevTools. */
void GuestFrames::listen()
{
    if (!m_page || std::exchange(m_listening, true)) { return; }
    listenTo(L"Target.attachedToTarget", [this](const QJsonObject& event) { m_inquiry.sessionOpened(event); });
    listenTo(L"Target.detachedFromTarget", [this](const QJsonObject& event) { m_inquiry.sessionClosed(event); });
}

/** Without the events the frames of other sites are missing in the count, so the page counts as one that does not answer. */
template <class Hear>
void GuestFrames::listenTo(LPCWSTR event, Hear hear)
{
    ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> receiver;
    if (FAILED(m_page->GetDevToolsProtocolEventReceiver(event, receiver.put()))) { return; }
    m_events.add<&ICoreWebView2DevToolsProtocolEventReceiver::add_DevToolsProtocolEventReceived,
                 &ICoreWebView2DevToolsProtocolEventReceiver::remove_DevToolsProtocolEventReceived>(
        receiver, m_scope, [hear](ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args)
        { hear(readObject(readText(args, &ICoreWebView2DevToolsProtocolEventReceivedEventArgs::get_ParameterObjectAsJson))); });
}

} // namespace hub::webview2
