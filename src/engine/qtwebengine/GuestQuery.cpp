/**
 * @file GuestQuery.cpp
 * @brief Per-frame query with a deadline.
 */
#include "engine/qtwebengine/GuestQuery.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <QWebEngineFrame>
#include <QWebEnginePage>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxFrames = 100;
constexpr int MaxCaptures = 1000;
constexpr int MaxAnswerLength = 200;
constexpr int MaxUnanswered = 200;

QList<QWebEngineFrame> framesOf(QWebEnginePage& page)
{
    // Breadth first, so that a page with absurdly many frames still has its outer ones asked.
    QList<QWebEngineFrame> frames { page.mainFrame() };
    for (qsizetype i = 0; i < frames.size() && frames.size() < MaxFrames; ++i)
    {
        const QList<QWebEngineFrame> children = frames.at(i).children();
        frames.append(children.mid(0, MaxFrames - frames.size()));
    }
    frames.removeIf([](const QWebEngineFrame& frame) { return !frame.isValid(); });
    return frames;
}

/**
 * The PDF viewer sits in a frame that calls itself about:blank and never answers, which would keep every page that shows a
 * PDF awake for ever. Real blank frames run in their parent's thread. So blank ones are asked first, and by the time the
 * parent has answered, so has every one that ever will.
 */
bool mayStaySilent(const QWebEngineFrame& frame, const QWebEngineFrame& mainFrame)
{
    const QUrl url = frame.url();
    return !(frame == mainFrame) && (url.isEmpty() || url == QUrl(u"about:blank"_s));
}

} // namespace

GuestQuery::GuestQuery(QWebEnginePage& page, bool askUnload, int timeoutMs, std::shared_ptr<Backlog> backlog, Callback callback, QObject* parent)
    : QObject(parent), m_callback(std::move(callback)), m_askUnload(askUnload)
{
    QTimer::singleShot(std::max(0, timeoutMs), this, [this] { finish(false); });

    const QWebEngineFrame mainFrame = page.mainFrame();
    QList<QWebEngineFrame> blank;
    QList<QWebEngineFrame> others;
    for (const QWebEngineFrame& frame : framesOf(page)) { (mayStaySilent(frame, mainFrame) ? blank : others).append(frame); }
    if (others.isEmpty() || backlog->frames + others.size() > MaxUnanswered) { return; } // The timer says "no answer".

    // typeof and length are not the page's to change, so an over-long answer never leaves the renderer.
    const QString script = u"(() => { try { const s = window.__commsHubState(%1);"
                           u" return typeof s === 'string' && s.length <= %2 ? s : ''; } catch { return ''; } })()"_s
                               .arg(askUnload ? u"true"_s : u"false"_s).arg(MaxAnswerLength);
    m_waiting = static_cast<int>(others.size());
    if (backlog->blankFrames + blank.size() <= MaxUnanswered) { ask(blank, script, backlog, &Backlog::blankFrames, 0); }
    ask(others, script, backlog, &Backlog::frames, 1);
}

void GuestQuery::ask(QList<QWebEngineFrame>& frames, const QString& script, const std::shared_ptr<Backlog>& backlog, int Backlog::*count, int weight)
{
    for (QWebEngineFrame& frame : frames)
    {
        ++((*backlog).*count);
        frame.runJavaScript(script, [query = QPointer<GuestQuery>(this), backlog, count, weight](const QVariant& result)
        {
            --((*backlog).*count);
            if (query) { query->add(result.typeId() == QMetaType::QString ? result.toString() : QString(), weight); }
        });
    }
}

GuestState GuestQuery::parse(const QString& text, bool askUnload)
{
    GuestState state;
    if (text.isEmpty() || text.size() > MaxAnswerLength) { return state; }
    const QJsonObject answer = QJsonDocument::fromJson(text.toUtf8()).object();
    state.draft = answer.value("draft"_L1).toBool(false);
    state.captures = static_cast<int>(std::clamp(answer.value("captures"_L1).toDouble(0), 0.0, double(MaxCaptures)));
    state.watching = answer.value("watching"_L1).toBool(false);
    state.sending = answer.value("sending"_L1).toBool(false);
    state.vetoesUnload = askUnload && answer.value("veto"_L1).toBool(false);
    return state;
}

void GuestQuery::add(const QString& text, int weight)
{
    if (!m_callback) { return; }
    // A frame without guest.js (the PDF viewer, an empty frame) answers with nothing, and has nothing to protect.
    const GuestState frame = parse(text, m_askUnload);
    m_state.draft = m_state.draft || frame.draft;
    m_state.captures = std::min(MaxCaptures, m_state.captures + frame.captures);
    m_state.watching = m_state.watching || frame.watching;
    m_state.sending = m_state.sending || frame.sending;
    m_state.vetoesUnload = m_state.vetoesUnload || frame.vetoesUnload;
    m_waiting -= weight;
    if (m_waiting == 0) { finish(true); }
}

void GuestQuery::finish(bool answered)
{
    if (!m_callback) { return; }
    m_state.answered = answered;
    deleteLater();
    // Moved out first: the callback may destroy the view, and this object with it.
    const Callback callback = std::exchange(m_callback, nullptr);
    callback(m_state);
}

} // namespace hub
