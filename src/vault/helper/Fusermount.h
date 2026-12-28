/**
 * @file Fusermount.h
 * @brief fusermount3, the system's program that may mount a folder for an ordinary user (package fuse3).
 */
#pragma once

#include "vault/MountTalk.h"

#include <string>

namespace hub::fusermount
{

struct Mounted
{
    mount::Outcome outcome = mount::Outcome::Refused;
    int device = -1;                                        ///< The kernel's end, for FolderServer.
    std::string said;                                       ///< Why not, in its own words.
};

/** Only this user sees what is in there, and of all programs only those that FolderServer answers. */
Mounted mount(const char* place);
/** Now nobody can open anything there any more. What is open stays open and goes on being answered. */
bool takeAway(const char* place);

} // namespace hub::fusermount
