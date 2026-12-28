/**
 * @file main.cpp
 * @brief comms-hub-vault: shows Comms Hub the encrypted folder with its profiles, on Linux. MountTalk.h says how it is started.
 *
 * It has to be the last to end. When a session ends or somebody presses Ctrl+C, everybody gets the signal at once, and what the browser then
 * still writes has to arrive. So it takes no notice of such signals and goes when Comms Hub has gone.
 */
#include "vault/MountTalk.h"
#include "vault/helper/Fusermount.h"
#include "vault/helper/FolderServer.h"

#include <openssl/crypto.h>

#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace
{

using namespace hub;
using mount::Outcome;
using std::chrono_literals::operator""ms;

/** The helper of a Comms Hub that has just ended is still writing, or somebody has a copy of its mount. */
constexpr auto LockWait = 10'000ms;
/** Nobody has asked for anything for that long, and nobody can come any more. Shorter than LockWait. */
constexpr auto QuietEnd = 5'000ms;

void closeUp()
{
    for (const int number : { SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGPIPE, SIGXFSZ }) { std::signal(number, SIG_IGN); }
    // Nobody reads the key out of our memory, and it gets into no file.
    const rlimit none { 0, 0 };
    ::setrlimit(RLIMIT_CORE, &none);
    ::prctl(PR_SET_DUMPABLE, 0);
    ::umask(077);
    const int nothing = ::open("/dev/null", O_RDWR | O_CLOEXEC);
    if (nothing >= 0)
    {
        ::dup2(nothing, STDIN_FILENO);
        ::dup2(nothing, STDOUT_FILENO);
        ::close(nothing);
    }
    // What Comms Hub had open is none of our business and would stay open with us. Fails before Linux 5.9, and nothing is lost by that.
    ::syscall(SYS_close_range, unsigned(mount::SocketNumber + 1), ~0u, 0u);
    [[maybe_unused]] const int moved = ::chdir("/");
}

/** 0: Comms Hub has gone, or that was no order. */
pid_t receiveOrder(MasterKeys& keys)
{
    mount::Order order;
    ::mlock(&order, sizeof order);
    ssize_t got = 0;
    do { got = ::recv(mount::SocketNumber, &order, sizeof order, 0); } while (got < 0 && errno == EINTR);
    const bool isGood = got == ssize_t(sizeof order) && order.version == mount::Version && order.count > 0 && order.count <= mount::MostKeys;
    if (isGood)
    {
        keys.resize(order.count);
        ::mlock(keys.data(), keys.size() * sizeof keys[0]);
        for (std::size_t i = 0; i < keys.size(); ++i)
        {
            keys[i].id = order.keys[i].id;
            std::memcpy(keys[i].key.data(), order.keys[i].bytes, SecretKey::Bytes);
        }
    }
    wipe(&order, sizeof order);
    ucred other {};
    socklen_t length = sizeof other;
    return isGood && ::getsockopt(mount::SocketNumber, SOL_SOCKET, SO_PEERCRED, &other, &length) == 0 ? other.pid : 0;
}

/** Two helpers on one folder would each write what they remember. True: we are the only one. */
bool lock(const char* path)
{
    const int file = ::open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (file < 0) { return errno != EWOULDBLOCK; }          // A full disk for example. Comms Hub itself is there only once, too.
    const auto end = std::chrono::steady_clock::now() + LockWait;
    while (::flock(file, LOCK_EX | LOCK_NB) != 0)
    {
        if (errno != EWOULDBLOCK && errno != EINTR)
        {
            std::fprintf(stderr, "comms-hub-vault: this disk knows no locks: %s\n", std::strerror(errno));
            break;
        }
        if (std::chrono::steady_clock::now() > end) { return false; }
        std::this_thread::sleep_for(20ms);
    }
    return true;                                            // It stays open, and locked, until we end.
}

fusermount::Mounted mountAt(const char* place)
{
    struct stat now {};
    if (::stat(place, &now) != 0 && errno == ENOTCONN) { fusermount::takeAway(place); } // Of a helper that was killed.
    if (::mkdir(place, 0700) != 0 && (errno != EEXIST || ::chmod(place, 0700) != 0)) { return { Outcome::BadFolder, -1, std::strerror(errno) }; }
    const int below = ::open(place, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    fusermount::Mounted done = fusermount::mount(place);
    if (done.device < 0) { ::rmdir(place); }
    // If anybody takes the mount away while the browser runs, it must not write into the folder that was below.
    if (below >= 0)
    {
        ::fchmod(below, 0);
        ::close(below);
    }
    return done;
}

void report(Outcome outcome, std::size_t place, const std::string& said)
{
    mount::Report report;
    report.outcome = outcome;
    report.place = std::uint32_t(place);
    said.copy(report.said, sizeof report.said - 1);
    [[maybe_unused]] const ssize_t sent = ::send(mount::SocketNumber, &report, sizeof report, MSG_NOSIGNAL);
}

void waitForTheEnd()
{
    char nothing = 0;
    ssize_t got = 0;
    do { got = ::recv(mount::SocketNumber, &nothing, sizeof nothing, 0); } while (got > 0 || (got < 0 && errno == EINTR));
}

} // namespace

int main(int count, char* arguments[])
{
    closeUp();
    MasterKeys keys;
    const pid_t owner = receiveOrder(keys);
    if (owner == 0 || count < 4)
    {
        std::fputs("comms-hub-vault is a part of Comms Hub and only started by it.\n", stderr);
        return 2;
    }
    // Before anything else of the library: it would read its settings from a file that somebody else may have written.
    OPENSSL_init_crypto(OPENSSL_INIT_NO_LOAD_CONFIG, nullptr);

    if (!lock(arguments[2]))
    {
        report(Outcome::InUse, 0, {});
        return 1;
    }
    const int folder = ::open(arguments[1], O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (folder < 0)
    {
        report(Outcome::BadFolder, 0, std::strerror(errno));
        return 1;
    }
    fusermount::Mounted mounted;
    int place = 3;
    for (; place < count; ++place)
    {
        mounted = mountAt(arguments[place]);
        if (mounted.device >= 0) { break; }
    }
    if (mounted.device < 0)
    {
        report(mounted.outcome, 0, mounted.said);
        return 1;
    }

    const auto server = std::make_unique<FolderServer>(folder, mounted.device, std::move(keys), owner);
    if (!server->greet())
    {
        fusermount::takeAway(arguments[place]);
        ::rmdir(arguments[place]);
        report(Outcome::OldKernel, 0, {});
        return 1;
    }
    std::mutex mutex;
    std::condition_variable ended;
    bool isServing = true;
    const std::jthread serving([&]
    {
        server->serve();
        const std::lock_guard lock(mutex);
        isServing = false;
        ended.notify_one();
        ::shutdown(mount::SocketNumber, SHUT_RDWR);         // Without a mount there is no use for us, and Comms Hub has to learn of it.
    });
    report(Outcome::Serving, std::size_t(place - 3), {});

    waitForTheEnd();
    fusermount::takeAway(arguments[place]);
    ::rmdir(arguments[place]);
    // Usually the last file is closed a moment later. But another program may have made itself a copy of all mounts, and then
    // the kernel never tells us that it is over.
    std::unique_lock lock(mutex);
    for (unsigned last = server->answered() + 1; last != server->answered();)
    {
        last = server->answered();
        if (ended.wait_for(lock, QuietEnd, [&] { return !isServing; })) { break; }
    }
    if (isServing) { ::_exit(0); }
    lock.unlock();
    ::prctl(PR_SET_DUMPABLE, 1);                            // For the sanitizers, which look for leaks now. The key goes first.
    return 0;
}
