/**
 * @file RailModel.cpp
 * @brief Tiles and menus of the rail and the dock. See RailModel.h.
 */
#include "ui/RailModel.h"

#include "core/Badges.h"
#include "core/Catalog.h"
#include "core/Folders.h"
#include "core/Programs.h"
#include "ui/Format.h"
#include "ui/Words.h"

#include <algorithm>

namespace hub::rail
{

using namespace Qt::StringLiterals;
using panel::Verb;

namespace
{

Tile tileOf(const HubSnapshot& snapshot, const QString& id)
{
    const ServiceRow* const row = snapshot.find(id);
    if (!row)
    {
        const programs::Program& program = *programs::byId(id);
        return { .service = programs::picture(program), .badge = {}, .isProgram = true, .description = words::describe(program) };
    }
    const words::Condition now = words::condition(*row);
    const bool signedOutAsleep = now == words::Condition::SignedOut && !row->state.hasView;
    return { .service = row->service, .badge = row->badge > 0 ? badges::format(row->badge) : QString(), .unread = std::max(0, row->badge),
             .open = id == snapshot.activeId, .resting = words::isResting(now) || signedOutAsleep,
             .loading = now == words::Condition::Loading, .trouble = words::isTrouble(now), .description = words::describe(*row) };
}

QString nameOf(const HubSnapshot& snapshot, const Folder& folder)
{
    if (const QString name = format::singleLine(folder.name); !name.isEmpty()) { return name; }
    QStringList names;
    for (const QString& id : folder.apps) { names.append(format::singleLine(tileOf(snapshot, id).service.name)); }
    return names.join(u", "_s);
}

QString shortened(const QString& text)
{
    constexpr int Most = 40;
    return text.size() > Most ? format::singleLine(text, Most - 1) + u'…' : text;
}

/** Open it shows nothing of its apps, because they do that themselves. */
Tile headOf(const HubSnapshot& snapshot, const Folder& folder)
{
    Tile head { .service = {}, .badge = {}, .resting = !folder.isOpen, .description = {}, .tip = nameOf(snapshot, folder), .folder = folder.id,
                .isUnfolded = folder.isOpen };
    QStringList marks;
    for (const QString& id : folder.apps)
    {
        const Tile tile = tileOf(snapshot, id);
        head.apps.append(tile.service);
        if (folder.isOpen) { continue; }
        head.unread += tile.unread;
        head.resting = head.resting && tile.resting;
        if (tile.trouble) { marks.append(tile.description); }
        if (!tile.open) { continue; }
        head.open = true;
        head.service = tile.service;
    }
    head.service.id = folder.id;
    head.badge = head.unread > 0 ? badges::format(head.unread) : QString();
    head.trouble = !marks.isEmpty();
    head.description = words::describe(folder, head.tip, head.unread, marks);
    return head;
}

/** Which folders an app or a program can go into, and out of which. */
void addFolderEntries(QVector<MenuEntry>& entries, const HubSnapshot& snapshot, const QString& id)
{
    const Folder* const own = folders::holding(snapshot.folders, id);
    std::vector<MenuEntry> into;
    for (const Folder& folder : snapshot.folders)
    {
        if (&folder == own) { continue; }
        into.push_back({ .text = format::menuText(shortened(nameOf(snapshot, folder))), .action = { Verb::IntoFolder, id, folder.id } });
    }
    const size_t known = into.size();
    for (const QString& other : format::railIds(snapshot))
    {
        if (other == id || folders::holding(snapshot.folders, other)) { continue; }
        if (into.size() == known)
        {
            if (known > 0) { into.push_back({}); }
            into.push_back({ .text = u"New folder with"_s, .enabled = false }); // A heading. One alone makes no folder.
        }
        into.push_back({ .text = format::menuText(tileOf(snapshot, other).service.name), .action = { Verb::IntoFolder, id, other } });
    }
    if (!into.empty()) { entries.append({ .text = u"Put into a folder"_s, .entries = into }); }
    if (own) { entries.append({ .text = u"Take out of the folder"_s, .action = { Verb::OutOfFolder, id } }); }
}

} // namespace

QVector<Tile> tiles(const HubSnapshot& snapshot)
{
    QVector<Tile> result;
    for (const QString& id : format::railIds(snapshot))
    {
        const Folder* const folder = folders::holding(snapshot.folders, id);
        if (folder && id == folder->apps.first()) { result.append(headOf(snapshot, *folder)); }
        if (folder && !folder->isOpen) { continue; }
        result.append(tileOf(snapshot, id));
        if (folder) { result.last().folder = folder->id; }
    }
    return result;
}

Tile joined(Tile target, const Tile& dropped)
{
    if (target.apps.isEmpty()) { target.apps.append(target.service); }
    target.apps.append(dropped.service);
    target.folder = u"new"_s;
    target.loading = false;
    return target;
}

QVector<MenuEntry> menu(const HubSnapshot& snapshot, const QString& id)
{
    if (const programs::Program* program = programs::byId(id))
    {
        QVector<MenuEntry> entries { { .text = u"Open "_s + program->name, .action = { Verb::OpenProgram, id } }, {} };
        addFolderEntries(entries, snapshot, id);
        entries.append({ .text = u"Remove"_s, .action = { Verb::RemoveProgram, id } });
        return entries;
    }
    if (folders::byId(snapshot.folders, id))
    {
        return { { .text = u"Rename…"_s, .action = { Verb::RenameFolder, id } },
                 { .text = u"Dissolve folder"_s, .action = { Verb::DissolveFolder, id } } };
    }
    const ServiceRow* row = snapshot.find(id);
    if (!row) { return {}; }
    const Service& service = row->service;
    const bool open = id == snapshot.activeId;
    const bool loaded = row->state.hasView;
    const QString lost = open ? QString() : words::wouldLose(*row);
    // A press on the one that is ticked lets the app sleep again.
    const auto unused = [&, now = catalog::whenUnused(service)](const QString& text, WhenUnused way)
    {
        return MenuEntry { .text = text, .action = { Verb::WhenUnused, id, int(now == way ? WhenUnused::Sleep : way) }, .checked = now == way };
    };
    QVector<MenuEntry> entries {
        { .text = u"Reload"_s, .action = { Verb::Reload, id }, .enabled = loaded || open },
        { .text = lost.isEmpty() ? u"Sleep"_s : u"Can't sleep: "_s + lost, .action = { Verb::Sleep, id }, .enabled = loaded && !open && lost.isEmpty() },
        {},
        unused(u"Stay awake for alerts"_s, WhenUnused::StayAwake),
        { .text = u"Pop-up alerts"_s, .action = { Verb::AppPopups, id, !service.notifications.desktopEnabled }, .checked = service.notifications.desktopEnabled },
        {},
        { .text = u"Edit…"_s, .action = { Verb::Edit, id } },
        { .text = u"Open in browser"_s, .action = { Verb::OpenInBrowser, id } },
    };
    if (catalog::canBeChecked(service)) { entries.insert(3, unused(u"Check every 5 min"_s, WhenUnused::Check)); } // Above "Stay awake for alerts".
    if (row->hasRememberedPermissions) { entries.append({ .text = u"Reset site permissions"_s, .action = { Verb::ResetPermissions, id } }); }
    addFolderEntries(entries, snapshot, id);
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
