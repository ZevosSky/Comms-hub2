/**
 * @file DevToolsInquiry.h
 * @brief Asks guest.js in every frame of a page, and runs our own small scripts, by the DevTools protocol of Chromium.
 *
 * WHY NOT ExecuteScript. Edge runs that as if somebody had clicked in the page (measured by tests/lab/webview2_lab.cpp), and a
 * click opens windows, other programs, the clipboard and file boxes. Runtime.evaluate says itself whether it stands for one.
 *
 * WHAT A PAGE NOTICES. Nothing that it could not notice before. No part of the protocol is switched on ("Runtime.enable" is
 * the one that pages look for, "DOM.enable" makes them slower), nothing is added to the page, and there is no way back from
 * the page to us but the answer.
 *
 * WHERE THE FRAMES ARE. A session reaches the frames that share a process. Those of other sites have processes of their own,
 * and Target.setAutoAttach opens a session for each, which has to do the same for the frames inside it. These sessions last
 * only as long as a question. Within one session, the way from a frame to its own scripts goes over the element that holds it.
 */
#pragma once

#include "engine/WebView.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>
#include <vector>

namespace hub
{

class DevToolsInquiry final : public QObject
{
public:
    /** The result, or null when the command was refused. */
    using Reply = std::function<void(const QJsonObject* result)>;
    /**
     * Sends a command to a session, or to the page itself when `session` is empty. `reply` runs later, once or never, and not
     * from inside this call. False: nothing was sent, and it never runs.
     */
    using Send = std::function<bool(const QString& session, const QString& method, const QJsonObject& parameters, Reply reply)>;

    /** `frameCount`: how many frames the engine itself knows of, without the main one. Fewer found means some were not asked. */
    DevToolsInquiry(Send send, std::function<int()> frameCount, QObject* parent = nullptr);

    /** As WebView::queryGuestState(). `callback` never runs from inside this call. */
    void query(bool askUnload, int timeoutMs, std::function<void(GuestState)> callback);
    /**
     * Runs a script in the main frame. `answer` gets its value, for a promise the one it ends with, or nothing. It may never run, as
     * when the page hangs.
     */
    void evaluate(const QString& script, std::function<void(const QJsonValue& value)> answer);
    /** Forgets everything that was asked. No callback and no answer runs after this. */
    void clear();

    /** What the events Target.attachedToTarget and Target.detachedFromTarget of any session carry. */
    void sessionOpened(const QJsonObject& event);
    void sessionClosed(const QJsonObject& event);

    static constexpr int MaxFrames = 400;                   ///< A page can create frames for ever.

private:
    /** One question to the whole page. It is over when none of its tasks is left, or when its time is. */
    struct Round
    {
        bool askUnload = false;
        GuestState state;
        std::function<void(GuestState)> callback;
        QHash<int, QString> tasks;                          ///< Each with the session it goes to.
        int lastTask = 0;
        QHash<QString, int> frames;                         ///< How many were found in each session, without the main one.
        int known = 0;                                      ///< To the engine, when the question began.
        QElapsedTimer begun;
        qint64 heardAt = 0;                                 ///< When the last reply came, whatever it said.
    };
    using RoundPtr = std::shared_ptr<Round>;
    using Next = std::function<void(const RoundPtr& round, const QJsonObject* result)>;

    static bool count(Round& round, const QString& session);
    void watch(const RoundPtr& round, int silenceMs, qint64 ms);
    int begin(Round& round, const QString& session);
    void step(const RoundPtr& round, int task, const QString& method, const QJsonObject& parameters, Next next);
    void end(const RoundPtr& round, int task, bool answered);
    void lose(const RoundPtr& round, int task);
    void finish(const RoundPtr& round);
    void askTarget(const RoundPtr& round, const QString& session);
    void askFrame(const RoundPtr& round, const QString& session, const QString& frameId);
    void hear(const RoundPtr& round, int task, const QJsonObject* result, bool mayBeWithout);

    const Send m_send;
    const std::function<int()> m_frameCount;
    std::vector<RoundPtr> m_rounds;
    QSet<QString> m_sessions;                               ///< Of frames of other sites, while a question is open.
    std::shared_ptr<char> m_since;                          ///< Another one after each clear().
};

} // namespace hub
