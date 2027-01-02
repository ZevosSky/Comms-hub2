/**
 * @file PanelModel.cpp
 * @brief Content of the settings panel. See PanelModel.h.
 */
#include "ui/PanelModel.h"

#include "core/Badges.h"
#include "core/Catalog.h"
#include "core/Folders.h"
#include "core/Programs.h"
#include "ui/Format.h"
#include "ui/Words.h"

#include <QSet>

#include <algorithm>
#include <cmath>

namespace hub::panel
{

using namespace Qt::StringLiterals;
using words::Condition;

namespace
{

constexpr int SleepChoices[] = { 5, 10, 15, 30, 60 };
constexpr int SmallChange = 8;              // MB, or 5 %: a figure that differs by less stays.

Item switchItem(const QString& id, const QString& text, bool on, Verb verb, const QString& app = {}, const QString& tip = {})
{
    return { .id = id, .kind = Kind::Switch, .text = text, .tip = tip, .on = on, .action = { verb, app, !on } };
}

Item factItem(const QString& id, const QString& text, const QString& value)
{
    return { .id = id, .kind = Kind::Fact, .text = text, .value = value };
}

bool isTrouble(const UpdateInfo& update)
{
    using Status = UpdateInfo::Status;
    return update.status == Status::Failed || update.status == Status::InstallFailed || update.status == Status::Altered;
}

Command commandFor(const UpdateInfo& update)
{
    const Command releasePage { .text = u"Open release page"_s, .action = { Verb::OpenUpdate } };
    switch (update.status)
    {
    case UpdateInfo::Status::Available: return update.canInstall ? Command { .text = u"Install"_s, .action = { Verb::InstallUpdate } } : releasePage;
    case UpdateInfo::Status::InstallFailed: return releasePage;
    case UpdateInfo::Status::Ready: return { .text = words::restartLabel(update), .action = { Verb::RestartForUpdate } };
    case UpdateInfo::Status::Altered:                       // The page would lead to the same file.
    case UpdateInfo::Status::Fetching:
    case UpdateInfo::Status::Installing: return {};
    default: return { .text = u"Check now"_s, .action = { Verb::CheckForUpdates }, .enabled = update.status != UpdateInfo::Status::Checking };
    }
}

QString badgeText(const ServiceRow& row)
{
    return row.badge > 0 ? badges::format(row.badge) : QString();
}

QString namesOf(const QStringList& apps)
{
    QStringList names;
    for (const QString& app : apps) { names.append(format::singleLine(app, 80)); }
    return names.join(u", "_s);
}

/** The value of the option that is on now, or of the first one. */
int indexOf(const QVector<Option>& options, const QVariant& value)
{
    const auto at = std::ranges::find(options, value, &Option::value);
    return at == options.end() ? 0 : int(at - options.begin());
}

/** Whatever the state is, it is said. */
Group protectionGroup(const DiskProtection& now)
{
    Group group { .id = u"settings.protection"_s, .title = u"Sign-ins on this disk"_s, .note = words::protection(now) };
    if (now.state != DiskProtection::State::NotHere)
    {
        const bool isOn = now.doing == DiskProtection::Doing::SavesKey ? !now.isWanted() : now.isWanted() && !now.isLeaving; // As it was just asked for.
        Item encrypt = switchItem(u"settings.encrypt"_s, u"Encrypt sign-ins (trial)"_s, isOn, Verb::EncryptSignIns);
        encrypt.enabled = !now.isChanging && !now.isOnTrial;
        group.items.append(encrypt);
    }
    if (now.isOn())
    {
        const bool byPassphrase = now.key == DiskProtection::Key::Passphrase;
        const bool mayChange = !now.isChanging && !now.isOnTrial;
        Item opened { .id = u"settings.openedWith"_s, .kind = Kind::Choice, .text = u"Opened with"_s, .action = { Verb::OpenedWith } };
        opened.enabled = mayChange;
        opened.options = { { u"This computer"_s, false }, { u"Passphrase"_s, true } };
        opened.chosen = byPassphrase ? 1 : 0;
        group.items.append(opened);
        if (byPassphrase)
        {
            group.items.append({ .id = u"settings.passphrase"_s, .kind = Kind::Fact, .text = u"Passphrase"_s,
                .command = { .text = u"Change…"_s, .action = { Verb::ChangePassphrase }, .enabled = mayChange, .accessibleName = u"Change passphrase"_s } });
        }
    }
    else if (now.state != DiskProtection::State::Off) { group.items.append(factItem(u"settings.notEncrypted"_s, u"Not encrypted"_s, {})); }
    const auto list = [&](const QString& id, const QString& text, const QStringList& apps)
    {
        if (!apps.isEmpty()) { group.items.append({ .id = id, .kind = Kind::Fact, .text = text, .detail = namesOf(apps) }); }
    };
    list(u"settings.encrypting"_s, u"Being encrypted"_s, now.waiting);
    list(u"settings.leftOver"_s, u"Not encrypted yet"_s, now.left);
    list(u"settings.atQuit"_s, u"Encrypted when you quit"_s, now.atQuit);
    list(u"settings.elsewhere"_s, u"Never encrypted"_s, now.elsewhere);
    list(u"settings.unreadable"_s, u"Can't be opened"_s, now.unreadable);
    return group;
}

/** What an app does when nobody uses it: three words where it can be checked, otherwise the switch. rail::menu() offers the same. */
void addWhenUnused(Group& group, const ServiceRow& row, const Settings& settings)
{
    const Service& service = row.service;
    const WhenUnused now = catalog::whenUnused(service);
    if (catalog::canBeChecked(service))
    {
        Item way { .id = u"app.awake"_s, .kind = Kind::Choice, .text = u"When not in use"_s, .action = { Verb::WhenUnused, service.id } };
        way.options = { { u"Sleep"_s, int(WhenUnused::Sleep) }, { u"Check every 5 min"_s, int(WhenUnused::Check) },
                        { u"Stay awake"_s, int(WhenUnused::StayAwake) } };
        way.chosen = indexOf(way.options, int(now));
        way.tip = group.note = words::whenUnused(row, settings);
        group.items.append(way);
        return;
    }
    const bool isAwake = now == WhenUnused::StayAwake;
    Item awake { .id = u"app.awake"_s, .kind = Kind::Switch, .text = u"Stay awake for alerts"_s, .on = isAwake,
                 .action = { Verb::WhenUnused, service.id, int(isAwake ? WhenUnused::Sleep : WhenUnused::StayAwake) } };
    if (row.state.signedOut) { awake.tip = u"Signed out: no alerts until you sign in."_s; }
    else if (words::hasReminders(service)) { awake.tip = u"Without this, reminders wait while the app sleeps."_s; }
    group.items.append(awake);
}

/** They use no memory of ours, they do not sleep, and of their messages we know nothing. */
Group programsGroup(const QList<ProgramEntry>& entries)
{
    Group group { .id = u"apps.programs"_s, .title = u"Other programs"_s, .aside = u"in their own windows"_s };
    for (const ProgramEntry& entry : entries)
    {
        const programs::Program* const program = programs::byKey(entry.key);
        if (!program) { continue; }
        const QString id = programs::idOf(entry.key);
        group.items.append({ .id = u"apps."_s + id, .kind = Kind::App, .text = program->name,
            .command = { .text = u"Remove"_s, .action = { Verb::RemoveProgram, id }, .accessibleName = u"Remove "_s + program->name },
            .action = { Verb::OpenProgram, id }, .service = programs::picture(*program) });
    }
    return group;
}

} // namespace

// ------------------------------------------------------------------------------------------------------------ content

Action Item::choose(int option) const
{
    if (option < 0 || option >= options.size()) { return {}; }
    return { action.verb, action.app, options.at(option).value };
}

QVector<const Item*> Content::items() const
{
    QVector<const Item*> all;
    for (const Section& section : sections) { for (const Group& group : section.groups) { for (const Item& item : group.items) { all.append(&item); } } }
    return all;
}

const Item* Content::find(const QString& id) const
{
    const QVector<const Item*> all = items();
    const auto found = std::ranges::find(all, id, &Item::id);
    return found == all.end() ? nullptr : *found;
}

const Group* Content::findGroup(const QString& id) const
{
    for (const Section& section : sections)
    {
        for (const Group& group : section.groups) { if (group.id == id) { return &group; } }
    }
    return nullptr;
}

bool Model::update(const HubSnapshot& snapshot)
{
    measure(snapshot);
    Content next;
    const bool any = std::ranges::any_of(snapshot.services, [](const ServiceRow& row) { return row.service.enabled; });
    if (any) { next.sections.append(appSection(snapshot)); } // Without apps, the page says so and offers to add one.
    next.sections.append(appsSection(snapshot));
    next.sections.append(settingsSection(snapshot));
    if (next == m_content) { return false; }
    m_content = std::move(next);
    return true;
}

void Model::measure(const HubSnapshot& snapshot)
{
    QHash<QString, int> next;
    const auto take = [&](const QString& id, qint64 bytes)
    {
        const int now = format::megabytes(bytes);
        if (now < 0) { return; }
        const int shown = m_figures.value(id, -1);
        next.insert(id, shown >= 0 && std::abs(now - shown) <= std::max(shown / 20, SmallChange) ? shown : now);
    };
    qint64 pages = 0;
    for (const ServiceRow& row : snapshot.services)
    {
        take(row.service.id, row.memoryBytes);
        pages += std::max<qint64>(0, row.memoryBytes);
    }
    // A process that two apps share counts for both of them, but once in the total. The last figure takes the difference,
    // so that the column adds up.
    const qint64 itself = snapshot.shellMemoryBytes;
    const qint64 twice = snapshot.totalMemoryBytes < 0 ? 0 : std::clamp<qint64>(pages + itself - snapshot.totalMemoryBytes, 0, std::max<qint64>(0, itself));
    take({}, itself - twice);
    m_figures = std::move(next);
}

Section Model::appSection(const HubSnapshot& snapshot) const
{
    const ServiceRow* row = snapshot.find(snapshot.activeId);
    if (!row)
    {
        return { .id = u"app"_s, .title = {}, .groups = { { .id = u"app.none"_s, .items = {
            { .id = u"app.none"_s, .kind = Kind::Note, .text = u"No app is open. Choose one on the left."_s } } } } };
    }
    const Service& service = row->service;
    const QString& id = service.id;
    const QString name = format::singleLine(service.name);
    Section section { .id = u"app"_s, .title = name };

    const int mb = figure(*row);
    Item header { .id = u"app.header"_s, .kind = Kind::AppHeader, .text = name, .detail = format::shortHost(service.url),
                  .value = mb < 0 ? QString() : format::count(mb) + u" MB"_s, .tip = format::singleLine(service.url.toString(), 200), .megabytes = mb, .service = service };
    if (row->pageIsForeign) { header.detail = u"now on "_s + format::shortHost(row->pageOrigin); }
    const QString wrong = words::trouble(*row);
    if (!wrong.isEmpty())
    {
        header.value = wrong;
        header.trouble = true;
    }
    else if (words::condition(*row) == Condition::Loading) { header.value = u"loading…"_s; }
    section.groups.append({ .id = u"app.head"_s, .items = { header } });

    const auto command = [&](const char16_t* key, const QString& text, Verb verb)
    {
        return Item { .id = u"app."_s + QString(key), .kind = Kind::Command, .text = text, .command = { .text = text, .action = { verb, id } } };
    };
    // What acts on the page, "Reload" too, is in the title bar. A press on one of these takes nothing away.
    section.groups.append({ .id = u"app.commands"_s, .items = { command(u"edit", u"Edit"_s, Verb::Edit), command(u"browser", u"Open in browser"_s, Verb::OpenInBrowser),
                                                                command(u"test", u"Send test alert"_s, Verb::TestAlert) } });

    Group background { .id = u"app.background"_s, .title = u"Alerts and sleep"_s };
    // A switch that would do nothing is not shown as one.
    background.items.append(snapshot.settings.notificationsEnabled
        ? switchItem(u"app.popups"_s, u"Pop-up alerts"_s, service.notifications.desktopEnabled, Verb::AppPopups, id)
        : factItem(u"app.popups"_s, u"Pop-up alerts"_s, u"off for all apps"_s));
    background.items.append(badges::isCounted(service)
        ? switchItem(u"app.unread"_s, u"Unread count on the icon"_s, service.notifications.badgeEnabled, Verb::UnreadCount, id)
        : factItem(u"app.unread"_s, u"Unread count on the icon"_s, u"only new alerts"_s));
    addWhenUnused(background, *row, snapshot.settings);
    section.groups.append(background);

    const QStringList order = format::railIds(snapshot);
    const qsizetype place = order.indexOf(id);
    Group page { .id = u"app.page"_s };
    page.items.append({ .id = u"app.zoom"_s, .kind = Kind::Stepper, .text = u"Page zoom"_s,
        .value = QString::number(std::lround(service.zoom * 100)) + u'%',
        .less = { u"Zoom out"_s, { Verb::Zoom, id, -1 }, service.zoom > format::ZoomMinimum + 0.001 },
        .more = { u"Zoom in"_s, { Verb::Zoom, id, 1 }, service.zoom < format::ZoomMaximum - 0.001 },
        .reset = { u"Back to 100%"_s, { Verb::Zoom, id }, std::abs(service.zoom - 1.0) > 0.001 } });
    page.items.append({ .id = u"app.place"_s, .kind = Kind::Stepper, .text = u"Place in the rail"_s,
        .value = u"%1 of %2"_s.arg(place + 1).arg(order.size()),
        .less = { u"Move up"_s, { Verb::Move, id, -1 }, format::moveAmongVisible(snapshot, id, -1).has_value(), u"Move up (Alt+Up)"_s },
        .more = { u"Move down"_s, { Verb::Move, id, 1 }, format::moveAmongVisible(snapshot, id, 1).has_value(), u"Move down (Alt+Down)"_s } });
    if (row->hasRememberedPermissions)
    {
        page.items.append({ .id = u"app.permissions"_s, .kind = Kind::Fact, .text = u"Site permissions"_s,
            .command = { .text = u"Reset"_s, .action = { Verb::ResetPermissions, id }, .accessibleName = u"Reset site permissions"_s } });
    }
    // The user's own apps lose their data when they are removed.
    if (service.builtIn)
    {
        page.items.append({ .id = u"app.clear"_s, .kind = Kind::Fact, .text = u"Sign out and clear data"_s,
            .command = { .text = u"Clear…"_s, .action = { Verb::ClearData, id }, .accessibleName = u"Sign out of %1 and clear its data"_s.arg(name) } });
    }
    section.groups.append(page);

    // What takes the app away stands last and by itself, as in the right-click menu. One id for "Hide" and "Remove", so that
    // a theme places them alike.
    section.groups.append({ .id = u"app.leaving"_s, .items = {
        service.builtIn ? command(u"away", u"Hide"_s, Verb::Hide) : command(u"away", u"Remove"_s, Verb::Remove) } });
    return section;
}

Section Model::appsSection(const HubSnapshot& snapshot)
{
    QVector<const ServiceRow*> trouble, awake, checked, asleep, unopened, hidden;
    QString membership;
    for (const ServiceRow& row : snapshot.services)
    {
        const Condition now = words::condition(row);
        QVector<const ServiceRow*>& group = now == Condition::Hidden ? hidden : words::isTrouble(now) ? trouble
            : now == Condition::Checked ? checked : now == Condition::Asleep ? asleep : now == Condition::NotOpened ? unopened : awake;
        group.append(&row);
        // An app whose first measurement arrives counts as a change too, or it would stay at the end.
        membership += row.service.id + (&group == &trouble ? u":t"_s : &group == &awake ? u":a"_s : u":r"_s) + (row.memoryBytes >= 0 ? u"+ "_s : u" "_s);
    }
    if (membership != m_membership)
    {
        m_membership = membership;
        QVector<const ServiceRow*> bySize = trouble + awake;
        std::ranges::stable_sort(bySize, std::ranges::greater(), [this](const ServiceRow* row) { return figure(*row); });
        m_rank.clear();
        for (const ServiceRow* row : std::as_const(bySize)) { m_rank.insert(row->service.id, int(m_rank.size())); }
    }
    for (QVector<const ServiceRow*>* group : { &trouble, &awake })
    {
        std::ranges::stable_sort(*group, std::ranges::less(), [this](const ServiceRow* row) { return m_rank.value(row->service.id); });
    }

    Section section { .id = u"apps"_s, .title = u"Apps"_s };
    int shown = 0;
    const auto appItem = [&](const ServiceRow& row)
    {
        const bool open = row.service.id == snapshot.activeId;
        const int mb = figure(row);
        shown += std::max(0, mb);
        const QString name = format::singleLine(row.service.name);
        Item item { .id = u"apps."_s + row.service.id, .kind = Kind::App, .text = name, .detail = words::reason(row, open),
                    .value = mb < 0 ? QString() : format::count(mb), .badge = badgeText(row), .badgeText = words::describeBadge(row),
                    .trouble = words::isTrouble(words::condition(row)), .open = open, .megabytes = mb,
                    .action = { Verb::Open, row.service.id }, .service = row.service };
        const QString lost = open ? QString() : words::wouldLose(row);
        if (!lost.isEmpty())
        {
            // No command, but why there is none, also beside "signed out".
            if (!item.detail.endsWith(lost)) { item.detail += u", "_s + lost; }
        }
        else if (row.state.hasView && !open)
        {
            const QString then = row.isChecked ? words::checks(row) : u"no alerts until you open it"_s;
            item.command = { .text = u"Sleep"_s, .action = { Verb::Sleep, row.service.id },
                             .tip = u"Put "_s + name + u" to sleep: "_s + (mb < 0 ? QString() : u"frees "_s + format::count(mb) + u" MB, "_s) + then,
                             .accessibleName = u"Put "_s + name + u" to sleep"_s };
        }
        return item;
    };
    const auto restingItem = [&](const ServiceRow& row)
    {
        const QString name = format::singleLine(row.service.name);
        Item item { .id = u"apps."_s + row.service.id, .kind = Kind::RestingApp, .text = name, .badge = badgeText(row), .badgeText = words::describeBadge(row),
                    .action = { Verb::Open, row.service.id }, .service = row.service };
        if (row.isChecked && row.cantBeChecked && words::pause(row.checkPause).isEmpty()) { item.detail = words::checks(row); }
        if (!row.service.enabled)
        {
            item.badge = item.badgeText = QString(); // Nobody counts for it.
            item.action = {}; // It has no place on the page until it is shown again.
            item.command = { .text = u"Show"_s, .action = { Verb::Show, row.service.id }, .accessibleName = u"Show "_s + name };
        }
        return item;
    };
    const auto group = [&](const QString& id, const QString& title, const QString& aside, const QVector<const ServiceRow*>& rows, const auto& item)
    {
        Group made { .id = u"apps."_s + id, .title = title, .aside = aside };
        for (const ServiceRow* row : rows) { made.items.append(item(*row)); }
        return made;
    };

    if (!trouble.isEmpty()) { section.groups.append(group(u"trouble"_s, u"Not connected"_s, {}, trouble, appItem)); }
    Group lit = group(u"awake"_s, awake.isEmpty() ? QString() : u"Awake"_s,
                      snapshot.settings.memorySaver && !awake.isEmpty() ? u"sleep after %1 min"_s.arg(snapshot.settings.sleepAfterMinutes) : QString(), awake, appItem);
    if (const int itself = m_figures.value({}, -1); itself >= 0)
    {
        lit.items.append({ .id = u"apps.itself"_s, .kind = Kind::App, .text = u"Comms Hub itself"_s, .value = format::count(itself), .megabytes = itself });
        // The first sum waits until every page has been measured: a small one that grows tenfold in a moment looks like a leak.
        m_summed = m_summed || std::ranges::none_of(snapshot.services, [this](const ServiceRow& row)
        {
            return row.state.hasView && row.state.status != ServiceStatus::Error && figure(row) < 0;
        });
        if (m_summed)
        {
            const int total = shown + itself;
            section.total = format::count(total);
            section.unit = u"MB in use"_s;
            section.megabytes = total;
        }
    }
    if (!lit.items.isEmpty()) { section.groups.append(lit); }
    if (!checked.isEmpty())
    {
        const QString paused = words::pause(checked.front()->checkPause); // The same for all of them.
        section.groups.append(group(u"checked"_s, u"Checked"_s, paused.isEmpty() ? u"every 5 min, else asleep"_s : u"paused: "_s + paused, checked, restingItem));
    }
    if (!asleep.isEmpty()) { section.groups.append(group(u"asleep"_s, u"Asleep"_s, u"no alerts"_s, asleep, restingItem)); }
    if (!unopened.isEmpty()) { section.groups.append(group(u"unopened"_s, u"Not opened yet"_s, u"no alerts"_s, unopened, restingItem)); }
    if (!hidden.isEmpty()) { section.groups.append(group(u"hidden"_s, u"Hidden"_s, {}, hidden, restingItem)); }
    if (!snapshot.programs.isEmpty()) { section.groups.append(programsGroup(snapshot.programs)); }
    return section;
}

Section Model::settingsSection(const HubSnapshot& snapshot) const
{
    const Settings& settings = snapshot.settings;
    Section section { .id = u"settings"_s, .title = u"Settings"_s };

    Group background { .id = u"settings.background"_s, .title = u"Alerts and sleep"_s, .aside = u"all apps"_s,
        .note = u"Asleep, apps stay signed in but send no alerts unless they are checked. The open app, a call or an unsent message never sleeps."_s };
    background.items.append(switchItem(u"settings.popups"_s, u"Pop-up alerts, all apps"_s, settings.notificationsEnabled, Verb::AllPopups));
    background.items.append(switchItem(u"settings.sleep"_s, u"Put idle apps to sleep"_s, settings.memorySaver, Verb::IdleSleep));
    Item after { .id = u"settings.sleepAfter"_s, .kind = Kind::Choice, .text = u"Sleep after"_s, .enabled = settings.memorySaver, .unit = u"min"_s, .action = { Verb::SleepAfter } };
    for (const int minutes : SleepChoices) { after.options.append({ u"%1 min"_s.arg(minutes), minutes, QString::number(minutes) }); }
    after.chosen = indexOf(after.options, settings.sleepAfterMinutes);
    background.items.append(after);
    section.groups.append(background);
    if (snapshot.canSlowPages)
    {
        section.groups.append({ .id = u"settings.pace"_s,
            .note = u"5 pictures a second beside other work, GIFs too. Never slowed: calls, films, sound, messages."_s,
            .items = { switchItem(u"settings.slow"_s, u"Slow down unused pages"_s, settings.slowUnusedPages, Verb::SlowPages) } });
    }

    Group appearance { .id = u"settings.appearance"_s, .title = u"Appearance"_s, .note = format::singleLine(snapshot.dockNote) };
    Item colours { .id = u"settings.colours"_s, .kind = Kind::Choice, .text = u"Light or dark"_s, .action = { Verb::Appearance } };
    colours.options = { { u"System"_s, int(Appearance::System) }, { u"Light"_s, int(Appearance::Light) }, { u"Dark"_s, int(Appearance::Dark) } };
    colours.chosen = indexOf(colours.options, int(settings.appearance));
    appearance.items.append(colours);
    Item theme { .id = u"settings.theme"_s, .kind = Kind::Choice, .text = u"Theme"_s, .options = m_themes, .action = { Verb::Theme } };
    theme.chosen = indexOf(theme.options, settings.theme);
    if (m_themes.size() > 1) { appearance.items.append(theme); }
    section.groups.append(appearance);
    if (snapshot.protection.state != DiskProtection::State::Unknown) { section.groups.append(protectionGroup(snapshot.protection)); }

    Group window { .id = u"settings.window"_s, .title = u"Window and dock"_s };
    window.items.append(switchItem(u"settings.titleBar"_s, u"Use the system's title bar"_s, settings.systemTitleBar, Verb::SystemTitleBar));
    if (snapshot.dockSupported)
    {
        window.items.append({ .id = u"settings.dockHeight"_s, .kind = Kind::Stepper, .text = u"Dock height"_s, .value = u"%1 px"_s.arg(settings.dockHeight),
            .tip = u"%1 to %2 px"_s.arg(format::DockHeightMinimum).arg(format::DockHeightMaximum),
            .less = { u"Lower"_s, { Verb::DockHeight, {}, -1 }, settings.dockHeight > format::DockHeightMinimum },
            .more = { u"Higher"_s, { Verb::DockHeight, {}, 1 }, settings.dockHeight < format::DockHeightMaximum } });
    }
    else
    {
        window.items.append(factItem(u"settings.dockHeight"_s, u"Dock height"_s, snapshot.dockUnavailableReason.isEmpty()
            ? u"The floating dock is not available on this desktop."_s : format::singleLine(snapshot.dockUnavailableReason)));
    }
    section.groups.append(window);

    Group starting { .id = u"settings.starting"_s, .title = u"Starting and closing"_s, .note = words::closing(settings) };
    starting.items.append(switchItem(u"settings.keepRunning"_s, u"Keep running when closed"_s, settings.closeToTray, Verb::KeepRunning));
    starting.items.append(snapshot.autostartSupported
        ? switchItem(u"settings.atLogin"_s, u"Start at login"_s, settings.launchAtLogin, Verb::AtLogin)
        : factItem(u"settings.atLogin"_s, u"Start at login"_s, u"not available here"_s));
    starting.items.append(switchItem(u"settings.inTray"_s, u"Start in the tray"_s, settings.startMinimized, Verb::InTray));
    section.groups.append(starting);

    Group downloads { .id = u"settings.downloads"_s, .note = settings.askWhereToSave ? QString() : u"Downloads go to the Downloads folder."_s };
    downloads.items.append(switchItem(u"settings.askDownloads"_s, u"Ask where to save downloads"_s, settings.askWhereToSave, Verb::AskDownloads));
    section.groups.append(downloads);

    const UpdateInfo& update = snapshot.update;
    Item version { .id = u"settings.version"_s, .kind = Kind::Fact, .text = snapshot.version.isEmpty() ? u"Version"_s : u"Version "_s + snapshot.version,
                   .detail = words::update(update), .tip = format::singleLine(update.message), .trouble = isTrouble(update) };
    version.command = commandFor(update);
    Group about { .id = u"settings.version"_s, .note = format::singleLine(snapshot.engine), .items = { version } };
    if (update.isByItself)
    {
        about.items.append(switchItem(u"settings.installUpdates"_s, u"Install updates by themselves"_s, settings.installUpdates, Verb::InstallUpdates, {},
                                      u"A new version is fetched and checked in the background. It starts with the next start."_s));
    }
    if (snapshot.engineLacksFixes)
    {
        about.items.append({ .id = u"settings.engine"_s, .kind = Kind::Fact, .text = u"Web engine"_s, .detail = words::engineLacksFixes(),
                             .tip = words::engineAdvice(), .trouble = true });
    }
    section.groups.append(about);
    return section;
}

// ------------------------------------------------------------------------------------------------------------ actions

int stepDockHeight(int height, int direction)
{
    constexpr int Step = format::DockHeightStep;
    const int next = direction > 0 ? (height / Step + 1) * Step : (height - 1) / Step * Step;
    return std::clamp(next, format::DockHeightMinimum, format::DockHeightMaximum);
}

bool perform(const Action& action, const HubSnapshot& snapshot, HubActions& actions)
{
    const QString& id = action.app;
    const bool on = action.value.toBool();
    const auto change = [&](auto edit)
    {
        Settings settings = snapshot.settings;
        edit(settings);
        if (settings != snapshot.settings) { actions.changeSettings(settings); }
    };
    const auto alerts = [&](auto edit)
    {
        const ServiceRow* row = snapshot.find(id);
        if (!row) { return; }
        NotificationSettings settings = row->service.notifications;
        edit(settings);
        actions.setServiceNotifications(id, settings);
    };
    const auto changeFolder = [&](const auto& edit)
    {
        QList<Folder> folders = snapshot.folders;
        for (Folder& folder : folders) { if (folder.id == id) { edit(folder); } }
        actions.setFolders(folders, {});
    };
    switch (action.verb)
    {
    case Verb::None:
    case Verb::Edit:
    case Verb::Remove: return false;
    case Verb::Open: actions.selectService(id); break;
    case Verb::Reload:
        if (id == snapshot.activeId) { actions.reload(false); }
        else { actions.reloadService(id); }
        break;
    case Verb::OpenInBrowser: actions.openInBrowser(id); break;
    case Verb::Hide: actions.setServiceEnabled(id, false); break;
    case Verb::Show: actions.setServiceEnabled(id, true); break;
    case Verb::Sleep: actions.sleepService(id); break;
    case Verb::ResetPermissions: actions.resetPermissions(id); break;
    case Verb::ClearData: actions.clearData(id); break;
    case Verb::AppPopups: alerts([&](NotificationSettings& settings) { settings.desktopEnabled = on; }); break;
    case Verb::UnreadCount: alerts([&](NotificationSettings& settings) { settings.badgeEnabled = on; }); break;
    case Verb::WhenUnused: actions.setWhenUnused(id, static_cast<WhenUnused>(action.value.toInt())); break;
    case Verb::TestAlert: actions.sendTestAlert(id); break;
    case Verb::Zoom:
        if (const ServiceRow* row = snapshot.find(id))
        {
            const double next = action.value.isValid() ? format::stepZoom(row->service.zoom, action.value.toInt()) : 1.0;
            if (std::abs(next - row->service.zoom) > 0.001) { actions.setZoom(id, next); }
        }
        break;
    case Verb::Move:
        if (const auto order = format::moveAmongVisible(snapshot, id, action.value.toInt())) { actions.reorderServices(*order); }
        break;
    case Verb::AllPopups: change([&](Settings& settings) { settings.notificationsEnabled = on; }); break;
    case Verb::IdleSleep: change([&](Settings& settings) { settings.memorySaver = on; }); break;
    case Verb::SleepAfter: change([&](Settings& settings) { settings.sleepAfterMinutes = action.value.toInt(); }); break;
    case Verb::SlowPages: change([&](Settings& settings) { settings.slowUnusedPages = on; }); break;
    case Verb::Appearance: change([&](Settings& settings) { settings.appearance = static_cast<Appearance>(action.value.toInt()); }); break;
    case Verb::Theme: change([&](Settings& settings) { settings.theme = action.value.toString(); }); break;
    case Verb::SystemTitleBar: change([&](Settings& settings) { settings.systemTitleBar = on; }); break;
    case Verb::DockHeight: change([&](Settings& settings) { settings.dockHeight = stepDockHeight(settings.dockHeight, action.value.toInt()); }); break;
    case Verb::EncryptSignIns: actions.encryptSignIns(on); break;
    case Verb::OpenedWith:
        if (on != (snapshot.protection.key == DiskProtection::Key::Passphrase)) { actions.askForPassphrase(on ? PassphraseStep::Set : PassphraseStep::Remove); }
        break;
    case Verb::ChangePassphrase: actions.askForPassphrase(PassphraseStep::Change); break;
    case Verb::KeepRunning: change([&](Settings& settings) { settings.closeToTray = on; }); break;
    case Verb::AtLogin: change([&](Settings& settings) { settings.launchAtLogin = on; }); break;
    case Verb::InTray: change([&](Settings& settings) { settings.startMinimized = on; }); break;
    case Verb::AskDownloads: change([&](Settings& settings) { settings.askWhereToSave = on; }); break;
    case Verb::CheckForUpdates: actions.checkForUpdates(); break;
    case Verb::OpenUpdate: actions.openUpdatePage(); break;
    case Verb::InstallUpdate: actions.installUpdate(); break;
    case Verb::RestartForUpdate: actions.restartForUpdate(); break;
    case Verb::InstallUpdates: change([&](Settings& settings) { settings.installUpdates = on; }); break;
    case Verb::OpenProgram: actions.openProgram(id); break;
    case Verb::RemoveProgram: actions.removeProgram(id); break;
    case Verb::Unfold: changeFolder([&](Folder& folder) { folder.isOpen = on; }); break;
    case Verb::RenameFolder:
        if (!action.value.isValid()) { return false; }
        changeFolder([&](Folder& folder) { folder.name = action.value.toString(); });
        break;
    case Verb::DissolveFolder: changeFolder([](Folder& folder) { folder.apps.clear(); }); break;
    case Verb::IntoFolder:
        if (const auto next = format::join(snapshot, id, action.value.toString())) { actions.setFolders(next->folders, next->ids); }
        break;
    case Verb::OutOfFolder:
        if (const Folder* const folder = folders::holding(snapshot.folders, id))
        {
            const QStringList order = format::railIds(snapshot);
            const auto next = format::drop(snapshot, id, order.value(order.indexOf(folder->apps.last()) + 1));
            if (next) { actions.setFolders(next->folders, next->ids); }
        }
        break;
    }
    return true;
}

} // namespace hub::panel
