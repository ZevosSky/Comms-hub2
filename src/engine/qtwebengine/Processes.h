/**
 * @file Processes.h
 * @brief What the engine needs from the operating system: a working sandbox, and the list of its helper processes.
 */
#pragma once

#include <QList>
#include <QString>

namespace hub
{

/** Empty when Chromium's sandbox can start here. Else why not, ready to show: without this check the engine aborts. */
QString sandboxProblem();

/** Every running engine helper this process started, directly or not. Finished ones are left out. */
QList<qint64> engineProcessIds();

} // namespace hub
