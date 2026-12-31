/**
 * @file Checks.h
 * @brief What has to be true whenever things have come to rest, whatever was pressed before.
 */
#pragma once

#include "State.h"
#include "Trace.h"

#include "core/Types.h"

#include <QList>
#include <QString>

#include <optional>

namespace hub
{
class HubApp;
}

namespace stress
{

class Input;

/** Nothing slides, fades or loads. */
bool isAtRest(const hub::HubApp& hub);

/** Marks, page, title, boxes, windows, focus, texts and places. `input` is asked where the system has the page. */
QList<Complaint> lookAround(const hub::HubApp& hub, const State& state, const Input& input);
/** So far over the edge the program leaves a window where the user has put it. The same as in core/Home.cpp. */
inline constexpr int EdgeSlack = 8;
/** Whether the main window lies in the free part of its screen, beside the taskbar, with its title bar and without the border around a system's
 *  frame. Nothing: it is not there, or fills the screen. */
std::optional<bool> isBesideTaskbar(const hub::HubApp& hub, int slack = EdgeSlack);
/** For a moment in which nobody but the program can have put its window there. `when` begins the sentence. */
QList<Complaint> lookAtPlace(const hub::HubApp& hub, const QString& when, int slack = EdgeSlack);
/** Whether the file on the disk says what the program believes. */
QList<Complaint> lookAtSettingsFile(const hub::HubConfig& believed, const QString& dataFolder);
/** What has become more since `before`, in the same place with the same settings. */
QList<Complaint> compare(const Census& before, const Census& now);

} // namespace stress
