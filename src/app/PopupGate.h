/**
 * @file PopupGate.h
 * @brief Limits the windows an app's pages may open: 5 at once and 10 in 30 s. Port of createPopupGate.
 */
#pragma once

#include "core/RateLimiter.h"

#include <QHash>
#include <QString>

namespace hub
{

class PopupGate
{
public:
    static constexpr int MaxOpen = 5;

    /** True takes a slot; give it back with release() when the window closes or never opened. */
    bool admit(const QString& serviceId, qint64 nowMs)
    {
        if (m_open.value(serviceId) >= MaxOpen || !m_opened.take(serviceId, nowMs)) { return false; }
        ++m_open[serviceId];
        return true;
    }

    void release(const QString& serviceId)
    {
        const auto open = m_open.find(serviceId);
        if (open != m_open.end() && --open.value() <= 0) { m_open.erase(open); }
    }

    int openCount(const QString& serviceId) const { return m_open.value(serviceId); }

private:
    QHash<QString, int> m_open;
    RateLimiter m_opened { 10, 30000 };
};

} // namespace hub
