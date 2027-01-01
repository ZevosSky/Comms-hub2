/**
 * @file Disk.h
 * @brief The files of an update: exchanged whole or not at all, compared with the list they came with, and removed by that list.
 *
 * Without Qt, see State.h. Nothing here throws.
 */
#pragma once

#include "update/State.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace hub::update
{

using Path = std::filesystem::path;

/** Beside the starter, on Linux in the program's own folder. */
inline constexpr const char* StateFile = "state.txt";
/** In each version: "<SHA-256> <path>" for every file but itself. It comes last, so a folder without it is not finished. */
inline constexpr const char* ListFile = "files.txt";
/** The same list before that. By it a folder that was never finished can be cleared away. */
inline constexpr const char* EarlyListFile = "files.part";

std::optional<std::string> readText(const Path& file);
/** A new file first, on the disk, and then in the place of the old one in a single step. */
bool replaceText(const Path& file, const std::string& text);

State readState(const Path& root);
/** Reads, edits and writes with no other copy in between. `edit` returns false to leave everything as it is. */
bool changeState(const Path& root, const std::function<bool(State&)>& edit);

struct Listed
{
    std::string sha256;
    Path name;                                              ///< Below the folder. Never absolute, never out of it.
};
/** Empty when a line is damaged or leads out of the folder. */
std::optional<std::vector<Listed>> readList(const Path& listFile);

/** SHA-256 as 64 small letters and digits, or empty. Also sees to it that the file is on the disk and not only in the memory. */
using Digest = std::function<std::string(const Path&)>;
bool isWhole(const Path& folder, const Digest& digest);
/** Whether there is anything in the folder that its list does not name, such as a user's own files. */
bool hasForeignFiles(const Path& folder);

/**
 * Deletes what the list of this folder names, then the folders that are empty by then, and no more. `first` goes first: it is the file
 * that a running copy holds, and as long as it cannot be deleted, nothing is. What lies behind a link stays, and so does the folder then.
 */
bool removeVersion(const Path& folder, const Path& first);

} // namespace hub::update
