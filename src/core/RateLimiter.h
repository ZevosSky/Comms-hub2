/**
 * @file RateLimiter.h
 * @brief Sliding-window limiter keyed by source. Bounded: idle keys are dropped, so it cannot grow for ever.
 */
#pragma once

#include <QHash>
#include <QList>
#include <QString>

namespace hub
{

class RateLimiter
{
public:
    RateLimiter(int count, qint64 windowMs) : m_count(count), m_windowMs(windowMs) {}

    bool take(const QString& key, qint64 nowMs)
    {
        if (m_hits.size() > 200)
        {
            m_hits.removeIf([&](auto it) { return it.value().isEmpty() || nowMs - it.value().last() >= m_windowMs; });
        }
        QList<qint64>& hits = m_hits[key];
        hits.removeIf([&](qint64 at) { return nowMs - at >= m_windowMs; });
        if (hits.size() >= m_count) { return false; }
        hits.append(nowMs);
        return true;
    }

    void forget(const QString& key) { m_hits.remove(key); }

private:
    int m_count;
    qint64 m_windowMs;
    QHash<QString, QList<qint64>> m_hits;
};

} // namespace hub
