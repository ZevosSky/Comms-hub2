/**
 * @file NotificationPolicy.h
 * @brief Cleans page notifications, labels them with their app, and folds floods. Port of electron/desktopNotifications.js.
 */
#pragma once

#include "core/RateLimiter.h"
#include "core/Types.h"

#include <QHash>
#include <QString>

#include <optional>

namespace hub
{

struct ToastText
{
    QString title;
    QString body;
};

/** Strips control characters and bidi overrides, keeps titles on one line, limits both lengths. */
ToastText cleanToast(const QString& serviceName, const QString& title, const QString& body);

/** At most 5 toasts per app in 30 s; the rest are counted and shown as one "N more notifications". Ignores an app
 *  completely past 30 in 60 s. Pure: the caller owns the timer and passes the time in. */
class ToastThrottle
{
public:
    enum class Verdict { Show, Folded, Ignored };

    Verdict offer(const QString& serviceId, qint64 nowMs);

    struct Fold { QString serviceId; int count = 0; };
    QList<Fold> takeDueFolds(qint64 nowMs);           ///< Folded counts whose 30 s are over.
    std::optional<qint64> nextDue() const;
    void forget(const QString& serviceId);

private:
    struct Pending { int count = 0; qint64 dueMs = 0; };
    RateLimiter m_shown { 5, 30000 };
    RateLimiter m_intake { 30, 60000 };
    QHash<QString, Pending> m_pending;
};

/** Windows' tray does not say which message was clicked. A click means the last one, unless another app had one just before. */
class LastAlert
{
public:
    void shown(const QString& group, qint64 nowMs);
    std::optional<QString> clicked(qint64 nowMs) const; ///< Whose it was. Nullopt: it could be of more than one.

private:
    std::optional<QString> m_group;
    qint64 m_at = 0;
    std::optional<qint64> m_otherAt;                    ///< When the last one came that was not of m_group.
};

} // namespace hub
