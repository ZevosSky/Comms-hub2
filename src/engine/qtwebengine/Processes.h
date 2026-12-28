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

/**
 * Whether Qt and the engine draw by themselves instead of through OpenGL. Without a graphics card OpenGL is only simulated, by
 * a compiler and renderer of more than 100 MB inside this process. In doubt, or when the user has chosen, it stays with OpenGL.
 * `devices` is /dev. For the time before the QApplication: later the environment tells nothing any more.
 */
bool usesSoftwareDrawing(const QString& devices);

/** Takes out of the environment what prepareProcess() put there for the start: programs opened from here must not inherit it. */
void clearStartEnvironment();

/** Every running engine helper this process started, directly or not. Finished ones are left out. */
QList<qint64> engineProcessIds();

} // namespace hub
