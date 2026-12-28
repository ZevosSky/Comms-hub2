/**
 * @file Dice.h
 * @brief Chance that can be repeated: the same seed gives the same numbers with every compiler and every version of Qt.
 */
#pragma once

#include <QtGlobal>

#include <initializer_list>
#include <iterator>
#include <utility>

namespace stress
{

class Dice
{
public:
    explicit Dice(quint64 seed) : m_state(seed) {}

    /** splitmix64, by Sebastiano Vigna, in the public domain. */
    quint64 next()
    {
        quint64 mixed = (m_state += 0x9e3779b97f4a7c15ULL);
        mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ULL;
        mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebULL;
        return mixed ^ (mixed >> 31);
    }

    /** Both ends included. */
    int in(int from, int to) { return to <= from ? from : from + int(next() % quint64(qint64(to) - from + 1)); }
    bool chance(int percent) { return in(0, 99) < percent; }

    /** The list must not be empty. */
    template <typename List>
    auto oneOf(const List& list) { return *(std::begin(list) + in(0, int(std::size(list)) - 1)); }

    /** One of them, the heavier ones more often. */
    template <typename Value>
    Value weighed(std::initializer_list<std::pair<int, Value>> choices)
    {
        int all = 0;
        for (const auto& [weight, value] : choices) { all += weight; }
        int left = in(0, all - 1);
        for (const auto& [weight, value] : choices)
        {
            left -= weight;
            if (left < 0) { return value; }
        }
        return std::begin(choices)->second;
    }

private:
    quint64 m_state;
};

} // namespace stress
