/**
 * @file OwnMemory.h
 * @brief Keeps other programs of the user out of the memory of this process, which holds the sign-ins of every open app.
 *
 * Linux only, elsewhere these do nothing. It stops who looks around, not who waits for this very program: until it is closed
 * the memory is open, and what has been opened then stays open. An administrator gets in anyway.
 */
#pragma once

#include <QtGlobal>

namespace hub
{

/** The first thing in main(): from now on freed memory is overwritten, and a crash leaves no file with what was in memory. */
void guardMemory();

/**
 * Closes the memory for good, once only the last MemoryOpening is gone. Not before the browser engine runs: it builds its
 * sandbox through this process, and when that is closed, pages get a weaker one without a word from anybody.
 */
void closeMemory();

/** Whether another program of this user can look into the process, which is tried out. For tests; Linux only. */
bool isOpenToOthers(qint64 processId);

/**
 * While one of these lives, the memory is open after all. A desktop portal wants to see who asks, once for each connection, and
 * refuses a program that it cannot look into. On the thread of the windows only.
 */
class MemoryOpening
{
public:
    MemoryOpening();
    ~MemoryOpening();
    MemoryOpening(const MemoryOpening&) = delete;
    MemoryOpening& operator=(const MemoryOpening&) = delete;
};

} // namespace hub
