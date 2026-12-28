/**
 * @file Copy.h
 * @brief This copy of the program: how it came onto this PC, where its files lie, and whether its version has shown yet that it runs.
 *
 * Without Qt. On Windows the installer puts versions side by side, and the starter (src/starter) loads the one that counts. On Linux
 * the archive exchanges its whole folder, first thing in main(). Packages leave both to the package manager.
 */
#pragma once

#include "update/Disk.h"

namespace hub::update
{

struct Copy
{
    enum class Kind
    {
        Foreign,                                            ///< Built by somebody himself, from a distribution, or the .zip.
        Installer,                                          ///< Windows, in the user's own programs.
        Archive,                                            ///< The .tar.gz, wherever the user has unpacked it.
        Deb,
        Rpm
    };
    Kind kind = Kind::Foreign;
    Path root;                                              ///< Where the state is. Windows: the starter's folder. Linux: the one above bin.
    Path folder;                                            ///< Of this version. On Linux the same.
    Path hidden;                                            ///< Archive: where the other version lies, "<above root>/.<name>.update".

    bool hasState() const { return kind == Kind::Installer || kind == Kind::Archive; }
};

/** Asked once and then known: the names of the folders may change while the program runs. */
const Copy& ownCopy();

// What the program says about its first starts. Nothing happens in a copy without a state, or in one that has run well already.
bool isOnTrial();
void ranWell();
/** This start has said nothing: it ended in good order before it could show that it runs. */
void saidNothing();
#ifdef _WIN32
void setCounted(bool isCounted);                            ///< Whether the starter has counted this start as a try.
#endif
/** This version will not do, so the next start goes back. False: there is nothing to go back to. */
bool giveUp();

#ifndef _WIN32
/** For tests, which build such folders themselves. */
Copy copyAt(const Path& program);
/** Exchanges two folders on one disk in a single step. False where the disk or the system cannot do that. */
bool exchange(const Path& one, const Path& other);
/** The user's own, no link, and nobody else can write there. */
bool isPrivateFolder(const Path& path);
/**
 * First thing in main(), before any file is opened. Puts a prepared version in the place of this one, or the old one back if this one
 * has failed too often, and starts it: then this does not return. Counts the try otherwise. A prepared version that does not even
 * say its number is marked as failed, and this one goes on.
 */
void startWhatCounts(char** arguments, const char* ownVersion);
#endif

} // namespace hub::update
