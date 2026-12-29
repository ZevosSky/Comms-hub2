/**
 * @file State.cpp
 * @brief See State.h.
 */
#include "update/State.h"

#include <algorithm>
#include <array>

namespace hub::update
{

namespace
{

constexpr std::size_t MaxDigits = 6;

/** Reads "2.1.0" from the start of `text` and leaves the rest there. */
bool takeNumbers(std::string_view& text, std::array<int, 3>& numbers)
{
    for (std::size_t part = 0; part < numbers.size(); ++part)
    {
        if (part > 0)
        {
            if (text.empty() || text.front() != '.') { return false; }
            text.remove_prefix(1);
        }
        std::size_t digits = 0;
        numbers[part] = 0;
        while (digits < text.size() && text[digits] >= '0' && text[digits] <= '9')
        {
            if (++digits > MaxDigits) { return false; }
            numbers[part] = numbers[part] * 10 + (text[digits - 1] - '0');
        }
        if (digits == 0) { return false; }
        text.remove_prefix(digits);
    }
    return true;
}

} // namespace

bool isVersion(std::string_view text)
{
    std::array<int, 3> numbers {};
    return takeNumbers(text, numbers) && text.empty();
}

bool isFolderName(std::string_view text)
{
    std::array<int, 3> numbers {};
    if (!takeNumbers(text, numbers)) { return false; }
    return text.empty() || (text.size() == 2 && text[0] == '_' && text[1] >= '2' && text[1] <= '9');
}

std::string versionOf(std::string_view folderName)
{
    return std::string(folderName.substr(0, folderName.find('_')));
}

int compareNumbers(std::string_view left, std::string_view right)
{
    std::array<int, 3> a {};
    std::array<int, 3> b {};
    takeNumbers(left, a);
    takeNumbers(right, b);
    return a == b ? 0 : a > b ? 1 : -1;
}

State parseState(std::string_view text)
{
    State state;
    while (true)
    {
        const std::size_t end = text.find('\n');
        if (end == std::string_view::npos) { return state; }
        const std::string_view line = text.substr(0, end);
        text.remove_prefix(end + 1);
        const std::size_t gap = line.find(' ');
        if (gap == std::string_view::npos) { continue; }
        const std::string_view key = line.substr(0, gap);
        const std::string value(line.substr(gap + 1));
        if (key == "tries" && value.size() == 1 && value[0] >= '0' && value[0] <= '9') { state.tries = value[0] - '0'; }
        else if (key == "current" && isFolderName(value)) { state.current = value; }
        else if (key == "before" && isFolderName(value)) { state.before = value; }
        else if (key == "failed" && isVersion(value)) { state.failed = value; }
        else if (key == "unwanted" && isVersion(value)) { state.unwanted = value; }
        else if (key == "told" && isVersion(value)) { state.told = value; }
    }
}

std::string formatState(const State& state)
{
    std::string text;
    const auto add = [&text](const char* key, const std::string& value) { if (!value.empty()) { text += std::string(key) + ' ' + value + '\n'; } };
    add("current", state.current);
    add("before", state.before);
    add("failed", state.failed);
    add("unwanted", state.unwanted);
    add("told", state.told);
    if (state.isOnTrial()) { add("tries", std::to_string(std::min(state.tries, 9))); }
    return text;
}

State nextStart(const State& state, bool othersRun)
{
    if (!state.isOnTrial() || othersRun) { return state; }
    State next = state;
    if (state.tries < State::MaxTries || state.before.empty())
    {
        next.tries = std::min(state.tries + 1, State::MaxTries);
        return next;
    }
    next.current = state.before;
    next.before.clear();
    next.failed = versionOf(state.current);
    next.tries = State::RanWell;
    return next;
}

State afterInstalling(const State& state, const std::string& folder, bool byHand)
{
    State next = state;
    const std::string version = versionOf(folder);
    next.current = folder;
    // The spare one has to be one that has run well.
    if (!state.isOnTrial()) { next.before = state.current; }
    if (next.before == folder) { next.before.clear(); }
    next.tries = next.before.empty() ? State::RanWell : 0;
    if (next.failed == version) { next.failed.clear(); }
    if (next.unwanted == version) { next.unwanted.clear(); }
    if (byHand && !state.current.empty() && compareNumbers(state.current, version) > 0) { next.unwanted = versionOf(state.current); }
    return next;
}

} // namespace hub::update
