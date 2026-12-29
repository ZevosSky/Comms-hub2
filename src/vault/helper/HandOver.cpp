/**
 * @file HandOver.cpp
 * @brief See HandOver.h.
 */
#include "vault/helper/HandOver.h"

#include "vault/MountTalk.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <iterator>
#include <optional>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/inotify.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace hub
{

namespace
{

using Clock = std::chrono::steady_clock;

/** What is written at about the same time goes together. */
constexpr std::chrono::milliseconds Soon(50);
/** Is never the name of a folder. */
constexpr const char* Now = "/";
/** Longer than it can take, unless somebody has stopped the process. */
constexpr int OpenMs = 1000;

/** All that can be read now. What it says does not matter. */
void empty(int handle)
{
    alignas(inotify_event) char nothing[4096];
    ssize_t got = 0;
    do { got = ::read(handle, nothing, sizeof nothing); } while (got > 0 || (got < 0 && errno == EINTR));
}

/** The first message is the place of the folder, each other one a folder in it or Now. When the helper has gone, or wants it, it is over. */
[[noreturn]] void run(int socket)
{
    ::prctl(PR_SET_NAME, "comms-hub-sync");
    char text[PATH_MAX];
    ssize_t got = 0;
    do { got = ::recv(socket, text, sizeof text, 0); } while (got < 0 && errno == EINTR);
    if (got <= 0) { ::_exit(0); }
    const std::string place(text, std::size_t(got));
    const int top = ::open(place.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    ::send(socket, "", 1, MSG_NOSIGNAL);
    const int notices = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC); // -1, if this system has none left. Then the kernel is as slow as ever.
    std::optional<Clock::time_point> due;
    for (bool isOver = false; !isOver;)
    {
        // While it is waiting for more, it does not have to hear of each piece.
        pollfd waiting[] { { socket, POLLIN, 0 }, { due ? -1 : notices, POLLIN, 0 } };
        const auto left = due ? std::chrono::ceil<std::chrono::milliseconds>(*due - Clock::now()) : Soon;
        if (::poll(waiting, std::size(waiting), due ? std::max(0, int(left.count())) : -1) < 0) { continue; }
        std::vector<std::string> folders;
        int asked = 0;
        for (;;)
        {
            got = ::recv(socket, text, sizeof text, MSG_DONTWAIT);
            if (got < 0 && errno == EINTR) { continue; }
            isOver = got == 0 || (got < 0 && errno != EAGAIN);
            if (got <= 0) { break; }
            folders.emplace_back(text, std::size_t(got));
            if (folders.back() == Now) { folders.pop_back(); ++asked; }
        }
        if (asked > 0 || isOver || (due && Clock::now() >= *due))
        {
            due.reset();
            empty(notices);                                 // Before the rest, so that it comes to notice if somebody writes meanwhile.
            ::syncfs(top);
            if (asked > 0) { ::send(socket, &asked, sizeof asked, MSG_NOSIGNAL); }
        }
        else if (!due) { due = Clock::now() + Soon; }
        // Last: this may have to wait for somebody who waits for the answer. What has been written there already is noticed by nobody.
        for (const std::string& folder : folders) { ::inotify_add_watch(notices, (place + '/' + folder).c_str(), IN_MODIFY | IN_ONLYDIR); }
        if (!folders.empty() && !due) { due = Clock::now() + Soon; }
    }
    ::_exit(0);
}

} // namespace

HandOver::HandOver()
{
    int sockets[2];
    if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) != 0) { return; }
    const pid_t process = ::fork();
    if (process == 0)
    {
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        ::close(sockets[0]);
        ::close(mount::SocketNumber);                       // Comms Hub would never learn that the helper has gone.
        run(sockets[1]);
    }
    ::close(sockets[1]);
    m_socket = sockets[0];
    m_process = std::max(process, 0);
}

HandOver::~HandOver()
{
    // Nobody waits for it here. If it is stuck, then only until we have gone.
    if (m_process > 0) { ::kill(m_process, SIGKILL); }
    ::close(m_socket);
}

void HandOver::start(const std::string& place) const
{
    pollfd answer { m_socket, POLLIN, 0 };
    char nothing = 0;
    if (say(place) && ::poll(&answer, 1, OpenMs) > 0) { [[maybe_unused]] const ssize_t got = ::recv(m_socket, &nothing, sizeof nothing, MSG_DONTWAIT); }
}

bool HandOver::say(const std::string& text) const
{
    return ::send(m_socket, text.data(), text.size(), MSG_DONTWAIT | MSG_NOSIGNAL) == ssize_t(text.size());
}

bool HandOver::ask() const { return m_process > 0 && say(Now); }

int HandOver::answered() const
{
    int count = 0;
    return ::recv(m_socket, &count, sizeof count, MSG_DONTWAIT) == ssize_t(sizeof count) ? count : 0;
}

void HandOver::finish() const { ::shutdown(m_socket, SHUT_WR); }

bool HandOver::isOver() const
{
    char nothing = 0;
    return m_process == 0 || ::recv(m_socket, &nothing, sizeof nothing, MSG_DONTWAIT | MSG_PEEK) == 0; // An answer is for somebody else.
}

} // namespace hub
