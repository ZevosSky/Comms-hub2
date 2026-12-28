/**
 * @file DownloadGate.h
 * @brief How many files an app's pages may save by themselves. When nobody has used the pages lately it is one of the app's own and
 *        one of strangers; what more there is waits for the user. Files from other sites have a limit even while somebody works
 *        there: a stranger's frame sees no click, but the engine doesn't say that it was the frame.
 */
#pragma once

#include "core/RateLimiter.h"

#include <QHash>
#include <QSet>
#include <QString>

#include <utility>

namespace hub
{

class DownloadGate
{
public:
    static constexpr int MaxStrangers = 20;

    /** `sender`: the site the file comes from, empty for the app's own. `isUnasked`: nobody has used the app's pages lately. */
    bool admit(const QString& serviceId, const QString& sender, bool isUnasked, qint64 nowMs)
    {
        if (isAllowed(serviceId, sender)) { return true; }
        const bool isOwn = sender.isEmpty();
        Page& page = m_pages[serviceId];
        // Counted apart, or a stranger could use up what the app itself may save.
        if (std::exchange(isOwn ? page.isOwnSpent : page.isStrangersSpent, isUnasked) && isUnasked) { return false; }
        return isOwn || m_strangers.take(serviceId, nowMs);
    }

    /** The user has said yes to this sender. As in a browser it holds until another page comes. */
    void allow(const QString& serviceId, const QString& sender) { m_pages[serviceId].allowed.insert(sender); }

    bool isAllowed(const QString& serviceId, const QString& sender) const { return m_pages.value(serviceId).allowed.contains(sender); }

    /** Another page, which may save files of its own. */
    void newPage(const QString& serviceId) { m_pages.remove(serviceId); }

private:
    struct Page
    {
        bool isOwnSpent = false;       ///< The one without a click.
        bool isStrangersSpent = false;
        QSet<QString> allowed;
    };

    QHash<QString, Page> m_pages;
    RateLimiter m_strangers { MaxStrangers, 600000 };
};

} // namespace hub
