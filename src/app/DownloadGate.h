/**
 * @file DownloadGate.h
 * @brief How many files an app's pages may save by themselves. One, when nobody has used them lately; what more there is waits
 *        for the user. Files from other sites have a limit even while somebody works there: a stranger's frame sees no click,
 *        but the engine doesn't say that it was the frame.
 */
#pragma once

#include "core/RateLimiter.h"

#include <QHash>
#include <QString>

#include <utility>

namespace hub
{

class DownloadGate
{
public:
    static constexpr qint64 AllowedMs = 60000;
    static constexpr int MaxStrangers = 20;

    /** `isOwn`: the file comes from the app's own site. `isUnasked`: nobody has used the app's pages lately. */
    bool admit(const QString& serviceId, bool isOwn, bool isUnasked, qint64 nowMs)
    {
        if (m_allowedUntil.value(serviceId) > nowMs) { return true; }
        if (std::exchange(m_isSpent[serviceId], isUnasked) && isUnasked) { return false; }
        return isOwn || m_strangers.take(serviceId, nowMs);
    }

    /** The user has said yes to the ones that wait. */
    void allow(const QString& serviceId, qint64 nowMs)
    {
        m_allowedUntil.insert(serviceId, nowMs + AllowedMs);
        m_strangers.forget(serviceId);
    }

    /** Another page, which may save a file of its own. A yes was for the page before it. */
    void newPage(const QString& serviceId)
    {
        m_isSpent.remove(serviceId);
        m_allowedUntil.remove(serviceId);
    }

private:
    QHash<QString, bool> m_isSpent; ///< The one without a click.
    QHash<QString, qint64> m_allowedUntil;
    RateLimiter m_strangers { MaxStrangers, 600000 };
};

} // namespace hub
