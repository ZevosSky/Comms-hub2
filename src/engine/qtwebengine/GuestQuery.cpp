/**
 * @file GuestQuery.cpp
 * @brief Per-frame query with a deadline.
 */
#include "engine/qtwebengine/GuestQuery.h"

#include "engine/common/GuestAnswer.h"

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

    const QString script = guestQuestion(askUnload);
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

void GuestQuery::add(const QString& text, int weight)
{
    if (!m_callback) { return; }
    // A frame without guest.js (the PDF viewer, an empty frame) answers with nothing, and has nothing to protect.
    if (const std::optional<GuestState> frame = readGuestAnswer(text, m_askUnload)) { addGuestAnswer(m_state, *frame); }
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
