/**
 * @file RailModel.h
 * @brief What the rail and the dock's strip show for each app, and an app's right-click menu. No widgets.
 *
 * The program owns this, and it is the same in every theme. Order, reordering and the keyboard are in ServiceList, which
 * every theme uses too: a theme only paints a tile.
 */
#pragma once

#include "ui/PanelModel.h"

#include <vector>

namespace hub::rail
{

/** One app, or a folder. The mark of trouble gives way to nothing; a count and an "!" can stand on the same icon. */
struct Tile
{
    /** Of a program only its id, its name and its picture. Of a folder only its id; if the open app is in it the rest is that one's, because the
     *  mark has its colour. */
    Service service;
    QString badge;                  ///< "12", "99+", or empty.
    int unread = 0;                 ///< The same as a number.
    bool open = false;              ///< Or a closed folder with the open app in it.
    bool resting = false;           ///< Asleep or not opened yet.
    bool loading = false;
    bool trouble = false;
    bool isProgram = false;         ///< Another program. A press starts it, and nothing else is ever told about it.
    QString description;            ///< Tooltip and accessible name: "Discord: 12 unread".
    QString tip {};                 ///< Only for a folder: its name or those of its apps, as the tooltip.
    QString folder {};              ///< The one it is or stands in.
    QVector<Service> apps {};       ///< Of a folder. Else empty.
    bool isUnfolded = false;        ///< A folder whose apps stand below it.
    bool isFolder() const { return !apps.isEmpty(); }
    bool operator==(const Tile&) const = default;
};

struct MenuEntry
{
    QString text;                   ///< Empty: a separator.
    panel::Action action {};
    bool enabled = true;
    std::optional<bool> checked {}; ///< Set for a switch.
    std::vector<MenuEntry> entries {}; ///< Of a menu beside this one.
};

/** The visible apps and the programs in rail order, and each folder before its apps. Those of a closed one are not there. */
QVector<Tile> tiles(const HubSnapshot& snapshot);
/** What becomes of `target` when `dropped` is let go on it. */
Tile joined(Tile target, const Tile& dropped);
QVector<MenuEntry> menu(const HubSnapshot& snapshot, const QString& id); ///< The panel's words for the same things.
/** "More apps", "More apps: 56 unread": for the arrow at the end of a list that is cut off. */
QString moreApps(int unread);
/** "Open Comms Hub dock: 8 unread": for the handle of the folded dock. */
QString openDock(int unread);
int unread(const HubSnapshot& snapshot);                                ///< In all visible apps together.

} // namespace hub::rail
