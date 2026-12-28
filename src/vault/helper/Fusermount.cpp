/**
 * @file Fusermount.cpp
 * @brief See Fusermount.h.
 */
#include "vault/helper/Fusermount.h"

#include <cerrno>
#include <cstring>
#include <iterator>
#include <vector>

#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace hub::fusermount
{

namespace
{

/** Only where a system puts it. PATH belongs to whoever has set it. */
const char* program()
{
    for (const char* const place : { "/usr/bin/fusermount3", "/bin/fusermount3", "/run/wrappers/bin/fusermount3" }) // The last one: NixOS.
    {
        if (::access(place, X_OK) == 0) { return place; }
    }
    return nullptr;
}

/** Starts it, waits for its end and collects what it says. True: it has ended well. */
bool run(std::vector<const char*> arguments, int* answers, std::string& said)
{
    const char* const found = program();
    int pipe[2];
    if (!found || ::pipe2(pipe, O_CLOEXEC) != 0) { return false; }
    arguments.insert(arguments.begin(), found);
    arguments.push_back(nullptr);
    constexpr int Answers = 3;
    static char number[] = "_FUSE_COMMFD=3";
    static char language[] = "LC_ALL=C";
    char* const environment[] = { language, number, nullptr };
    posix_spawn_file_actions_t files;
    ::posix_spawn_file_actions_init(&files);
    ::posix_spawn_file_actions_adddup2(&files, pipe[1], STDERR_FILENO);
    if (answers) { ::posix_spawn_file_actions_adddup2(&files, *answers, Answers); }
    pid_t child = 0;
    const int error = ::posix_spawn(&child, found, &files, nullptr, const_cast<char* const*>(arguments.data()), environment);
    ::posix_spawn_file_actions_destroy(&files);
    ::close(pipe[1]);
    if (answers)
    {
        ::close(*answers);                                  // So that the other end notices if there is no answer.
        *answers = -1;
    }
    char text[512];
    ssize_t got = 0;
    while (error == 0 && ((got = ::read(pipe[0], text, sizeof text)) > 0 || (got < 0 && errno == EINTR)))
    {
        if (got > 0 && said.size() < 4096) { said.append(text, std::size_t(got)); }
    }
    ::close(pipe[0]);
    if (error != 0)
    {
        said = std::strerror(error);
        return false;
    }
    int status = 0;
    while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    while (!said.empty() && said.back() == '\n') { said.pop_back(); }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/** The handle that comes with the message, or -1. */
int receive(int socket)
{
    char nothing = 0;
    iovec part { &nothing, 1 };
    alignas(cmsghdr) char space[CMSG_SPACE(sizeof(int))] {};
    msghdr message {};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    message.msg_control = space;
    message.msg_controllen = sizeof space;
    ssize_t got = 0;
    do { got = ::recvmsg(socket, &message, MSG_CMSG_CLOEXEC); } while (got < 0 && errno == EINTR);
    const cmsghdr* const with = got > 0 ? CMSG_FIRSTHDR(&message) : nullptr;
    int device = -1;
    if (with && with->cmsg_level == SOL_SOCKET && with->cmsg_type == SCM_RIGHTS && with->cmsg_len == CMSG_LEN(sizeof device))
    {
        std::memcpy(&device, CMSG_DATA(with), sizeof device);
    }
    return device;
}

} // namespace

Mounted mount(const char* place)
{
    using mount::Outcome;
    Mounted result;
    if (::access("/dev/fuse", R_OK | W_OK) != 0)
    {
        result.outcome = Outcome::NoFuse;
        return result;
    }
    if (!program())
    {
        result.outcome = Outcome::NoFusermount;
        return result;
    }
    int ends[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) { return result; }
    // Without allow_other, so the kernel itself keeps every other user out, root too.
    const bool isDone = run({ "-o", "rw,nosuid,nodev,noexec,noatime,fsname=comms-hub,subtype=comms-hub", "--", place }, &ends[1], result.said);
    if (isDone) { result.device = receive(ends[0]); }
    ::close(ends[0]);
    if (ends[1] >= 0) { ::close(ends[1]); }
    result.outcome = result.device >= 0 ? Outcome::Serving : Outcome::Refused;
    return result;
}

bool takeAway(const char* place)
{
    std::string said;
    return run({ "-u", "-z", "-q", "--", place }, nullptr, said);
}

} // namespace hub::fusermount
