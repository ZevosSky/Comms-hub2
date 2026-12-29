/**
 * @file VaultMount.cpp
 * @brief See VaultMount.h.
 */
#include "vault/VaultMount.h"

#include "vault/MountTalk.h"
#include "vault/PrivateFile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <iterator>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Longer than the helper waits for another one. */
constexpr int AnswerMs = 15000;

/** Beside us as it was built, or where the packages put it. Never through PATH. */
QString helperProgram()
{
    const QDir here(QCoreApplication::applicationDirPath());
    for (const QLatin1StringView folder : { "."_L1, "../libexec"_L1, "../lib/comms-hub-native"_L1 })
    {
        const QString file = QDir::cleanPath(here.filePath(folder + "/comms-hub-vault"_L1));
        if (QFileInfo(file).isExecutable()) { return file; }
    }
    return {};
}

/** One name for one data folder, so that what a crash has left is found again. Empty: this system has no runtime folder for us. */
QString runtimePlace(const QString& vault)
{
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    struct stat now {};
    if (!QDir::isAbsolutePath(runtime) || QFileInfo(runtime).ownerId() != ::geteuid() || ::stat(QFile::encodeName(vault).constData(), &now) != 0) { return {}; }
    return runtime + "/comms-hub-native/"_L1 + QString::number(now.st_dev, 16) + u'-' + QString::number(now.st_ino, 16);
}

/**
 * Where the folder is shown, the best place first. Not in the home folder: a program that makes a backup, searches or counts would find
 * it there and be refused.
 */
QStringList places(const QString& vault)
{
    QFile mounts(u"/proc/self/mountinfo"_s);
    const QByteArray known = mounts.open(QIODevice::ReadOnly) ? mounts.readAll() : QByteArray();
    QStringList all;
    const QString best = runtimePlace(vault);
    if (!best.isEmpty() && makePrivateFolder(QFileInfo(best).path())) { all += VaultMount::placesFor(best, known); }
    return all += VaultMount::placesFor(vault + "/open"_L1, known);
}

VaultMount::Problem problemOf(mount::Outcome outcome)
{
    using mount::Outcome;
    using Problem = VaultMount::Problem;
    switch (outcome)
    {
    case Outcome::Serving: return Problem::None;
    case Outcome::InUse: return Problem::InUse;
    case Outcome::BadFolder: return Problem::BadFolder;
    case Outcome::NoFuse: return Problem::NoFuse;
    case Outcome::NoFusermount: return Problem::NoFusermount;
    case Outcome::Refused: return Problem::Refused;
    case Outcome::OldKernel: return Problem::OldKernel;
    }
    return Problem::HelperFailed;
}

/** In a session of its own, so that Ctrl+C does not reach it either. 0: it could not be started. */
pid_t spawn(const QString& program, const QStringList& arguments, int socket)
{
    std::vector<QByteArray> texts { QFile::encodeName(program) };
    for (const QString& argument : arguments) { texts.push_back(QFile::encodeName(argument)); }
    std::vector<char*> pointers;
    for (QByteArray& text : texts) { pointers.push_back(text.data()); }
    pointers.push_back(nullptr);

    posix_spawn_file_actions_t files;
    posix_spawnattr_t attributes;
    ::posix_spawn_file_actions_init(&files);
    ::posix_spawnattr_init(&attributes);
    ::posix_spawn_file_actions_adddup2(&files, socket, mount::SocketNumber);
    sigset_t none;
    ::sigemptyset(&none);
    ::posix_spawnattr_setsigmask(&attributes, &none);
    ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK);
    pid_t child = 0;
    const int error = ::posix_spawn(&child, pointers.front(), &files, &attributes, pointers.data(), environ);
    ::posix_spawnattr_destroy(&attributes);
    ::posix_spawn_file_actions_destroy(&files);
    return error == 0 ? child : 0;
}

} // namespace

VaultMount::~VaultMount()
{
    end();
}

VaultMount::Result VaultMount::foreseen()
{
    if (helperProgram().isEmpty()) { return { Problem::NoHelper, {} }; }
    if (::access("/dev/fuse", R_OK | W_OK) != 0) { return { Problem::NoFuse, {} }; }
    if (std::ranges::none_of(mount::Fusermounts, [](const char* place) { return ::access(place, X_OK) == 0; })) { return { Problem::NoFusermount, {} }; }
    // Then no program gets more rights than we have, fusermount3 included. Some containers and sandboxes set it.
    if (::prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1 && ::geteuid() != 0) { return { Problem::Refused, u"no new privileges"_s }; }
    return {};
}

QStringList VaultMount::placesFor(const QString& wanted, const QByteArray& mountInfo)
{
    QSet<QByteArray> taken;
    for (const QByteArray& line : mountInfo.split('\n'))
    {
        const QByteArray place = line.split(' ').value(4);
        QByteArray name;                                    // Blanks and such stand there as \040.
        for (qsizetype i = 0; i < place.size(); ++i)
        {
            bool isNumber = false;
            const int letter = place[i] == '\\' ? place.sliced(i + 1).first(std::min<qsizetype>(3, place.size() - i - 1)).toInt(&isNumber, 8) : 0;
            name.append(isNumber ? char(letter) : place[i]);
            if (isNumber) { i += 3; }
        }
        taken.insert(name);
    }
    QStringList all { wanted };
    while (taken.contains(QFile::encodeName(all.constLast()))) { all.append(wanted + u'-' + QString::number(all.size() + 1)); }
    return all;
}

bool VaultMount::removePlaces(const QString& vault)
{
    const QString best = runtimePlace(vault);
    if (best.isEmpty()) { return true; }
    // Both only when they are empty, and nothing is mounted there.
    if (::rmdir(QFile::encodeName(best).constData()) != 0 && errno != ENOENT) { return false; }
    QDir().rmdir(QFileInfo(best).path());
    return true;
}

VaultMount::Result VaultMount::start(const QString& vault, const MasterKeys& keys)
{
    end();
    if (!waitForEnd(AnswerMs)) { return { Problem::InUse, {} }; }
    const QString program = helperProgram();
    if (program.isEmpty()) { return { Problem::NoHelper, {} }; }
    const QString folder = vault + "/profiles"_L1;
    if (!makePrivateFolder(folder)) { return { Problem::BadFolder, {} }; }
    if (keys.empty() || keys.size() > mount::MostKeys) { return { Problem::HelperFailed, {} }; }

    int ends[2];
    if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) != 0) { return { Problem::HelperFailed, qt_error_string(errno) }; }
    m_socket = ends[0];
    // Were it the same number as in there, it would still be closed on the way.
    const int theirs = ::fcntl(ends[1], F_DUPFD_CLOEXEC, mount::SocketNumber + 1);
    ::close(ends[1]);
    const QStringList shown = places(vault);
    m_helper = theirs < 0 ? 0 : spawn(program, QStringList { folder, vault + "/lock"_L1 } + shown, theirs);
    if (theirs >= 0) { ::close(theirs); }
    const auto fail = [this](Problem problem, const QString& detail = {}) -> Result
    {
        end();
        waitForEnd(1000);
        return { problem, detail };
    };
    if (m_helper <= 0) { return fail(Problem::HelperFailed); }

    mount::Order order;
    order.count = std::uint32_t(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        order.keys[i].id = keys[i].id;
        std::memcpy(order.keys[i].bytes, keys[i].key.data(), SecretKey::Bytes);
    }
    const bool isSent = ::send(m_socket, &order, sizeof order, MSG_NOSIGNAL) == ssize_t(sizeof order);
    wipe(&order, sizeof order);

    mount::Report report;
    pollfd waiting { m_socket, POLLIN, 0 };
    int ready = 0;
    while (isSent && (ready = ::poll(&waiting, 1, AnswerMs)) < 0 && errno == EINTR) {}
    const bool isThere = ready > 0 && ::recv(m_socket, &report, sizeof report, 0) == ssize_t(sizeof report) && report.version == mount::Version;
    if (!isThere) { return fail(Problem::HelperFailed); }
    if (report.outcome != mount::Outcome::Serving || report.place >= std::uint32_t(shown.size()))
    {
        return fail(problemOf(report.outcome), QString::fromLocal8Bit(report.said, qstrnlen(report.said, sizeof report.said)));
    }
    m_path = shown[report.place];
    return {};
}

bool VaultMount::hasEnded() const
{
    mount::Order late;
    ssize_t got = 0;
    do { got = ::recv(m_socket, &late, sizeof late, MSG_DONTWAIT); } while (got > 0 || (got < 0 && errno == EINTR));
    const bool isOver = got == 0 || errno != EAGAIN;
    wipe(&late, sizeof late);
    return isOver;
}

bool VaultMount::isServing() const
{
    char first = 0;
    const ssize_t got = m_socket < 0 ? 0 : ::recv(m_socket, &first, sizeof first, MSG_PEEK | MSG_DONTWAIT); // An answer may lie there, see hasEnded().
    if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) { return false; }
    struct stat now {};
    struct stat above {};
    return ::stat(QFile::encodeName(m_path).constData(), &now) == 0 && ::stat(QFile::encodeName(QFileInfo(m_path).path()).constData(), &above) == 0
        && now.st_dev != above.st_dev;
}

MasterKeys VaultMount::keys() const
{
    constexpr int KeysMs = 2000;                            // It takes no more than a moment, or there is no helper any more.
    MasterKeys keys;
    if (!isServing() || ::send(m_socket, &mount::AskForOrder, 1, MSG_NOSIGNAL) != 1) { return keys; }
    mount::Order order;
    pollfd waiting { m_socket, POLLIN, 0 };
    int ready = 0;
    while ((ready = ::poll(&waiting, 1, KeysMs)) < 0 && errno == EINTR) {}
    const bool isGood = ready > 0 && ::recv(m_socket, &order, sizeof order, MSG_DONTWAIT) == ssize_t(sizeof order) && order.version == mount::Version
        && order.count <= mount::MostKeys;
    for (std::size_t i = 0; isGood && i < order.count; ++i)
    {
        MasterKey key { order.keys[i].id, {} };
        std::memcpy(key.key.data(), order.keys[i].bytes, SecretKey::Bytes);
        keys.push_back(key);
    }
    wipe(&order, sizeof order);
    return keys;
}

void VaultMount::end()
{
    if (m_socket >= 0) { ::close(m_socket); }
    m_socket = -1;
    m_path.clear();
}

bool VaultMount::waitForEnd(int timeoutMs)
{
    constexpr int StepMs = 2;
    for (int waited = 0; m_helper > 0; waited += StepMs)
    {
        const pid_t ended = ::waitpid(pid_t(m_helper), nullptr, WNOHANG);
        if (ended == m_helper || (ended < 0 && errno == ECHILD)) { m_helper = 0; }
        else if (waited >= timeoutMs) { return false; }
        else { ::usleep(StepMs * 1000); }
    }
    return true;
}

} // namespace hub
