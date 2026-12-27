/**
 * @file MonotonicClock.h
 * @brief Milliseconds that never jump when the wall clock is changed.
 */
#pragma once

#include <QDeadlineTimer>

namespace hub
{

inline qint64 monotonicMs()
{
    return QDeadlineTimer::current().deadline();
}

} // namespace hub
