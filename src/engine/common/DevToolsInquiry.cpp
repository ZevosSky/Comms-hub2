/**
 * @file DevToolsInquiry.cpp
 * @brief See DevToolsInquiry.h.
 */
#include "engine/common/DevToolsInquiry.h"

#include "engine/common/GuestAnswer.h"

#include <QJsonArray>
#include <QStringList>
#include <QTimer>

#include <algorithm>
#include <numeric>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxTimeoutMs = 60000;
constexpr auto ObjectGroup = "hub"_L1;                      ///< What we hold in the page, to let go of it in one go.

QJsonObject autoAttach(bool on)
{
    QJsonObject parameters { { u"autoAttach"_s, on }, { u"waitForDebuggerOnStart"_s, false }, { u"flatten"_s, true } };
    // Refused when it is to end, and then the sessions would stay and never be announced again.
    if (on) { parameters.insert(u"filter"_s, QJsonArray { QJsonObject { { u"type"_s, u"iframe"_s }, { u"exclude"_s, false } } }); }
    return parameters;
}

QJsonObject evaluation(const QString& script)
{
    return { { u"expression"_s, script }, { u"returnByValue"_s, true }, { u"userGesture"_s, false }, { u"silent"_s, true } };
}

/** Of Page.getFrameTree, without the frame at its root. */
QStringList framesBelow(const QJsonObject& tree)
{
    QStringList ids;
    QJsonArray left = tree["childFrames"_L1].toArray();
    while (!left.isEmpty())
    {
        const QJsonObject one = left.takeAt(0).toObject();
        ids.append(one["frame"_L1]["id"_L1].toString());
        for (const QJsonValue& child : one["childFrames"_L1].toArray()) { left.append(child); }
    }
    return ids;
}

int sum(const QHash<QString, int>& frames)
{
    return std::accumulate(frames.cbegin(), frames.cend(), 0);
}

} // namespace

DevToolsInquiry::DevToolsInquiry(Send send, std::function<int()> frameCount, QObject* parent)
    : QObject(parent), m_send(std::move(send)), m_frameCount(std::move(frameCount)), m_since(std::make_shared<char>())
{
}

void DevToolsInquiry::clear()
{
    m_rounds.clear();
    m_sessions.clear();
    m_since = std::make_shared<char>();
}

void DevToolsInquiry::evaluate(const QString& script, std::function<void(const QJsonValue& value)> answer)
{
    const auto reply = [since = std::weak_ptr<char>(m_since), answer = std::move(answer)](const QJsonObject* result)
    {
        if (!since.expired()) { answer(result ? result->value("result"_L1)["value"_L1] : QJsonValue()); }
    };
    QJsonObject parameters = evaluation(script);
    parameters.insert(u"awaitPromise"_s, true);
    if (!m_send({}, u"Runtime.evaluate"_s, parameters, reply))
    {
        QMetaObject::invokeMethod(this, [reply] { reply(nullptr); }, Qt::QueuedConnection);
    }
}

void DevToolsInquiry::query(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback)
{
    const auto round = std::make_shared<Round>();
    round->askUnload = askUnload;
    round->state.answered = true;
    round->callback = std::move(callback);
    round->known = m_frameCount();
    round->begun.start();
    m_rounds.push_back(round);
    askTarget(round, {});
    // Another question may have opened these.
    for (const QString& session : std::as_const(m_sessions))
    {
        count(*round, session);
        askTarget(round, session);
    }
    const int silenceMs = std::clamp(timeoutMs, 1, MaxTimeoutMs);
    watch(round, silenceMs, silenceMs);
}

/**
 * Ends the question when nothing was heard for so long. The way to a frame has several steps, and a page that is only busy
 * takes its time over each of them.
 */
void DevToolsInquiry::watch(const RoundPtr& round, int silenceMs, qint64 ms)
{
    QTimer::singleShot(static_cast<int>(ms), this, [this, silenceMs, open = std::weak_ptr<Round>(round)]
    {
        const RoundPtr late = open.lock();
        if (!late) { return; }
        const qint64 end = std::min<qint64>(late->heardAt + silenceMs, std::max(silenceMs, WebView::MaxAnswerMs));
        if (const qint64 left = end - late->begun.elapsed(); left > 0)
        {
            watch(late, silenceMs, left);
            return;
        }
        late->state.answered = false;
        finish(late);
    });
}

void DevToolsInquiry::sessionOpened(const QJsonObject& event)
{
    const QString session = event["sessionId"_L1].toString();
    // With nothing left to ask, all of them are about to be closed again.
    if (m_rounds.empty() || session.isEmpty() || m_sessions.contains(session) || event["targetInfo"_L1]["type"_L1].toString() != "iframe"_L1) { return; }
    m_sessions.insert(session);
    const std::vector<RoundPtr> rounds = m_rounds;
    for (const RoundPtr& round : rounds)
    {
        if (count(*round, session)) { askTarget(round, session); }
    }
}

void DevToolsInquiry::sessionClosed(const QJsonObject& event)
{
    const QString session = event["sessionId"_L1].toString();
    if (!m_sessions.remove(session)) { return; }
    // Its frames have gone, and what they held with them, or they are on their way to another process and get a new session.
    const std::vector<RoundPtr> rounds = m_rounds;
    for (const RoundPtr& round : rounds)
    {
        round->frames.remove(session);
        const qsizetype dropped = round->tasks.removeIf([&](auto task) { return task.value() == session; });
        if (dropped > 0 && round->tasks.isEmpty()) { finish(round); }
    }
}

/** One more. False when it is one too many to ask. */
bool DevToolsInquiry::count(Round& round, const QString& session)
{
    ++round.frames[session];
    if (sum(round.frames) <= MaxFrames) { return true; }
    round.state.answered = false;
    return false;
}

int DevToolsInquiry::begin(Round& round, const QString& session)
{
    round.tasks.insert(++round.lastTask, session);
    return round.lastTask;
}

/** `next` runs unless the question or the session has ended by then. It goes on with the same task or ends it. */
void DevToolsInquiry::step(const RoundPtr& round, int task, const QString& method, const QJsonObject& parameters, Next next)
{
    // A page that hangs keeps this for as long as it hangs, so it must not keep the question itself alive.
    const auto reply = [open = std::weak_ptr<Round>(round), task, next = std::move(next)](const QJsonObject* result)
    {
        const RoundPtr current = open.lock();
        if (!current || !current->tasks.contains(task)) { return; }
        current->heardAt = current->begun.elapsed();
        next(current, result);
    };
    if (!m_send(round->tasks.value(task), method, parameters, reply))
    {
        QMetaObject::invokeMethod(this, [reply] { reply(nullptr); }, Qt::QueuedConnection);
    }
}

void DevToolsInquiry::end(const RoundPtr& round, int task, bool answered)
{
    round->tasks.remove(task);
    round->state.answered = round->state.answered && answered;
    if (round->tasks.isEmpty()) { finish(round); }
}

/**
 * A frame that was there a moment ago cannot be reached. It has gone, or moved to another process and gets a session there.
 * Should neither be true, one is missing in the end, and then finish() does not take the answers for all of them.
 */
void DevToolsInquiry::lose(const RoundPtr& round, int task)
{
    --round->frames[round->tasks.value(task)];
    end(round, task, true);
}

void DevToolsInquiry::finish(const RoundPtr& round)
{
    if (std::erase(m_rounds, round) == 0) { return; }
    // Some may have come and gone since. A frame that nobody could ask may hold anything.
    if (sum(round->frames) < std::min(round->known, m_frameCount())) { round->state.answered = false; }
    if (m_rounds.empty())
    {
        m_sessions.clear();
        const Reply nobody = [](const QJsonObject*) {};
        m_send({}, u"Target.setAutoAttach"_s, autoAttach(false), nobody);
        m_send({}, u"Runtime.releaseObjectGroup"_s, { { u"objectGroup"_s, ObjectGroup } }, nobody);
    }
    // Last: the callback may destroy the view, and this object with it.
    if (const auto callback = std::exchange(round->callback, nullptr)) { callback(round->state); }
}

void DevToolsInquiry::askTarget(const RoundPtr& round, const QString& session)
{
    // All three begin before any of them can end.
    const int others = begin(*round, session);
    const int own = begin(*round, session);
    const int tree = begin(*round, session);
    // The sessions it opens are announced before it answers.
    step(round, others, u"Target.setAutoAttach"_s, autoAttach(true),
         [this, others](const RoundPtr& current, const QJsonObject* result) { end(current, others, result != nullptr); });
    step(round, own, u"Runtime.evaluate"_s, evaluation(guestQuestion(round->askUnload)),
         [this, own, child = !session.isEmpty()](const RoundPtr& current, const QJsonObject* result) { hear(current, own, result, child); });
    step(round, tree, u"Page.getFrameTree"_s, {}, [this, tree, session](const RoundPtr& current, const QJsonObject* result)
    {
        const QStringList frames = result ? framesBelow(result->value("frameTree"_L1).toObject()) : QStringList();
        for (const QString& frame : frames)
        {
            if (!count(*current, session)) { break; }
            askFrame(current, session, frame);
        }
        end(current, tree, result != nullptr);
    });
}

/** From the element that holds the frame to the document in it, and from there to a function call among the page's own scripts. */
void DevToolsInquiry::askFrame(const RoundPtr& round, const QString& session, const QString& frameId)
{
    const int task = begin(*round, session);
    const auto call = [this, task](const RoundPtr& current, const QJsonObject* result)
    {
        const QJsonValue document = result ? result->value("object"_L1)["objectId"_L1] : QJsonValue();
        if (!document.isString()) { lose(current, task); return; }
        step(current, task, u"Runtime.callFunctionOn"_s,
             { { u"objectId"_s, document }, { u"functionDeclaration"_s, u"function() { return %1; }"_s.arg(guestQuestion(current->askUnload)) },
               { u"returnByValue"_s, true }, { u"userGesture"_s, false }, { u"silent"_s, true } },
             [this, task](const RoundPtr& asked, const QJsonObject* answer)
             {
                 if (answer) { hear(asked, task, answer, true); }
                 else { lose(asked, task); }
             });
    };
    const auto resolve = [this, task, call](const RoundPtr& current, const QJsonObject* result)
    {
        const QJsonValue document = result ? result->value("node"_L1)["contentDocument"_L1]["backendNodeId"_L1] : QJsonValue();
        if (!document.isDouble()) { lose(current, task); return; }
        step(current, task, u"DOM.resolveNode"_s, { { u"backendNodeId"_s, document }, { u"objectGroup"_s, ObjectGroup } }, call);
    };
    const auto describe = [this, task, resolve](const RoundPtr& current, const QJsonObject* result)
    {
        const QJsonValue owner = result ? result->value("backendNodeId"_L1) : QJsonValue();
        if (!owner.isDouble()) { lose(current, task); return; }
        step(current, task, u"DOM.describeNode"_s, { { u"backendNodeId"_s, owner } }, resolve);
    };
    step(round, task, u"DOM.getFrameOwner"_s, { { u"frameId"_s, frameId } }, describe);
}

void DevToolsInquiry::hear(const RoundPtr& round, int task, const QJsonObject* result, bool mayBeWithout)
{
    const QJsonValue value = result ? result->value("result"_L1)["value"_L1] : QJsonValue(QJsonValue::Undefined);
    if (const std::optional<GuestState> frame = readGuestAnswer(value.toString(), round->askUnload))
    {
        addGuestAnswer(round->state, *frame);
        end(round, task, true);
        return;
    }
    // A child frame that may not run scripts has no guest.js and nothing to lose. Everything else counts as "no answer", which
    // keeps the page awake.
    end(round, task, mayBeWithout && value.isNull());
}

} // namespace hub
