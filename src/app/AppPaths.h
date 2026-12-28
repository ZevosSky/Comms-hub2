/**
 * @file AppPaths.h
 * @brief Where settings, icons and browser profiles live, and the Electron version's folder they are imported from.
 */
#pragma once

#include <QString>

namespace hub
{

struct AppPaths
{
    QString data;     ///< Holds hub-config.json, icons/ and profiles/. Private to the user.
    QString electron; ///< The Electron version's folder. Only ever read. Empty: nothing to import.

    QString profiles() const { return data + QStringLiteral("/profiles"); }

    /** "Comms Hub Native" under the user's configuration folder. Needs QCoreApplication::applicationName(). */
    static AppPaths standard();
    /** A folder picked on the command line: a separate profile that never imports anything. */
    static AppPaths custom(const QString& folder);

    /** Creates the data folder for this user only. Returns an error to show, or an empty string. */
    QString prepare() const;
    /**
     * Deletes what crashes of ours have left in the data folder, because there is a piece of our memory in it. Only while no other
     * copy uses it. `isOurs`: false for a folder that the user has named, which may have had other things in it before.
     */
    void discardDumps(bool isOurs) const;
};

} // namespace hub
