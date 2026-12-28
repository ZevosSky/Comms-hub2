/**
 * @file GuestAnswer.cpp
 * @brief See GuestAnswer.h.
 */
#include "engine/common/GuestAnswer.h"

#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** The honest one has about 50. */
constexpr int MaxAnswerLength = 200;

} // namespace

QString guestQuestion(bool askUnload)
{
    // typeof and length are not the page's to change, so an over-long answer never leaves the renderer.
    return u"(() => { try { const ask = window.__commsHubState; if (typeof ask !== 'function') { return null; } const s = ask(%1);"
           u" return typeof s === 'string' && s.length <= %2 ? s : ''; } catch { return ''; } })()"_s
               .arg(askUnload ? u"true"_s : u"false"_s).arg(MaxAnswerLength);
}

std::optional<GuestState> readGuestAnswer(const QString& text, bool askUnload)
{
    if (text.isEmpty() || text.size() > MaxAnswerLength) { return std::nullopt; }
    const QJsonObject answer = QJsonDocument::fromJson(text.toUtf8()).object();
    const QJsonValue draft = answer.value("draft"_L1);
    const QJsonValue captures = answer.value("captures"_L1);
    const QJsonValue veto = answer.value("veto"_L1);
    if (!draft.isBool() || !captures.isDouble() || !veto.isBool()) { return std::nullopt; }
    GuestState state;
    state.answered = true;
    state.draft = draft.toBool();
    state.captures = static_cast<int>(std::clamp(captures.toDouble(), 0.0, double(MaxGuestCaptures)));
    state.watching = answer.value("watching"_L1).toBool(false);
    state.sending = answer.value("sending"_L1).toBool(false);
    state.vetoesUnload = askUnload && veto.toBool();
    return state;
}

void addGuestAnswer(GuestState& all, const GuestState& frame)
{
    all.draft = all.draft || frame.draft;
    all.captures = std::min(MaxGuestCaptures, all.captures + frame.captures);
    all.watching = all.watching || frame.watching;
    all.sending = all.sending || frame.sending;
    all.vetoesUnload = all.vetoesUnload || frame.vetoesUnload;
}

} // namespace hub
