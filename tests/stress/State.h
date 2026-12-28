/**
 * @file State.h
 * @brief How the program stands at one moment, short enough for every line of the trace.
 */
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace hub
{
class HubApp;
class PageArea;
}

namespace stress
{

class Pages;

/** What the program holds, counted. After a rest in the same place it has to be the same again. */
struct Census
{
    int widgets = 0;
    int windows = 0;                                        ///< Top-level ones, also hidden ones.
    int moving = 0;                                         ///< Animations that run.
    int timers = 0;                                         ///< Of every object that can be reached from the program or a window.
    QHash<QString, int> kinds;                              ///< Widgets by class.
    QHash<QString, int> names;                              ///< Widgets by name. See nameOf().
    QStringList ticking;                                    ///< Whose timers, and how long.
    qint64 heap = 0;                                        ///< Bytes.
};

struct State
{
    QString open;                                           ///< The app that is selected.
    QStringList marked;                                     ///< Those that the rail or the strip shows as open.
    QString page;                                           ///< Whose page is on the screen, "-" for words in its place, or empty.
    QString title;                                          ///< The name in the title bar or the bubble.
    bool panel = false;
    bool find = false;
    QString mode;                                           ///< "full", "dock", "dock folded".
    QStringList windows;
    QStringList places;                                     ///< Of the windows and the screens, "main 20,20 1280x800".
    QStringList boxes;                                      ///< What the open questions ask.
    QString focus;
    QString grab;
    QString theme;                                          ///< "type dark 125".
    QStringList loaded;                                     ///< Apps with a page.
    Census census;
};

/** `hub`: null between two lives of the program. */
State stateOf(const hub::HubApp* hub, const Pages& pages);
QJsonObject toJson(const State& state);
Census census(const hub::HubApp* hub);
qint64 heapBytes();
/** The place for the page in the window that is in use, or null. */
hub::PageArea* pageArea(const hub::HubApp& hub);

} // namespace stress
