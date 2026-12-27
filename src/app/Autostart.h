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

/** Adds or removes the login item. Returns an error to show, or an empty string. Adding it overrules what the user chose in
 *  the system's own settings, so look at item() first unless the user just asked for it here. */
QString setEnabled(bool enabled, const QString& program = programPath());

enum class Item { None, Off, Foreign, On };        ///< Foreign: it starts another program, such as an older copy of this one.
/** What the system will really do at the next sign-in. The user can switch an item off in the desktop's own settings. */
Item item(const QString& program = programPath());

} // namespace hub::autostart
