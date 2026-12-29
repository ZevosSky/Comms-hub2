/**
 * @file HandOver.h
 * @brief Has the kernel hand in soon what programs have written into the folder.
 *
 * By itself it keeps that for 5 to 30 seconds. If the helper is killed meanwhile, as by a system that runs short of memory and then ends
 * everything that belongs to a program at once, it is lost. What was renamed or deleted in the same time is not, for that reaches us at
 * once. So a database could remember a file that is gone, and forget the one that has taken its place.
 *
 * The kernel says when somebody writes (inotify), so nothing happens here as long as nobody does.
 *
 * A PROCESS OF ITS OWN, from before the helper has the device or a key. THE HELPER ITSELF NEVER TOUCHES THE FOLDER THAT IT SHOWS: a process
 * that is killed while it waits for its own answer never ends. The kernel lets go neither of it nor of the folder, and Comms Hub could not
 * be started any more until the computer is.
 */
#pragma once

#include <string>

#include <sys/types.h>

namespace hub
{

class HandOver
{
public:
    /** As long as there is only one thread. If it can't be had, the kernel is as slow as ever. */
    HandOver();
    ~HandOver();
    HandOver(const HandOver&) = delete;
    HandOver& operator=(const HandOver&) = delete;

    /** It wants to look into the folder like Comms Hub. 0: there is none. The number is nobody else's until we end. */
    pid_t process() const { return m_process; }
    /** Once somebody answers for the folder, and before it can be taken away: then nobody could open it any more. */
    void start(const std::string& place) const;
    /** Somebody is going to write into files of this folder, named as seen from the top. False: say it again next time. */
    bool watch(const std::string& folder) const { return say(folder); }
    /** Everything that the kernel still has, and then isOver(). The folder may have been taken away by then. */
    void finish() const;
    bool isOver() const;

private:
    bool say(const std::string& text) const;

    int m_socket = -1;
    pid_t m_process = 0;
};

} // namespace hub
