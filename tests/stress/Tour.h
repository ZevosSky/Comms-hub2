/**
 * @file Tour.h
 * @brief Goes from control to control and presses each one many times in a row. Before and after each the program is led home,
 *        where everything is counted and has to be as it was.
 */
#pragma once

#include "Step.h"

#include <QList>
#include <QStringList>

#include <optional>
#include <utility>

namespace stress
{

class Tour
{
public:
    Tour(int count, int every) : m_count(count), m_every(every) {}

    /** Nothing: every control has had its turn. */
    std::optional<Step> next(int number);

private:
    enum class Part { Start, Window, Dock, Over };

    void add(Step step) { m_waiting.append(std::move(step)); }
    void visit(const QStringList& names);

    int m_count, m_every;
    Part m_part = Part::Start;
    QList<Step> m_waiting;
};

} // namespace stress
