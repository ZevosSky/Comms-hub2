/**
 * @file Autostart.h
 * @brief Starts the app hidden when the user signs in: a desktop file on Linux, a Run value on Windows.
 */
#pragma once

#include <QString>

namespace hub::autostart
{

/** The program a login item should start. An AppImage runs from a folder that is gone after it exits, so it names itself. */
QString programPath();

/** One argument of a desktop file's Exec line: quoted, with both levels of escaping. Empty when it cannot be written. */
QString quoteExecArgument(const QString& argument);
QString desktopEntry(const QString& program);      ///< The whole Linux autostart file. Empty when `program` cannot be written.
QString runCommand(const QString& program);        ///< The Windows Run value: "C:\path\app.exe" --hidden

/** Adds or removes the login item. Returns an error to show, or an empty string. Call it only when the setting changed, so
 *  an item the user switched off in the system's own settings is not switched on again. */
QString setEnabled(bool enabled, const QString& program = programPath());
bool isEnabled();

} // namespace hub::autostart
