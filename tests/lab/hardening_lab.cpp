/**
 * @file hardening_lab.cpp
 * @brief Asks a real Windows which of its protections the finished program really gets. Nothing in it is a test: the log is the result.
 *
 * Who asks, for how long and how to read the lines: see Lab.h. It looks only at the comms-hub.exe that lies in its own folder, at the
 * libraries beside it, and at the processes which that program starts for its own self-test. Without a comms-hub.exe there it does nothing.
 *
 * QUESTIONS (hardening_lab.exe [letters]; without letters both, in about two minutes)
 *  P  What do the program and its libraries announce: random addresses (ASLR, with high entropy), no code in data (DEP), checked jumps
 *     (Control Flow Guard), checked returns (CET shadow stack)? Decides whether the build should be refused when one is missing.
 *  Q  Does the self-test pass, and what does Windows really give the program and the processes of Edge while it runs?
 *     Decides about /CETCOMPAT, with which the program has to be built for this. If the machine has no shadow stacks, P and Q say only that
 *     it does no harm there. Input methods, screen readers and drivers load into our process as well: those are for a person to try.
 */
#include "Lab.h"

using namespace lab;

namespace
{

std::wstring ownFolder() { return ownPath().substr(0, ownPath().rfind(L'\\')); }

/** What a file announces that is missing. Nothing at all: it cannot be read. */
std::optional<std::string> missingIn(const std::wstring& path)
{
    const HMODULE image = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE); // Nothing of it runs.
    if (!image) { return std::nullopt; }
    const auto* const base = reinterpret_cast<const std::uint8_t*>(reinterpret_cast<std::uintptr_t>(image) & ~std::uintptr_t { 0xffff });
    const auto* const head = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const WORD has = head->OptionalHeader.DllCharacteristics;
    std::string missing;
    const auto want = [&](bool isThere, const char* what) { if (!isThere) { missing += std::string(missing.empty() ? "" : ", ") + what; } };
    want(has & IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE, "random addresses");
    want(has & IMAGE_DLLCHARACTERISTICS_HIGH_ENTROPY_VA, "high entropy");
    want(has & IMAGE_DLLCHARACTERISTICS_NX_COMPAT, "no code in data");
    want(has & IMAGE_DLLCHARACTERISTICS_GUARD_CF, "checked jumps");
    const IMAGE_DATA_DIRECTORY& debug = head->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
    bool hasShadowStack = false;
    for (DWORD n = 0; n < debug.Size / sizeof(IMAGE_DEBUG_DIRECTORY); ++n)
    {
        constexpr DWORD MoreCharacteristics = 20; // IMAGE_DEBUG_TYPE_EX_DLLCHARACTERISTICS, which older SDKs lack. Its first bit is CET.
        const auto& entry = reinterpret_cast<const IMAGE_DEBUG_DIRECTORY*>(base + debug.VirtualAddress)[n];
        if (entry.Type == MoreCharacteristics && entry.AddressOfRawData != 0) { hasShadowStack = (base[entry.AddressOfRawData] & 1) != 0; }
    }
    want(hasShadowStack, "checked returns");
    FreeLibrary(image);
    return missing;
}

void whatTheFilesSay()
{
    const std::wstring folder = ownFolder();
    for (const std::string name : { "comms-hub.exe", "comms-hub.dll" }) // The starter and the program itself.
    {
        const auto program = missingIn(folder + L"\\" + std::wstring(name.begin(), name.end()));
        control(name + " lies beside this program and can be read", program.has_value());
        if (!program) { return; }
        decides(name + " announces every protection", program->empty(), program->empty() ? "nothing is missing" : "missing: " + *program);
    }
    std::map<std::string, std::string> libraries;
    for (const std::wstring& name : filesIn(folder))
    {
        if (!name.ends_with(L".dll")) { continue; }
        const auto missing = missingIn(folder + L"\\" + name);
        libraries[!missing ? "not readable" : missing->empty() ? "nothing" : *missing] += " " + narrow(name);
    }
    for (const auto& [missing, names] : libraries) { answer("libraries in which is missing: " + missing, names.substr(1)); }
}

/** The first word of what Windows says about one of them. Not set: it does not say. */
std::optional<DWORD> policy(HANDLE process, int which)
{
    DWORD flags = 0;
    const BOOL isKnown = GetProcessMitigationPolicy(process, static_cast<PROCESS_MITIGATION_POLICY>(which), &flags, sizeof flags);
    return isKnown ? std::optional(flags) : std::nullopt;
}

void whatWindowsGives()
{
    constexpr int ShadowStack = 15; // ProcessUserShadowStackPolicy, which older SDKs lack.
    using Available = BOOL (WINAPI*)(DWORD);
    const auto available = function<Available>(GetModuleHandleW(L"kernel32.dll"), "IsUserCetAvailableInEnvironment");
    const bool hasCet = available && available(0);
    answer("this machine has shadow stacks", yes(hasCet));

    const PROCESS_INFORMATION made = startProgram(ownFolder() + L"\\comms-hub.exe", "--self-test");
    control("comms-hub.exe lies beside this program and starts", made.hProcess != nullptr);
    if (!made.hProcess) { return; }
    const double from = now();
    const auto isDone = [&] { return WaitForSingleObject(made.hProcess, 0) == WAIT_OBJECT_0; };
    // At its busiest every kind of process is there. The same line is not printed twice.
    std::set<std::string> seen;
    bool isProtected = false;
    waitFor([&]
    {
        pause(1'000);
        for (const DWORD id : labProcesses())
        {
            const HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, id);
            wchar_t path[1024];
            DWORD length = 1024;
            if (process && id != GetCurrentProcessId() && QueryFullProcessImageNameW(process, 0, path, &length))
            {
                const std::string whole = narrow(std::wstring_view(path, length));
                const auto word = [](const std::optional<DWORD>& flags) { return flags ? yes(*flags & 1) : "not said"; };
                const auto shadow = policy(process, ShadowStack);
                seen.insert(std::format("{}: random addresses {}, checked jumps {}, checked returns {}", whole.substr(whole.rfind('\\') + 1),
                                        word(policy(process, ProcessASLRPolicy)), word(policy(process, ProcessControlFlowGuardPolicy)), word(shadow)));
                isProtected = isProtected || (id == made.dwProcessId && shadow && (*shadow & 1));
            }
            if (process) { CloseHandle(process); }
        }
        return isDone();
    }, 200'000);
    for (const std::string& one : seen) { answer("what Windows gives", one); }
    DWORD code = 0;
    GetExitCodeProcess(made.hProcess, &code);
    decides("the self-test passes", isDone() && code == 0,
            isDone() ? std::format("code {} after {:.0f} s", code, (now() - from) / 1000) : "not done in time");
    if (hasCet) { decides("the program runs with checked returns", isProtected, yes(isProtected)); }
    CloseHandle(made.hThread);
    CloseHandle(made.hProcess);
}

} // namespace

int main(int count, char** values)
{
    return run(count, values, 5, { { 'P', 60, false, whatTheFilesSay }, { 'Q', 240, true, whatWindowsGives } });
}
