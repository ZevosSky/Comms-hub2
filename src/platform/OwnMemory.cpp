/**
 * @file OwnMemory.cpp
 * @brief Linux: one switch of the kernel, and who needs it open at the moment. Windows: one list of rights.
 */
#include "platform/OwnMemory.h"

#include <cstdlib>
#include <utility>

#ifdef __linux__
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#ifdef __GLIBC__
#include "vault/CryptoMemory.h"                             // Whether this build leaves the heap to the sanitizer.

#include <cstring>
#include <malloc.h>
#include <new>
#endif
#ifdef _WIN32
#include <windows.h>
#include <sddl.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <iterator>
#include <memory>
#include <string>
#endif

namespace hub
{

namespace
{

/** Whoever works on the program may want to look into it. The variable means nothing to a program that people get. */
bool isLeftOpen()
{
#ifdef QT_NO_DEBUG
    return false;
#else
    static const bool isSet = qEnvironmentVariableIsSet("COMMSHUB_OPEN_MEMORY");
    return isSet;
#endif
}

} // namespace

#ifdef __linux__

namespace
{

/** What the C library fills freed memory with. Any number but 0, which switches it off. */
constexpr int Filling = 85;

/**
 * From this size on a piece gets pages of its own, and the system has them back at once when it is freed. The C library starts with the
 * same size but raises it by itself, up to 32 MB. The holes that large pieces then leave in the heap stay taken, with the filling in
 * them: with a simulated graphics card about 90 MB when ten apps were open. Without a card the pictures of pages are such pieces.
 * This also keeps the C library from raising the other limit, from which on it gives back what is free at the end of the heap.
 */
constexpr int LargePiece = 128 * 1024;

bool isWanted = false;                                      ///< closeMemory() has been called.
int openings = 0;
rlimit ownCoreLimit {};                                     ///< As this program was started.
bool isLimited = false;

/** The kernel writes no core file of a closed process. The limit is for the time before, and for what is started in it: the pages. */
void limitCoreFiles(bool limit)
{
    if (limit == isLimited) { return; }
    if (limit)
    {
        if (getrlimit(RLIMIT_CORE, &ownCoreLimit) != 0) { return; }
        const rlimit none { 0, ownCoreLimit.rlim_max };
        if (setrlimit(RLIMIT_CORE, &none) != 0) { return; }
    }
    // Programs that are started from here, such as a web browser, get back what the user has set.
    else if (setrlimit(RLIMIT_CORE, &ownCoreLimit) != 0) { return; }
    isLimited = limit;
}

void apply()
{
    if (isLeftOpen() || !isWanted) { return; }
    const bool closed = openings == 0;
    if (!closed) { limitCoreFiles(true); }
    prctl(PR_SET_DUMPABLE, closed ? 0 : 1, 0, 0, 0);
    if (closed) { limitCoreFiles(false); }
}

} // namespace

void guardMemory()
{
    if (isLeftOpen()) { return; }
    limitCoreFiles(true);
#ifdef __GLIBC__
    mallopt(M_MMAP_THRESHOLD, LargePiece);
#endif
}

void overwriteAllFreed()
{
#ifdef __GLIBC__
    static bool isDone = false;
    if (isLeftOpen() || std::exchange(isDone, true)) { return; }
    // Other threads may be at work in the C library. They find the old number or the new one. The way back would not be safe: calloc()
    // looks at it twice, and would then hand out the filling for zeros.
    mallopt(M_PERTURB, Filling);
    malloc_trim(0);                                         // What is free already is not filled any more. Whole pages of it go back.
#endif
}

void closeMemory()
{
    isWanted = true;
    apply();
}

bool isOpenToOthers(qint64 processId)
{
    char map[40];
    char memory[40];
    std::snprintf(map, sizeof(map), "/proc/%lld/maps", static_cast<long long>(processId));
    std::snprintf(memory, sizeof(memory), "/proc/%lld/mem", static_cast<long long>(processId));
    const pid_t other = fork();
    if (other == 0)
    {
        // Only async-signal-safe calls between fork and _exit. Some systems keep the memory itself from everybody, and then this
        // would find nothing out. What lies where takes the same right without that rule.
        const bool isOpen = open(map, O_RDONLY | O_CLOEXEC) >= 0 || open(memory, O_RDONLY | O_CLOEXEC) >= 0;
        _exit(isOpen ? 1 : 0);
    }
    int status = 0;
    while (other > 0 && waitpid(other, &status, 0) < 0)
    {
        if (errno != EINTR) { return true; }
    }
    return other < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0;
}

MemoryOpening::MemoryOpening()
{
    ++openings;
    apply();
}

MemoryOpening::~MemoryOpening()
{
    --openings;
    apply();
}

#elif defined(_WIN32)

namespace
{

struct HandleCloser
{
    using pointer = HANDLE;
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<HANDLE, HandleCloser>;

struct LocalFreer
{
    void operator()(void* memory) const { LocalFree(memory); }
};

Handle ownToken()
{
    HANDLE token = nullptr;
    OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY, &token);
    return Handle(token);
}

/** As the lists of rights name the user of this program. Empty: Windows does not say. */
std::wstring userName()
{
    const Handle token = ownToken();
    alignas(TOKEN_USER) std::array<BYTE, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> user {};
    DWORD size = 0;
    LPWSTR text = nullptr;
    if (!token || !GetTokenInformation(token.get(), TokenUser, user.data(), static_cast<DWORD>(user.size()), &size) ||
        !ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid, &text))
    {
        return {};
    }
    const std::unique_ptr<wchar_t, LocalFreer> kept(text);
    return text;
}

/** Of a library of Windows. */
template <class Function>
Function entryPoint(HMODULE library, const char* name)
{
    // Through void*: a direct cast between unrelated function types is what -Wcast-function-type warns about.
    return library ? reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(library, name))) : nullptr;
}

/** Windows and administrators (SY, BA): everything. The user's programs: see OwnMemory.h. The owner (OW) could change the list, were he not named. */
bool closeProcess()
{
    constexpr DWORD ForOthers = SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_QUERY_INFORMATION;
    const std::wstring user = userName();
    if (user.empty()) { return false; }
    wchar_t rights[16];
    std::swprintf(rights, std::size(rights), L"0x%lx", static_cast<unsigned long>(ForOthers));
    const std::wstring list = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;" + std::wstring(rights) + L";;;" + user + L")(A;;RC;;;OW)";
    PSECURITY_DESCRIPTOR made = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(list.c_str(), SDDL_REVISION_1, &made, nullptr)) { return false; }
    const std::unique_ptr<void, LocalFreer> kept(made);
    return SetKernelObjectSecurity(GetCurrentProcess(), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, made) != 0;
}

/** While it lives, this thread asks as a program without the rights of an administrator would. */
class OrdinaryUser
{
public:
    OrdinaryUser()
    {
        alignas(SID) std::array<BYTE, SECURITY_MAX_SID_SIZE> administrators {};
        DWORD size = static_cast<DWORD>(administrators.size());
        const Handle own = ownToken();
        if (!own || !CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, administrators.data(), &size)) { return; }
        SID_AND_ATTRIBUTES without { administrators.data(), 0 };
        HANDLE made = nullptr;
        if (!CreateRestrictedToken(own.get(), DISABLE_MAX_PRIVILEGE, 1, &without, 0, nullptr, 0, nullptr, &made)) { return; }
        const Handle token(made);
        m_isOne = ImpersonateLoggedOnUser(made) != 0;
    }
    ~OrdinaryUser()
    {
        if (m_isOne) { RevertToSelf(); }
    }
    OrdinaryUser(const OrdinaryUser&) = delete;
    OrdinaryUser& operator=(const OrdinaryUser&) = delete;

private:
    bool m_isOne = false;
};

} // namespace

void guardMemory()
{
    if (isLeftOpen()) { return; }
    // Without the list the program works as well, and the self-test tells.
    closeProcess();
    // The heap is left out of the report about a crash. By name, because werapi.h does not compile with MinGW.
    using SetFlags = HRESULT(WINAPI*)(DWORD);
    constexpr DWORD NoHeap = 1; // WER_FAULT_REPORTING_FLAG_NOHEAP.
    if (const auto setFlags = entryPoint<SetFlags>(GetModuleHandleW(L"kernel32.dll"), "WerSetFlags")) { setFlags(NoHeap); }
}

void overwriteAllFreed() {}
void closeMemory() {}

bool isOpenToOthers(qint64 processId)
{
    const OrdinaryUser asking;
    // Each of them leads to the memory: at once, by code or by a handle that is brought in, or by changing the list.
    constexpr DWORD Rights[] { PROCESS_VM_READ, PROCESS_VM_WRITE, PROCESS_VM_OPERATION, PROCESS_CREATE_THREAD, PROCESS_DUP_HANDLE,
                               PROCESS_SET_INFORMATION, WRITE_DAC, WRITE_OWNER };
    return std::ranges::any_of(Rights, [processId](DWORD right)
                               { return static_cast<bool>(Handle(OpenProcess(right, FALSE, static_cast<DWORD>(processId)))); });
}

bool isOpenByWindow(quintptr window)
{
    using FromWindow = HANDLE(WINAPI*)(HWND);
    const auto processOf = entryPoint<FromWindow>(LoadLibraryExW(L"oleacc.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "GetProcessHandleFromHwnd");
    const OrdinaryUser asking;
    const Handle process(processOf ? processOf(reinterpret_cast<HWND>(window)) : nullptr);
    HANDLE reading = nullptr;
    if (process) { DuplicateHandle(GetCurrentProcess(), process.get(), GetCurrentProcess(), &reading, PROCESS_VM_READ, FALSE, 0); }
    return static_cast<bool>(Handle(reading));
}

bool canBeEndedByOthers(qint64 processId)
{
    const OrdinaryUser asking;
    constexpr DWORD Rights = SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_QUERY_INFORMATION;
    return static_cast<bool>(Handle(OpenProcess(Rights, FALSE, static_cast<DWORD>(processId))));
}

MemoryOpening::MemoryOpening() = default;
MemoryOpening::~MemoryOpening() {}

#else

void guardMemory() {}
void overwriteAllFreed() {}
void closeMemory() {}
bool isOpenToOthers(qint64) { return true; }
MemoryOpening::MemoryOpening() = default;
MemoryOpening::~MemoryOpening() {}

#endif

} // namespace hub

#if defined(__GLIBC__) && !defined(HUB_HAS_ADDRESS_SANITIZER)

namespace
{

/**
 * To the end of the piece, which may lie behind what was asked for. Where the compiler sees how much that was, _FORTIFY_SOURCE takes it for a
 * mistake and ends the program, so this is never a part of its caller.
 *
 * The second word is left alone. The C library keeps its mark there while it holds a small piece, and by that it notices when somebody gives
 * the same one back twice. In most cases it sets the mark now, and that overwrites the word as well.
 */
[[gnu::noinline]] void overwriteAndFree(void* piece) noexcept
{
    constexpr std::size_t Kept = 2 * sizeof(void*);
    if (const std::size_t size = malloc_usable_size(piece); size > Kept)
    {
        *static_cast<void* volatile*>(piece) = nullptr;     // Volatile, or the compiler leaves it out: nobody reads it any more.
        explicit_bzero(static_cast<char*>(piece) + Kept, size - Kept);
    }
    std::free(piece);
}

} // namespace

// For the whole process, the browser engine and the driver of the graphics card included. By the C++ standard every other form calls one of
// these. operator new stays the C++ library's: whoever asks, it has the piece from malloc() or aligned_alloc(), and free() takes both.
void operator delete(void* piece) noexcept { overwriteAndFree(piece); }
void operator delete(void* piece, std::size_t) noexcept { overwriteAndFree(piece); }
void operator delete(void* piece, std::align_val_t) noexcept { overwriteAndFree(piece); }
void operator delete(void* piece, std::size_t, std::align_val_t) noexcept { overwriteAndFree(piece); }

#endif
