/**
 * @file RailModel.h
 * @brief What the rail and the dock's strip show for each app, and an app's right-click menu. No widgets.
 *
 * The program owns this, and it is the same in every theme. Order, reordering and the keyboard are in ServiceList, which
 * every theme uses too: a theme only paints a tile.
 */
#pragma once

#include "ui/PanelModel.h"

namespace hub::rail
{

/** One app. The mark of trouble gives way to nothing; a count and an "!" can stand on the same icon. */
struct Tile
{
    Service service;                ///< Of a program only its id, its name and its picture.
    QString badge;                  ///< "12", "99+", or empty.
    bool open = false;
    bool resting = false;           ///< Asleep or not opened yet.
    bool loading = false;
    bool trouble = false;
    bool isProgram = false;         ///< Another program. A press starts it, and nothing else is ever told about it.
    QString description;            ///< Tooltip and accessible name: "Discord: 12 unread".
    bool operator==(const Tile&) const = default;
};

struct MenuEntry
{
    QString text;                   ///< Empty: a separator.
    panel::Action action {};
    bool enabled = true;
    std::optional<bool> checked {}; ///< Set for a switch.
};

QVector<Tile> tiles(const HubSnapshot& snapshot);                       ///< The visible apps and the programs, in rail order.
QVector<MenuEntry> menu(const HubSnapshot& snapshot, const QString& id); ///< The panel's words for the same things.
/** "More apps", "More apps: 56 unread": for the arrow at the end of a list that is cut off. */
QString moreApps(int unread);
/** "Open Comms Hub dock: 8 unread": for the handle of the folded dock. */
QString openDock(int unread);
int unread(const HubSnapshot& snapshot);                                ///< In all visible apps together.

} // namespace hub::rail
