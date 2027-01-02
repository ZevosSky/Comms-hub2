/**
 * @file PanelModel.h
 * @brief What the settings panel shows: its sections, groups and items, in order, with their words. No widgets.
 *
 * The program owns this, and it is the same in every theme. A theme draws a panel::Content in any form it likes, finds
 * items by their id, and hands an item's Action back. Everything a widget may need is here as a finished text or as a
 * plain value; a view never looks into the HubSnapshot itself.
 */
#pragma once

#include "ui/HubUi.h"

#include <QHash>
#include <QVariant>
#include <QVector>

#include <optional>

namespace hub::panel
{

/** What pressing something does. Edit, Remove and a RenameFolder without a name need a window to ask in, so the view passes them up; see
 *  perform(). */
enum class Verb
{
    None,
    Open, Reload, Edit, OpenInBrowser, Hide, Show, Remove, Sleep, ResetPermissions, ClearData,
    AppPopups, UnreadCount, WhenUnused, TestAlert, Zoom, Move,
    AllPopups, IdleSleep, SleepAfter, SlowPages, Appearance, Theme, SystemTitleBar, DockHeight,
    EncryptSignIns, OpenedWith, ChangePassphrase, KeepRunning, AtLogin, InTray, AskDownloads, CheckForUpdates, OpenUpdate, InstallUpdate,
    RestartForUpdate, InstallUpdates,
    OpenProgram, RemoveProgram,
    Unfold, RenameFolder, DissolveFolder, IntoFolder, OutOfFolder
};

struct Action
{
    Verb verb = Verb::None;
    QString app {};             ///< The id of an app, a program or a folder, or empty.
    /** Switches: the new bool. Choices: the option's value. WhenUnused: always that, as an int. Steppers: -1, +1, or invalid for "back to normal".
     *  IntoFolder: the folder, or the app that makes a new one with it. */
    QVariant value {};
    bool operator==(const Action&) const = default;
};

/** A press on something. An empty text means there is none. */
struct Command
{
    QString text;
    Action action {};
    bool enabled = true;
    QString tip {};
    QString accessibleName {};  ///< Empty: the text says it all.
    bool operator==(const Command&) const = default;
};

struct Option
{
    QString text;               ///< "5 min". Also what a screen reader says.
    QVariant value;
    QString brief {};           ///< "5", for a theme that shows all options beside each other. Empty: the text.
    bool operator==(const Option&) const = default;
};

enum class Kind
{
    AppHeader,                  ///< The open app: service, text = name, detail = address, value = figures or trouble.
    Command,                    ///< `command` alone; the commands of the open app stand together.
    Switch,                     ///< text, on, action with the value to set next.
    Choice,                     ///< text, options, chosen; each option's action comes from choose().
    Stepper,                    ///< text, value, less, more and sometimes reset (a press on the value).
    Fact,                       ///< text, value or detail, and sometimes a command.
    App,                        ///< An awake app: text, badge, detail = reason, value and megabytes, sometimes a command.
    RestingApp,                 ///< Asleep, not opened or hidden: text, badge, sometimes a command.
    Note                        ///< A sentence.
};

struct Item
{
    QString id;                 ///< Stable, for example "app.zoom" or "apps.gmail". Unique in the content.
    Kind kind = Kind::Note;
    QString text {};
    QString detail {};          ///< Small, beside or below the text.
    QString value {};           ///< The answer at the right edge.
    QString badge {};           ///< "12", or empty.
    QString badgeText {};       ///< "12 unread".
    QString tip {};             ///< Of a choice only for a screen reader: what the chosen option means, which stands in the group's note.
    bool trouble = false;       ///< The detail (or the header's value) tells of something wrong.
    bool open = false;          ///< The app on the page.
    bool on = false;
    bool enabled = true;
    int megabytes = -1;         ///< The bare figure behind `value`, for themes that draw amounts. -1: none.
    QVector<Option> options {};
    int chosen = -1;
    QString unit {};            ///< "min", once for all brief options.
    Command command {};
    Command less {};
    Command more {};
    Command reset {};
    Action action {};           ///< A click on the item itself: opens the app, or turns the switch.
    std::optional<Service> service {}; ///< For the icon and the app's colour.

    Action choose(int option) const; ///< The action that makes this option the chosen one.
    bool operator==(const Item&) const = default;
};

struct Group
{
    QString id;
    QString title {};           ///< May be empty.
    QString aside {};           ///< Small, beside the title: "sleep after 10 min", "no alerts".
    QString note {};            ///< One explanation below the rows.
    QVector<Item> items {};
    bool operator==(const Group&) const = default;
};

struct Section
{
    QString id;                 ///< "app", "apps", "settings".
    QString title;
    QString total {};           ///< "789", opposite the title.
    QString unit {};            ///< "MB in use".
    int megabytes = -1;
    QVector<Group> groups {};
    bool operator==(const Section&) const = default;
};

struct Content
{
    QVector<Section> sections;
    QVector<const Item*> items() const;                     ///< All of them, in their order.
    const Item* find(const QString& id) const;
    const Group* findGroup(const QString& id) const;
    bool operator==(const Content&) const = default;
};

/**
 * Turns snapshots into content. It lives as long as the panel is open, because the order of the awake apps does: largest
 * memory first when the panel opens and again when an app comes, goes or changes its group, but never because of a new
 * measurement, so no row moves away under the pointer. A change of the theme keeps it.
 *
 * Figures one compares stand still as well: a new measurement replaces a shown one only when it differs by more than 5 %
 * and 8 MB. The total is the sum of what is shown, so an app that falls asleep leaves the list and the total together.
 */
class Model
{
public:
    /** The themes to choose from; the model does not know the table itself. */
    explicit Model(QVector<Option> themes) : m_themes(std::move(themes)) {}

    bool update(const HubSnapshot& snapshot);   ///< False when nothing a view shows has changed.
    const Content& content() const { return m_content; }

private:
    void measure(const HubSnapshot& snapshot);
    int figure(const ServiceRow& row) const { return m_figures.value(row.service.id, -1); }
    Section appSection(const HubSnapshot& snapshot) const;
    Section appsSection(const HubSnapshot& snapshot);
    Section settingsSection(const HubSnapshot& snapshot) const;

    QVector<Option> m_themes;
    QString m_membership;                       ///< Which app stands in which group. The order is made anew when it changes.
    QHash<QString, int> m_rank;
    QHash<QString, int> m_figures;              ///< MB as they are shown, by app; the program itself under an empty id.
    bool m_summed = false;                      ///< There has been a total. From then on there always is one.
    Content m_content;
};

/** Does it, by the newest snapshot: a step counts from the value as it is now. False for None and for what has to be asked first. */
bool perform(const Action& action, const HubSnapshot& snapshot, HubActions& actions);

/** The next height of the dock, on whole steps. */
int stepDockHeight(int height, int direction);

} // namespace hub::panel
