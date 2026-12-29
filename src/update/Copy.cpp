/**
 * @file Copy.cpp
 * @brief See Copy.h.
 */
#include "update/Copy.h"

#include <algorithm>
#include <chrono>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <linux/fs.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace hub::update
{

namespace
{

/** The last name of a path, or something that is no version. string() alone throws on Windows for a name in another script. */
std::string nameOf(const Path& folder)
{
    const std::u8string name = folder.filename().u8string();
    return std::string(name.begin(), name.end());
}

#ifdef _WIN32

Path programsFolder()
{
    PWSTR local = nullptr;
    const HRESULT result = ::SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local);
    const Path path = SUCCEEDED(result) && local ? Path(local) / "Programs" / "Comms Hub Native" : Path(); // As in installer.nsi.
    ::CoTaskMemFree(local);
    return path;
}

Path pathOf(HMODULE module)
{
    std::wstring name(32768, L'\0');
    name.resize(::GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size())));
    return name;
}

Copy findCopy()
{
    HMODULE self = nullptr;
    ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&findCopy), &self);
    Copy copy;
    copy.root = pathOf(nullptr).parent_path();
    copy.folder = pathOf(self).parent_path();
    std::error_code error;
    const bool isOurs = isFolderName(nameOf(copy.folder)) && std::filesystem::equivalent(copy.root, programsFolder(), error) && !error
        && std::filesystem::equivalent(copy.folder.parent_path(), copy.root, error) && !error && !readState(copy.root).current.empty();
    if (isOurs) { copy.kind = Copy::Kind::Installer; }
    return copy;
}

#else

/** Open as long as the program runs, with a lock that others may share. So one who would exchange the folder sees that it is in use. */
int programFile = -1;

/** Fifteen seconds for a program that only says its version, from a slow disk. */
constexpr int AnswerPauses = 1500;
constexpr std::chrono::milliseconds AnswerPause(10);

#endif

bool isCounted = false;                                     ///< This start is a try of a version that has just come.

} // namespace

#ifdef _WIN32
void setCounted(bool isTry)
{
    isCounted = isTry;
}
#endif

const Copy& ownCopy()
{
#ifdef _WIN32
    static const Copy copy = findCopy();
#else
    std::error_code error;
    static const Copy copy = copyAt(std::filesystem::read_symlink("/proc/self/exe", error));
#endif
    return copy;
}

bool isOnTrial()
{
    return ownCopy().hasState() && readState(ownCopy().root).isOnTrial();
}

namespace
{

/** Edits the state of this version, as long as it is this one that is on trial. */
bool changeTrial(const std::function<bool(State&)>& edit)
{
    const Copy& copy = ownCopy();
    if (!copy.hasState()) { return false; }
    return changeState(copy.root, [&](State& state)
    {
        const bool isThis = copy.kind == Copy::Kind::Archive || nameOf(copy.folder) == state.current;
        return isThis && state.isOnTrial() && edit(state);
    });
}

} // namespace

void ranWell()
{
    changeTrial([](State& state) { state.tries = State::RanWell; return true; });
}

void saidNothing()
{
    if (!std::exchange(isCounted, false)) { return; }
    changeTrial([](State& state) { state.tries = std::max(0, state.tries - 1); return true; });
}

bool giveUp()
{
    return changeTrial([](State& state)
    {
        if (state.before.empty()) { return false; }
        state.tries = State::MaxTries;
        return true;
    });
}

#ifndef _WIN32

Copy copyAt(const Path& program)
{
    Copy copy;
    copy.root = copy.folder = program.parent_path().parent_path();
    copy.hidden = copy.root.parent_path() / ("." + copy.root.filename().string() + ".update");
    const std::string how = readText(program.parent_path() / "package.txt").value_or(std::string()); // Written by build-packages.sh.
    copy.kind = how == "archive\n" ? Copy::Kind::Archive : how == "deb\n" ? Copy::Kind::Deb : how == "rpm\n" ? Copy::Kind::Rpm : Copy::Kind::Foreign;
    return copy;
}

bool exchange(const Path& one, const Path& other)
{
    return ::syscall(SYS_renameat2, AT_FDCWD, one.c_str(), AT_FDCWD, other.c_str(), RENAME_EXCHANGE) == 0;
}

bool isPrivateFolder(const Path& path)
{
    struct stat info {};
    const bool isOwn = ::lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == ::geteuid() && !(info.st_mode & S_IWOTH);
    return isOwn && (!(info.st_mode & S_IWGRP) || info.st_gid == ::getegid()); // Ubuntu gives each user a group of his own.
}

namespace
{

enum class Answer { Runs, DoesNot, Unknown };

/** The system runs out of memory, say, or the user logs out. That says nothing about the version, which is asked again at the next start. */
bool isFromOutside(int signal)
{
    return signal == SIGKILL || signal == SIGTERM || signal == SIGHUP || signal == SIGINT;
}

/**
 * Whether the program there starts at all. It did when it was prepared, but since then the system may have lost a library, and one
 * that ends before its main() can neither count its tries nor go back.
 */
Answer ask(const Path& program)
{
    posix_spawn_file_actions_t files;
    if (::posix_spawn_file_actions_init(&files) != 0) { return Answer::Unknown; }
    for (const int one : { STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO }) { ::posix_spawn_file_actions_addopen(&files, one, "/dev/null", O_RDWR, 0); }
    std::string name = program.string();
    char question[] = "--version";
    char* arguments[] = { name.data(), question, nullptr };
    pid_t child = 0;
    const int problem = ::posix_spawn(&child, name.c_str(), &files, nullptr, arguments, environ);
    ::posix_spawn_file_actions_destroy(&files);
    if (problem == EAGAIN || problem == ENOMEM) { return Answer::Unknown; }
    if (problem != 0) { return Answer::DoesNot; }
    int state = 0;
    for (int waited = 0; ::waitpid(child, &state, WNOHANG) == 0; ++waited)
    {
        if (waited == AnswerPauses)                         // Only slow: what cannot be loaded ends at once.
        {
            ::kill(child, SIGKILL);
            ::waitpid(child, &state, 0);
            return Answer::Runs;
        }
        std::this_thread::sleep_for(AnswerPause);
    }
    if (WIFSIGNALED(state) && isFromOutside(WTERMSIG(state))) { return Answer::Unknown; }
    return WIFEXITED(state) && WEXITSTATUS(state) == 0 ? Answer::Runs : Answer::DoesNot;
}

/** So it is not prepared once more, and the user hears of it. */
void refuse(const Path& root, const std::string& version)
{
    changeState(root, [&](State& state) { state.failed = version; return true; });
}

/** Whether the folder beside this one takes its place now: a prepared version, or the one from before because this one has failed. */
bool isOtherDue(const Copy& copy, const Path& otherProgram, const char* ownVersion)
{
    // Only believed when it is the user's: in /tmp, say, anybody could make a folder of that name.
    const bool hasOther = isPrivateFolder(copy.hidden) && ::access(otherProgram.c_str(), X_OK) == 0;
    const State other = hasOther ? readState(copy.hidden) : State();
    const State state = readState(copy.root);
    if (state.isOnTrial())
    {
        // Back only to the version from before. Any other one there may never have been finished.
        const bool hasSpare = !state.before.empty() && other.current == state.before;
        const State next = nextStart(state, false);
        if (next.isOnTrial())
        {
            isCounted = changeState(copy.root, [&](State& now) { now = next; return true; });
            return !isCounted && hasSpare;                  // The disk is full, say. What is not counted could go wrong for ever.
        }
        if (hasSpare) { refuse(copy.hidden, next.failed); }
        return hasSpare;
    }
    const bool isPrepared = isVersion(other.current) && other.before == ownVersion && other.tries == 0 && !state.refuses(other.current)
        && compareNumbers(other.current, ownVersion) > 0;
    if (!isPrepared || hasForeignFiles(copy.root)) { return false; }
    if (const Answer answer = ask(otherProgram); answer != Answer::Runs)
    {
        if (answer == Answer::DoesNot) { refuse(copy.root, other.current); }
        return false;
    }
    // This one says who it is, for the way back.
    return changeState(copy.root, [&](State& now) { now.current = ownVersion; return true; });
}

} // namespace

void startWhatCounts(char** arguments, const char* ownVersion)
{
    std::error_code error;
    const auto ownProgram = [&error]() { return std::filesystem::read_symlink("/proc/self/exe", error); };
    const Path program = ownProgram();
    const Copy copy = copyAt(program);
    if (error || copy.kind != Copy::Kind::Archive) { return; }
    const auto programIn = [&](const Path& root) { return root / "bin" / program.filename(); };
    const auto start = [&](const Path& root) { if (isPrivateFolder(root)) { ::execv(programIn(root).c_str(), arguments); } };

    // Two were started at once, and the other one has exchanged the folders under this one.
    const std::string name = copy.root.filename().string();
    constexpr std::string_view Ending = ".update";
    if (name.size() > Ending.size() + 1 && name.starts_with('.') && name.ends_with(Ending))
    {
        start(copy.root.parent_path() / name.substr(1, name.size() - 1 - Ending.size()));
        return;
    }

    programFile = ::open(program.c_str(), O_RDONLY | O_CLOEXEC);
    if (programFile < 0) { return; }
    const bool isAlone = ::flock(programFile, LOCK_EX | LOCK_NB) == 0;
    // Or it is about to, and has the lock until then.
    for (int waited = 0; !isAlone && ::flock(programFile, LOCK_SH | LOCK_NB) != 0 && waited < AnswerPauses; ++waited)
    {
        std::this_thread::sleep_for(AnswerPause);
    }
    if (ownProgram() != program || error)
    {
        start(copy.root);
        return;
    }
    if (isAlone && isOtherDue(copy, programIn(copy.hidden), ownVersion))
    {
        const std::string version = readState(copy.hidden).current;
        const bool isExchanged = exchange(copy.root, copy.hidden);
        if (isExchanged)
        {
            start(copy.root);
            exchange(copy.root, copy.hidden);
        }
        if (compareNumbers(version, ownVersion) > 0) { refuse(copy.root, version); } // Tomorrow it would not go any better.
    }
    ::flock(programFile, LOCK_SH | LOCK_NB);
}

#endif

} // namespace hub::update
