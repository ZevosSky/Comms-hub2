/**
 * @file install-update.cpp
 * @brief Installs a newer Comms Hub from a .deb or .rpm. Runs as root, started by pkexec after the system has asked for a password.
 *
 * It believes nothing that it is told: whoever calls it, with whatever, can only ever get a genuine and newer Comms Hub installed.
 * It takes no arguments. At stdin: the version and a line feed (at most 32 bytes), the length of proof.json (4 bytes, the highest
 * first), proof.json, and then the package up to the end.
 *
 * Ends with 0: installed. 1: could not read it all or not write it down. 2: not proven. 3: not newer. 4: the package manager said
 * no, and stderr has its last words. pkexec itself ends with 126 and 127.
 */
#include "update/Proof.h"

#include <QCryptographicHash>
#include <QtEndian>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace hub::update;
using namespace Qt::StringLiterals;

namespace
{

constexpr int Failed = 1, NotProven = 2, NotNewer = 3, Refused = 4;

constexpr quint32 MaxProofBytes = 256 * 1024;
constexpr qint64 MaxPackageBytes = 500 * 1024 * 1024;
constexpr unsigned MaxSecondsToRead = 600;

// Only root can write in /var/cache, so nobody can put something else in this place. Always the same names: what a run that was
// ended has left behind, the next one removes.
constexpr auto Folder = "/var/cache/comms-hub-native-update";
constexpr const char* Names[] = { "package", "package.deb", "package.rpm", "log" };

int fail(int code, const char* text)
{
    std::fprintf(stderr, "%s\n", text);
    return code;
}

/** Up to `size` bytes, fewer only at the end of the input. -1 for an error. */
qint64 readSome(char* to, qint64 size)
{
    qint64 done = 0;
    while (done < size)
    {
        const ssize_t got = read(STDIN_FILENO, to + done, size_t(size - done));
        if (got < 0 && errno == EINTR) { continue; }
        if (got < 0) { return -1; }
        if (got == 0) { break; }
        done += got;
    }
    return done;
}

bool writeAll(int file, const char* from, qint64 size)
{
    while (size > 0)
    {
        const ssize_t put = write(file, from, size_t(size));
        if (put < 0 && errno == EINTR) { continue; }
        if (put <= 0) { return false; }
        from += put;
        size -= put;
    }
    return true;
}

QString readVersion()
{
    QByteArray line;
    char one = 0;
    while (line.size() < 32 && readSome(&one, 1) == 1 && one != '\n') { line += one; }
    return one == '\n' ? QString::fromLatin1(line) : QString();
}

/** Copies the package into the folder of root's. Its hash, or nothing when it is not all there. */
QByteArray keepPackage(int folder)
{
    const int file = openat(folder, Names[0], O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (file < 0) { return {}; }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    std::vector<char> part(1024 * 1024);
    qint64 whole = 0;
    qint64 got = 0;
    bool isGood = true;
    while (isGood && (got = readSome(part.data(), qint64(part.size()))) > 0)
    {
        whole += got;
        isGood = whole <= MaxPackageBytes && writeAll(file, part.data(), got);
        hash.addData(QByteArrayView(part.data(), got));
    }
    isGood = isGood && got == 0 && whole > 0 && fsync(file) == 0;
    return close(file) == 0 && isGood ? hash.result() : QByteArray();
}

/** Its exit code, or -1. All that it says goes into the log: when our caller ends, it must not end with a broken pipe. */
int run(const std::vector<const char*>& command, int folder)
{
    const int nothing = open("/dev/null", O_RDONLY | O_CLOEXEC);
    const int log = openat(folder, "log", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (nothing < 0 || log < 0) { return -1; }
    const pid_t child = fork();
    if (child == 0)
    {
        setsid(); // Closing a terminal must not end it half way.
        umask(022); // The scripts of other packages count on that.
        std::signal(SIGPIPE, SIG_DFL);
        std::signal(SIGHUP, SIG_DFL);
        dup2(nothing, STDIN_FILENO);
        dup2(log, STDOUT_FILENO);
        dup2(log, STDERR_FILENO);
        execv(command.front(), const_cast<char* const*>(command.data()));
        _exit(127);
    }
    close(nothing);
    close(log);
    int state = 0;
    while (child > 0 && waitpid(child, &state, 0) < 0)
    {
        if (errno != EINTR) { return -1; }
    }
    return child > 0 && WIFEXITED(state) ? WEXITSTATUS(state) : -1;
}

void sayLastWords(int folder)
{
    char words[2000];
    const int log = openat(folder, "log", O_RDONLY | O_CLOEXEC);
    if (log < 0) { return; }
    if (lseek(log, -off_t(sizeof words), SEEK_END) < 0) { lseek(log, 0, SEEK_SET); }
    const ssize_t size = read(log, words, sizeof words);
    if (size > 0) { writeAll(STDERR_FILENO, words, size); }
    close(log);
}

void empty(int folder)
{
    for (const char* name : Names) { unlinkat(folder, name, 0); }
}

int install(int folder, bool isDeb)
{
    const char* const name = isDeb ? "package.deb" : "package.rpm"; // The package managers look at the ending.
    if (renameat(folder, Names[0], folder, name) != 0) { return fail(Failed, "Cannot rename the package"); }
    const QByteArray path = QByteArray(Folder) + '/' + name;

    std::vector<const char*> command;
    if (isDeb)
    {
        // Nobody can answer a question here: a settings file that the user has changed stays as it is.
        command = { "/usr/bin/apt-get", "-y", "--no-remove", "-o", "DPkg::Lock::Timeout=120", "-o", "Dpkg::Options::=--force-confdef",
                    "-o", "Dpkg::Options::=--force-confold", "install" };
    }
    else if (access("/usr/bin/dnf", X_OK) == 0) { command = { "/usr/bin/dnf", "-y", "install" }; }
    // Unsigned is only this file, and it is proven. What it needs from elsewhere is still checked.
    else { command = { "/usr/bin/zypper", "--non-interactive", "install", "--allow-unsigned-rpm" }; }
    command.insert(command.end(), { path.constData(), nullptr });

    const int code = run(command, folder);
    // zypper: installed, and something wants a restart, or a source of other packages did not answer.
    const bool isDone = code == 0 || (command.front() == "/usr/bin/zypper"_L1 && (code == 102 || code == 103 || code == 106));
    if (!isDone) { sayLastWords(folder); }
    return isDone ? 0 : fail(Refused, "The package manager did not install it");
}

} // namespace

int main(int argc, char**)
{
    if (argc != 1 || geteuid() != 0) { return fail(Failed, "Only for pkexec, without arguments"); }
    clearenv();
    setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1);
    setenv("HOME", "/root", 1);
    setenv("LC_ALL", "C.UTF-8", 1);
    setenv("DEBIAN_FRONTEND", "noninteractive", 1);
    umask(077);
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGHUP, SIG_IGN);
    if (chdir("/") != 0) { return Failed; }

    alarm(MaxSecondsToRead); // Ends us.
    const QString version = readVersion();
    uchar length[4] {};
    if (version.isEmpty() || readSome(reinterpret_cast<char*>(length), 4) != 4) { return fail(Failed, "No version and no proof"); }
    const quint32 size = qFromBigEndian<quint32>(length);
    if (size > MaxProofBytes) { return fail(NotProven, "The proof is too large"); }
    QByteArray bundle(qsizetype(size), '\0');
    if (readSome(bundle.data(), size) != qint64(size)) { return fail(Failed, "Half a proof"); }
    const Proof proof = readProof(bundle, version);
    if (proof.doubt != Doubt::None) { return fail(NotProven, qPrintable(proof.reason)); }

    if (mkdir(Folder, 0700) != 0 && errno != EEXIST) { return fail(Failed, "No folder in /var/cache"); }
    const int folder = open(Folder, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    struct stat place {};
    if (folder < 0 || fstat(folder, &place) != 0 || place.st_uid != 0 || (place.st_mode & 077) != 0) { return fail(Failed, "The folder in /var/cache is not ours"); }
    if (flock(folder, LOCK_EX | LOCK_NB) != 0) { return fail(Refused, "Another update is being installed"); }
    empty(folder);

    const QByteArray hash = keepPackage(folder);
    alarm(0);
    const bool isDeb = proof.covers(fileName(Package::Deb, version), hash);
    int code = 0;
    if (hash.isEmpty()) { code = fail(Failed, "The package is not all there, or there is no room for it"); }
    else if (!isDeb && !proof.covers(fileName(Package::Rpm, version), hash)) { code = fail(NotProven, "The package is not the one of the proof"); }
    else if (!isNewer(version, QStringLiteral(COMMSHUB_VERSION))) { code = fail(NotNewer, "This version is not newer than the one that is installed"); }
    else { code = install(folder, isDeb); }
    empty(folder);
    rmdir(Folder);
    return code;
}
