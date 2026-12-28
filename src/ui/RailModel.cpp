/**
 * @file RailModel.cpp
 * @brief Tiles and menus of the rail and the dock. See RailModel.h.
 */
#include "ui/RailModel.h"

#include "core/Badges.h"
#include "ui/Words.h"

#include <algorithm>

namespace hub::rail
{

using namespace Qt::StringLiterals;
using panel::Verb;

QVector<Tile> tiles(const HubSnapshot& snapshot)
{
    QVector<Tile> result;
    for (const ServiceRow& row : snapshot.services)
    {
        if (!row.service.enabled) { continue; }
        const words::Condition now = words::condition(row);
        const bool signedOutAsleep = now == words::Condition::SignedOut && !row.state.hasView;
        result.append({ .service = row.service, .badge = row.badge > 0 ? badges::format(row.badge) : QString(),
                        .open = row.service.id == snapshot.activeId, .resting = words::isResting(now) || signedOutAsleep,
                        .loading = now == words::Condition::Loading, .trouble = words::isTrouble(now), .description = words::describe(row) });
    }
    return result;
}

QVector<MenuEntry> menu(const HubSnapshot& snapshot, const QString& id)
{
    const ServiceRow* row = snapshot.find(id);
    if (!row) { return {}; }
    const Service& service = row->service;
    const bool open = id == snapshot.activeId;
    const bool loaded = row->state.hasView;
    const QString lost = open ? QString() : words::wouldLose(*row);
    QVector<MenuEntry> entries {
        { .text = u"Reload"_s, .action = { Verb::Reload, id }, .enabled = loaded || open },
        { .text = lost.isEmpty() ? u"Sleep"_s : u"Can't sleep: "_s + lost, .action = { Verb::Sleep, id }, .enabled = loaded && !open && lost.isEmpty() },
        {},
        { .text = u"Stay awake for alerts"_s, .action = { Verb::StayAwake, id, !service.keepAlive }, .checked = service.keepAlive },
        { .text = u"Pop-up alerts"_s, .action = { Verb::AppPopups, id, !service.notifications.desktopEnabled }, .checked = service.notifications.desktopEnabled },
        {},
        { .text = u"Edit…"_s, .action = { Verb::Edit, id } },
        { .text = u"Open in browser"_s, .action = { Verb::OpenInBrowser, id } },
    };
    if (row->hasRememberedPermissions) { entries.append({ .text = u"Reset site permissions"_s, .action = { Verb::ResetPermissions, id } }); }
    entries.append(MenuEntry {});
    entries.append(service.builtIn ? MenuEntry { .text = u"Hide"_s, .action = { Verb::Hide, id } }
                                   : MenuEntry { .text = u"Remove…"_s, .action = { Verb::Remove, id } });
    return entries;
}

QString moreApps(int unread)
{
    return unread > 0 ? u"More apps: "_s + badges::format(unread) + u" unread"_s : u"More apps"_s;
}

QString openDock(int unread)
{
    return unread > 0 ? u"Open Comms Hub dock: "_s + badges::format(unread) + u" unread"_s : u"Open Comms Hub dock"_s;
}

int unread(const HubSnapshot& snapshot)
{
    int sum = 0;
    for (const ServiceRow& row : snapshot.services) { sum += row.service.enabled ? std::max(0, row.badge) : 0; }
    return sum;
}

} // namespace hub::rail
