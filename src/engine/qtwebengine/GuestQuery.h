/**
 * @file GuestQuery.h
 * @brief Asks guest.js in every frame of a page what the memory saver needs to know, and combines the answers.
 */
#pragma once

#include "engine/WebView.h"

#include <QList>
#include <QObject>

#include <functional>
#include <memory>

class QWebEngineFrame;
class QWebEnginePage;

namespace hub
{

/** One question. Calls back exactly once and deletes itself, or never when its parent goes first. */
class GuestQuery final : public QObject
{
    Q_OBJECT

public:
    using Callback = std::function<void(GuestState)>;

    /** Scripts a page has not answered yet, over all its queries. The engine keeps each, so a hung page is not asked for ever. */
    struct Backlog
    {
        int frames = 0;
        int blankFrames = 0;
    };

    GuestQuery(QWebEnginePage& page, bool askUnload, int timeoutMs, std::shared_ptr<Backlog> backlog, Callback callback, QObject* parent);

    /** Reads one frame's answer. Everything in it is bounded and type-checked: the page may have made it up. */
    static GuestState parse(const QString& text, bool askUnload);

private:
    /** `weight` is how much the answer counts towards the end of the wait: 0 for frames that may stay silent. */
    void ask(QList<QWebEngineFrame>& frames, const QString& script, const std::shared_ptr<Backlog>& backlog, int Backlog::*count, int weight);
    void add(const QString& text, int weight);
    void finish(bool answered);

    Callback m_callback;
    GuestState m_state;
    int m_waiting = 0; ///< Answers still to come. The query is over at 0.
    bool m_askUnload;
};

} // namespace hub
