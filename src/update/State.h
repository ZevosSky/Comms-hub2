/**
 * @file State.h
 * @brief Which version starts next. One small text says it, and every step of an update is one exchange of that text.
 *
 * Pure functions without Qt: the starter for Windows has none.
 */
#pragma once

#include <string>
#include <string_view>

namespace hub::update
{

/** "2.1.0": three numbers and nothing else. */
bool isVersion(std::string_view text);
/** The folder of a version: "2.1.0", or "2.1.0_2" when that one was installed once more. Never a path. */
bool isFolderName(std::string_view text);
/** "2.1.0_2" is version 2.1.0. */
std::string versionOf(std::string_view folderName);
/** 1 when `left` is newer, -1 when older, 0 when equal. Both are versions or names of folders. */
int compareNumbers(std::string_view left, std::string_view right);

struct State
{
    static constexpr int RanWell = -1;
    static constexpr int MaxTries = 2;                      ///< So many starts may end badly.

    std::string current;                                    ///< The folder that starts. On Linux only the version: there it always is the same folder.
    std::string before;                                     ///< Takes over when `current` does not start.
    std::string failed;                                     ///< A version that did not start. It is not installed again.
    std::string unwanted;                                   ///< A version that the user has replaced by an older one.
    std::string told;                                       ///< The failed one, once the user has read that it is gone.
    int tries = RanWell;                                    ///< Starts of `current` that have not shown yet that it runs well.

    bool isOnTrial() const { return tries >= 0; }
    /** Whether an update may bring it. A user who installs by hand is not asked this. */
    bool refuses(std::string_view version) const { return !version.empty() && (version == failed || version == unwanted); }
    bool operator==(const State&) const = default;
};

/** A line that is not whole does not count, nor does a value that is no version. Words of a later program are passed over. */
State parseState(std::string_view text);
std::string formatState(const State& state);

/** What a start does: counts a try, or goes back to the version before. `othersRun`: a copy runs already, so the one that is tried
 *  has started, and an impatient second click says nothing about it. */
State nextStart(const State& state, bool othersRun);
/** The state once `folder` is unpacked and whole. `byHand`: what the user installs himself may be older, and then it stays. */
State afterInstalling(const State& state, const std::string& folder, bool byHand);

} // namespace hub::update
