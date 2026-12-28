/**
 * @file NotificationPolicy.cpp
 * @brief Page text on its way to the desktop. Nothing here is trusted: a page must not pass for another app or flood.
 */
#include "core/NotificationPolicy.h"

#include <algorithm>

namespace hub
{

using namespace Qt::StringLiterals;

namespace
{

constexpr qsizetype MaxName = 80;
constexpr qsizetype MaxTitle = 300;
constexpr qsizetype MaxBody = 1000;
constexpr qint64 FoldMs = 30000;

/** `text` cut to `limit`, never through the middle of a character. */
QString cut(const QString& text, qsizetype limit)
{
    if (text.size() <= limit) { return text; }
    return text.left(text.at(limit - 1).isHighSurrogate() ? limit - 1 : limit);
}

bool isLineBreak(QChar c)
{
    return c == u'\n' || c == u'\r' || c == QChar(0x0085) || c == QChar::LineSeparator || c == QChar::ParagraphSeparator;
}

/** Overrides and isolates can show "Gmail" where the text says something else. Plain marks (U+200E) cannot. */
bool isBidiOverride(QChar c)
{
    return (c >= QChar(0x202A) && c <= QChar(0x202E)) || (c >= QChar(0x2066) && c <= QChar(0x2069));
}

/** Without control characters and bidi overrides. A line break or tab becomes one space when `oneLine`. */
QString clean(const QString& text, qsizetype limit, bool oneLine)
{
    QString result;
    bool afterReturn = false;
    for (const QChar c : text)
    {
        // One past the limit, so that cut() sees whether a character was split.
        if (result.size() > limit) { break; }
        const bool secondHalf = afterReturn && c == u'\n'; // "\r\n" is one line break.
        afterReturn = c == u'\r';
        if (secondHalf || isBidiOverride(c)) { continue; }

        QChar kept = c;
        if (isLineBreak(c) || c == u'\t')
        {
            if (oneLine) { kept = u' '; }
            else if (c != u'\t') { kept = u'\n'; }
            if (oneLine && result.endsWith(u' ')) { continue; }
        }
        else if (c.category() == QChar::Other_Control) { continue; }
        if (result.isEmpty() && kept.isSpace()) { continue; }
        result += kept;
    }
    return cut(result, limit).trimmed();
}

} // namespace

ToastText cleanToast(const QString& serviceName, const QString& title, const QString& body)
{
    QString name = clean(serviceName, MaxName, true);
    if (name.isEmpty()) { name = u"Comms Hub"_s; }
    const QString text = clean(title, MaxTitle, true);

    // The label is left off only when the title is the name or starts with "Name:". A title that merely begins with the
    // same letters ("X" and "Xbox alert") still gets it.
    ToastText toast { name, clean(body, MaxBody, false) };
    if (text.compare(name, Qt::CaseInsensitive) == 0 || text.startsWith(name + u':', Qt::CaseInsensitive)) { toast.title = text; }
    else if (!text.isEmpty()) { toast.title = cut(name + ": "_L1 + text, MaxTitle); }
    return toast;
}

ToastThrottle::Verdict ToastThrottle::offer(const QString& serviceId, qint64 nowMs)
{
    if (!m_intake.take(serviceId, nowMs)) { return Verdict::Ignored; }
    if (m_shown.take(serviceId, nowMs)) { return Verdict::Show; }
    Pending& pending = m_pending[serviceId];
    if (pending.count == 0) { pending.dueMs = nowMs + FoldMs; }
    pending.count += 1;
    return Verdict::Folded;
}

QList<ToastThrottle::Fold> ToastThrottle::takeDueFolds(qint64 nowMs)
{
    QList<Fold> due;
    m_pending.removeIf([&](QHash<QString, Pending>::iterator it)
    {
        if (it->dueMs > nowMs) { return false; }
        m_shown.take(it.key(), nowMs); // The "N more" toast counts as one of the five.
        due.append({ it.key(), it->count });
        return true;
    });
    // A QHash has no order; the same input must always give the same toasts.
    std::ranges::sort(due, {}, &Fold::serviceId);
    return due;
}

std::optional<qint64> ToastThrottle::nextDue() const
{
    std::optional<qint64> next;
    for (const Pending& pending : m_pending)
    {
        if (!next || pending.dueMs < *next) { next = pending.dueMs; }
    }
    return next;
}

void ToastThrottle::forget(const QString& serviceId)
{
    m_shown.forget(serviceId);
    m_intake.forget(serviceId);
    m_pending.remove(serviceId);
}

void LastAlert::shown(const QString& group, qint64 nowMs)
{
    if (m_group && *m_group != group) { m_otherAt = m_at; }
    m_group = group;
    m_at = nowMs;
}

std::optional<QString> LastAlert::clicked(qint64 nowMs) const
{
    constexpr qint64 DoubtMs = 10000;
    return m_otherAt && nowMs - *m_otherAt <= DoubtMs ? std::nullopt : m_group;
}

} // namespace hub
