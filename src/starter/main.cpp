/**
 * @file main.cpp
 * @brief comms-hub.exe on Windows: loads the version that counts into this process.
 *
 *   comms-hub.exe          the starter. Shortcut, taskbar pin, login item, tray and firewall know only this one
 *   state.txt              which version counts, see State.h
 *   2.0.3\  2.1.0\         comms-hub.dll, which is the program, Qt, plugins\, files.txt and a copy of the starter
 *
 * So the path of the program never changes, and a new version is unpacked beside the one that runs. In a build folder and in the .zip
 * the DLL lies beside the starter, and there is no state.
 *
 * No Qt here, and nothing that a PC may lack: whatever happens to a new version, this has to be able to start the old one.
 */
#include "update/Disk.h"

#include <windows.h>
#include <bcrypt.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

using namespace hub::update;

namespace
{

/** Handed to the program: an update does not renew the starter, so one day a version may have to know which one it has. */
constexpr int StarterNumber = 1;
/** See hubMain() in src/app/main.cpp. */
using Main = int (*)(int, char**, int, int);

enum TakeResult : int { Taken = 0, NoVersion = 10, NotWhole = 11, DoesNotRun = 12, Older = 13, NotWritten = 14 };

constexpr const char* ProgramFile = "comms-hub.exe";
constexpr const char* LibraryFile = "comms-hub.dll";

/** The name of a folder, or empty when it cannot be one of ours. */
std::string plainName(const Path& folder)
{
    std::string name;
    for (const wchar_t c : folder.filename().wstring())
    {
        if (c < 0x20 || c > 0x7e) { return {}; }
        name += static_cast<char>(c);
    }
    return name;
}

Path ownPath()
{
    std::wstring name(32768, L'\0');
    name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
    return name;
}

struct CloseFile { void operator()(void* file) const { CloseHandle(file); } };
using FileHandle = std::unique_ptr<void, CloseFile>;

FileHandle openFile(const Path& path, DWORD access)
{
    // Right after unpacking, a virus scanner may have the file open.
    for (int attempt = 0; attempt < 50; ++attempt)
    {
        constexpr DWORD Share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
        const HANDLE file = CreateFileW(path.c_str(), access, Share, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file != INVALID_HANDLE_VALUE) { return FileHandle(file); }
        if (GetLastError() != ERROR_SHARING_VIOLATION) { break; }
        Sleep(100);
    }
    return nullptr;
}

/** See Disk.h. */
std::string digest(const Path& path)
{
    struct CloseAlgorithm { void operator()(void* algorithm) const { BCryptCloseAlgorithmProvider(algorithm, 0); } };
    struct EndHash { void operator()(void* hash) const { BCryptDestroyHash(hash); } };
    BCRYPT_ALG_HANDLE rawAlgorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&rawAlgorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) { return {}; }
    const std::unique_ptr<void, CloseAlgorithm> algorithm(rawAlgorithm);
    BCRYPT_HASH_HANDLE rawHash = nullptr;
    if (BCryptCreateHash(rawAlgorithm, &rawHash, nullptr, 0, nullptr, 0, 0) != 0) { return {}; }
    const std::unique_ptr<void, EndHash> hash(rawHash);

    // Windows lets nobody open a program for writing while it runs, so this one's own file is not flushed.
    std::error_code error;
    const bool isSelf = std::filesystem::equivalent(path, ownPath(), error);
    const FileHandle file = openFile(path, isSelf ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE);
    if (!file) { return {}; }
    std::string part(1024 * 1024, '\0');
    DWORD got = 0;
    do
    {
        if (!ReadFile(file.get(), part.data(), static_cast<DWORD>(part.size()), &got, nullptr)) { return {}; }
        if (BCryptHashData(hash.get(), reinterpret_cast<PUCHAR>(part.data()), got, 0) != 0) { return {}; }
    } while (got > 0);
    if (!isSelf && !FlushFileBuffers(file.get())) { return {}; }

    std::array<UCHAR, 32> bytes {};
    if (BCryptFinishHash(hash.get(), bytes.data(), static_cast<ULONG>(bytes.size()), 0) != 0) { return {}; }
    constexpr char Digits[] = "0123456789abcdef";
    std::string text;
    for (const UCHAR byte : bytes) { text += Digits[byte >> 4]; text += Digits[byte & 15]; }
    return text;
}

Main load(const Path& folder)
{
    // The folder of the DLL and Windows, and nowhere else. And no box about a library that is missing: there is a way back.
    DWORD before = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &before);
    const HMODULE program = LoadLibraryExW((folder / LibraryFile).c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetThreadErrorMode(before, nullptr);
    return program ? reinterpret_cast<Main>(reinterpret_cast<void*>(GetProcAddress(program, "hubMain"))) : nullptr;
}

/** The starter only changes when the user installs by hand, since a running copy is a running starter. In one step, like the state. */
bool putStarter(const Path& folder, const Path& root, bool byHand)
{
    const Path place = root / ProgramFile;
    std::error_code error;
    if (!byHand && std::filesystem::exists(place, error)) { return true; }
    const Path fresh = root / "comms-hub.new";
    if (!CopyFileW((folder / ProgramFile).c_str(), fresh.c_str(), FALSE)) { return false; }
    const FileHandle file = openFile(fresh, GENERIC_READ | GENERIC_WRITE);
    const bool isSafe = file && FlushFileBuffers(file.get());
    return isSafe && MoveFileExW(fresh.c_str(), place.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

/** For the uninstaller: every version, by its own list, and the state. What is not ours stays, and so does its folder. */
void removeAll(const Path& root)
{
    std::vector<Path> folders;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(root, error)) { folders.push_back(entry.path()); }
    for (const Path& folder : folders) { if (isFolderName(plainName(folder))) { removeVersion(folder, LibraryFile); } }
    for (const char* file : { StateFile, "state.new", "state.lock", "comms-hub.new" }) { std::filesystem::remove(root / file, error); }
}

/**
 * The installer has unpacked this copy's folder and asks for it to count. Everything is compared and on the disk before the one step
 * that says so. Ended at any moment before that step, the version from before goes on.
 */
TakeResult take(const Path& folder, bool byHand)
{
    const Path root = folder.parent_path();
    const std::string name = plainName(folder);
    if (!isFolderName(name)) { return NoVersion; }
    // By itself nothing ever gets older, and what did not start does not come back.
    const auto mayCome = [&](const State& state)
    {
        const std::string version = versionOf(name);
        return byHand || state.current.empty() || (!state.refuses(version) && compareNumbers(version, state.current) >= 0);
    };
    if (!mayCome(readState(root))) { return Older; }
    if (!isWhole(folder, digest)) { return NotWhole; }
    char program[] = "comms-hub";
    char question[] = "--version";
    char* arguments[] = { program, question, nullptr };
    const Main run = load(folder);
    if (!run || run(2, arguments, StarterNumber, 0) != 0)
    {
        // Windows or a virus scanner does not let it run here. Tomorrow the same file would not do any better.
        if (!byHand) { changeState(root, [&](State& state) { state.failed = state.told = versionOf(name); return true; }); }
        return DoesNotRun;
    }
    if (!putStarter(folder, root, byHand)) { return NotWritten; }

    bool isOlder = false;
    const bool isWritten = changeState(root, [&](State& state)
    {
        isOlder = !mayCome(state);
        if (isOlder) { return false; }
        state = afterInstalling(state, name, byHand);
        return true;
    });
    return isOlder ? Older : isWritten ? Taken : NotWritten;
}

/** Nobody can read the state. The newest version that is there with all its files. */
std::string newestWhole(const Path& root)
{
    std::string best;
    std::error_code error;
    for (auto entry = std::filesystem::directory_iterator(root, error); !error && entry != std::filesystem::directory_iterator(); entry.increment(error))
    {
        const std::string name = plainName(entry->path());
        const bool isNewer = isFolderName(name) && (best.empty() || compareNumbers(name, best) > 0);
        if (isNewer && isWhole(entry->path(), digest)) { best = name; }
    }
    return best;
}

/** True when a copy from this folder runs already. The name lives as long as somebody has it, and no longer, also after a crash. */
bool othersRun(const Path& root)
{
    constexpr std::size_t PrefixLength = 6;
    std::wstring name = L"Local\\Comms Hub " + root.wstring();
    for (std::size_t at = PrefixLength; at < name.size(); ++at) { name[at] = name[at] == L'\\' ? L'/' : static_cast<wchar_t>(std::towlower(name[at])); }
    if (name.size() >= MAX_PATH) { name.erase(PrefixLength, name.size() - (MAX_PATH - 1)); }
    // Started by a copy that is just ending, see startAtTheEnd() in src/app/main.cpp.
    const int patience = GetEnvironmentVariableW(L"COMMSHUB_GOES_ON", nullptr, 0) > 0 ? 200 : 1;
    for (int attempt = 1;; ++attempt)
    {
        const HANDLE mark = CreateMutexW(nullptr, FALSE, name.c_str());
        if (!mark || GetLastError() != ERROR_ALREADY_EXISTS) { return false; } // Never closed: Windows does that when this process ends.
        if (attempt == patience) { return true; }
        CloseHandle(mark);
        Sleep(50);
    }
}

/** Only answers and is gone again, so it says nothing about how the version runs. */
bool isQuestion(int count, char** arguments)
{
    for (int i = 1; i < count; ++i)
    {
        for (const char* one : { "--version", "-v", "--help", "-h", "--self-test", "--self-test-guest" })
        {
            if (std::strcmp(arguments[i], one) == 0) { return true; }
        }
    }
    return false;
}

/** `counted`: becomes 1 when this start is a try of a version that has just come. */
Main choose(const Path& root, bool mayCount, int& counted)
{
    State state = readState(root);
    if (state.current.empty())
    {
        if (const Main besides = load(root)) { return besides; }
        const std::string name = newestWhole(root);
        return name.empty() ? nullptr : load(root / name);
    }
    const bool isAlone = mayCount && !othersRun(root);
    if (isAlone && state.isOnTrial())
    {
        const bool isWritten = changeState(root, [&](State& now) { now = nextStart(now, false); state = now; return true; });
        // The disk is full, say. A try that is not counted could go wrong for ever.
        if (!isWritten && !state.before.empty()) { if (const Main run = load(root / state.before)) { return run; } }
        counted = isWritten && state.isOnTrial() ? 1 : 0;
    }
    if (const Main run = load(root / state.current)) { return run; }
    counted = 0;

    // Something of it is missing or damaged.
    const std::string spare = state.before.empty() ? newestWhole(root) : state.before;
    if (spare.empty() || spare == state.current) { return nullptr; }
    const Main run = load(root / spare);
    if (run)
    {
        changeState(root, [&](State& now)
        {
            now.failed = versionOf(state.current);
            now.current = spare;
            now.before.clear();
            now.tries = State::RanWell;
            return true;
        });
    }
    return run;
}

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    // No library is ever loaded from the folder the program happens to be started in.
    SetDllDirectoryW(L"");
    const Path root = ownPath().parent_path();
    if (__argc == 2 && std::strcmp(__argv[1], "--take") == 0) { return take(root, false); }
    if (__argc == 2 && std::strcmp(__argv[1], "--take-by-hand") == 0) { return take(root, true); }
    if (__argc == 2 && std::strcmp(__argv[1], "--remove-all") == 0) { removeAll(root); return 0; }

    int counted = 0;
    if (const Main run = choose(root, !isQuestion(__argc, __argv), counted)) { return run(__argc, __argv, StarterNumber, counted); }
    MessageBoxW(nullptr, L"A part of Comms Hub is missing or damaged. Install it again. Your apps and sign-ins are kept.", L"Comms Hub could not start",
                MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    return 1;
}
