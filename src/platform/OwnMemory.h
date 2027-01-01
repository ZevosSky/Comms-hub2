/**
 * @file OwnMemory.h
 * @brief Keeps other programs of the user out of the memory of this process, which holds the sign-ins of every open app.
 *
 * It stops who looks around, not who is made for this very program. An administrator gets in anyway.
 *
 * LINUX: one switch of the kernel. Until it is closed the memory is open, and what has been opened then stays open.
 *
 * WINDOWS: a list of who may do what with this process, from the first moment of main(). The engine runs in processes of its own
 * there, and no program that uses Edge can close those. What the list leaves to other programs of the user:
 *  - to wait for this one and to end it: the second start of the program does that, installers and the task manager do.
 *  - to ask about it (which program, since when, how much memory). Not all of that is needed by us. Others need it: PuTTY had
 *    such a list without PROCESS_QUERY_INFORMATION once, and Windows' own screen reader could no longer read its windows. So the list
 *    must not leave them less than this.
 */
#pragma once

#include <QtGlobal>

namespace hub
{

/**
 * The first thing in main(): a crash leaves no file with what was in memory (Linux), or a report without it (Windows), and on Windows the
 * memory is closed.
 */
void guardMemory();

/**
 * Linux only, and the first call is enough. What C++ deletes is overwritten from the start, in every library. From now on the C library does
 * the same with most of the rest. It leaves out the last few small pieces of each size, which it keeps for the next one who asks: a short text
 * of Qt, such as a password, can stay until its place is used again. This does not begin with the program, because the C library then also
 * fills what it hands out: the driver of a graphics card asks for much that it never uses, most of it for the first page, and all of that
 * would be taken.
 */
void overwriteAllFreed();

/**
 * Linux only. Closes the memory for good, once only the last MemoryOpening is gone. Not before the browser engine runs: it builds its
 * sandbox through this process, and when that is closed, pages get a weaker one without a word from anybody.
 */
void closeMemory();

/**
 * Whether another program of this user can look into the process, which is tried out: Windows is only asked for the right, and
 * nothing is read. Asked as an ordinary user even by an administrator, to whom every process is open. For tests.
 */
bool isOpenToOthers(qint64 processId);

#ifdef _WIN32
/** The same by another way, which Windows has made for screen readers: a process is asked for by one of its windows. */
bool isOpenByWindow(quintptr window);

/** What the second start of the program needs, for a first one that hangs: to see which program it is, to end it, and to wait for that. */
bool canBeEndedByOthers(qint64 processId);
#endif

/**
 * While one of these lives, the memory is open after all. A desktop portal wants to see who asks, once for each connection, and
 * refuses a program that it cannot look into. On the thread of the windows only. Linux only.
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
