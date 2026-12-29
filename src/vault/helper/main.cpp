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
#include "vault/helper/HandOver.h"

#include <openssl/crypto.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include <thread>

#include <fcntl.h>
#include <poll.h>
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
constexpr auto QuietAfterwards = 1'000ms;

void closeUp()
{
    for (const int number : { SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGPIPE, SIGXFSZ }) { std::signal(number, SIG_IGN); }
    std::signal(SIGCHLD, SIG_DFL);                          // Or the number of HandOver's process could become somebody else's.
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

/** The kernel still knows the folder of a helper that was killed, and may even answer for it. It is asked for no more than it knows by
 *  itself, because we could be the one who has to answer, see HandOver.h. */
bool isMounted(const std::string& place)
{
    struct statx now {};
    struct statx above {};
    const auto look = [](const std::string& path, struct statx& found)
    {
        return ::statx(AT_FDCWD, path.c_str(), AT_SYMLINK_NOFOLLOW | AT_STATX_DONT_SYNC, STATX_TYPE, &found) == 0;
    };
    if (!look(place, now)) { return errno == ENOTCONN; }
    return look(place.substr(0, place.rfind('/')), above) && (above.stx_dev_major != now.stx_dev_major || above.stx_dev_minor != now.stx_dev_minor);
}

fusermount::Mounted mountAt(const char* place)
{
    // We hold the lock, so nobody needs what is there.
    for (int i = 0; i < 8 && isMounted(place); ++i) { fusermount::takeAway(place); }
    if (::mkdir(place, 0700) != 0 && (errno != EEXIST || ::chmod(place, 0700) != 0)) { return { Outcome::BadFolder, -1, std::strerror(errno) }; }
    const int below = ::open(place, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    fusermount::Mounted done = fusermount::mount(place);
    if (done.device < 0) { ::rmdir(place); }
    // Once the mount has gone, nobody may write into the folder that was below: not a browser that still runs when somebody takes it away,
    // and not one that is late at the end. It would make the folder anew if it were not there, so it stays.
    if (below >= 0)
    {
        ::fchmod(below, 0);
        ::close(below);
    }
    return done;
}

/** Without a runtime folder it was shown elsewhere, and then somebody was killed. Dead as it is, every backup and every search would stumble
 *  over it until the user logs out. */
void clearAway(const char* place)
{
    if (!isMounted(place)) { return; }
    fusermount::takeAway(place);
    ::rmdir(place);
}

void report(Outcome outcome, std::size_t place, const std::string& said)
{
    mount::Report report;
    report.outcome = outcome;
    report.place = std::uint32_t(place);
    said.copy(report.said, sizeof report.said - 1);
    [[maybe_unused]] const ssize_t sent = ::send(mount::SocketNumber, &report, sizeof report, MSG_NOSIGNAL);
}

/** Nobody else has the other end, and whoever does has given them to us. */
void sendOrderBack(const MasterKeys& keys)
{
    mount::Order order;
    order.count = std::uint32_t(std::min(keys.size(), mount::MostKeys));
    for (std::size_t i = 0; i < order.count; ++i)
    {
        order.keys[i].id = keys[i].id;
        std::memcpy(order.keys[i].bytes, keys[i].key.data(), SecretKey::Bytes);
    }
    [[maybe_unused]] const ssize_t sent = ::send(mount::SocketNumber, &order, sizeof order, MSG_NOSIGNAL);
    wipe(&order, sizeof order);
}

/** Until Comms Hub has gone, or somebody has taken the mount away: then true. */
bool waitForTheEnd(const char* place, const MasterKeys& keys)
{
    // -1, if this system hides it: then only the last file that is closed tells us.
    pollfd waiting[] { { mount::SocketNumber, POLLIN, 0 }, { ::open("/proc/self/mounts", O_RDONLY | O_CLOEXEC), POLLPRI, 0 } };
    for (;;)
    {
        if (::poll(waiting, std::size(waiting), -1) < 0) { continue; }
        if (waiting[0].revents != 0)
        {
            char word = 0;
            const ssize_t got = ::recv(mount::SocketNumber, &word, sizeof word, 0);
            if (got == 0 || (got < 0 && errno != EINTR)) { return false; }
            if (got > 0 && word == mount::AskForOrder) { sendOrderBack(keys); }
        }
        if (waiting[1].revents != 0 && !isMounted(place)) { return true; }
    }
}

/** False: it was not to be, and nobody has asked for anything for as long as `quiet`. */
bool waitUntil(const FolderServer& server, std::chrono::milliseconds quiet, const auto& isSo)
{
    unsigned answered = server.answered();
    auto last = std::chrono::steady_clock::now();
    while (!isSo())
    {
        const auto now = std::chrono::steady_clock::now();
        if (const unsigned all = server.answered(); all != answered)
        {
            answered = all;
            last = now;
        }
        if (now - last > quiet) { return false; }
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

} // namespace

int main(int count, char* arguments[])
{
    closeUp();
    const HandOver handOver;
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
    for (int other = place + 1; other < count; ++other) { clearAway(arguments[other]); }

    const auto server = std::make_unique<FolderServer>(folder, mounted.device, std::move(keys), owner, &handOver);
    if (!server->greet())
    {
        fusermount::takeAway(arguments[place]);
        report(Outcome::OldKernel, 0, {});
        return 1;
    }
    std::atomic<bool> isServing = true;
    const std::jthread serving([&]
    {
        server->serve();
        isServing = false;
        ::shutdown(mount::SocketNumber, SHUT_RDWR);         // For the thread that waits for the end.
    });
    handOver.start(arguments[place]);
    report(Outcome::Serving, std::size_t(place - 3), {});

    if (waitForTheEnd(arguments[place], server->keys()))
    {
        // As if we had been killed, but with all that was written until now. What is open would go on working, and that does harm: once Comms
        // Hub learns of it, it closes its pages. The engine then looks for the files that they had open, finds none by that name, and strikes
        // them out of its list for good.
        handOver.finish();
        waitUntil(*server, QuietAfterwards, [&] { return !isServing || handOver.isOver(); });
        ::_exit(0);
    }
    fusermount::takeAway(arguments[place]);
    // Usually the last file is closed a moment later. But a browser can hang, or Comms Hub itself wait for us with a file open. What
    // the kernel still keeps of such a file would be lost with us.
    waitUntil(*server, QuietEnd, [&] { return !isServing || !server->hasOpenFiles(); });
    handOver.finish();
    waitUntil(*server, QuietAfterwards, [&] { return !isServing || handOver.isOver(); });
    // If another program has made itself a copy of all mounts, the kernel never tells us that it is over.
    if (!waitUntil(*server, QuietAfterwards, [&] { return !isServing; })) { ::_exit(0); }
    ::prctl(PR_SET_DUMPABLE, 1);                            // For the sanitizers, which look for leaks now. The key goes first.
    return 0;
}
