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

namespace hub
{
class HubApp;
}

namespace stress
{

/** Nothing slides, fades or loads. */
bool isAtRest(const hub::HubApp& hub);

/** Marks, page, title, boxes, windows, focus, texts and places. */
QList<Complaint> lookAround(const hub::HubApp& hub, const State& state);
/** Where the program has put its window by itself: with fresh settings all of it lies in the free part of the screen, beside the taskbar. */
QList<Complaint> lookAtFirstPlace(const hub::HubApp& hub);
/** Whether the file on the disk says what the program believes. */
QList<Complaint> lookAtSettingsFile(const hub::HubConfig& believed, const QString& dataFolder);
/** What has become more since `before`, in the same place with the same settings. */
QList<Complaint> compare(const Census& before, const Census& now);

} // namespace stress
