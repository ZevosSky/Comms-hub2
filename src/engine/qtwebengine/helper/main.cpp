/**
 * @file main.cpp
 * @brief The packages' own QtWebEngineProcess. It does what Qt's does, and closes the memory of the pages to other programs of the user.
 *
 * A page builds its sandbox in a namespace that belongs to the user, and the owner of a namespace may look into everything in it.
 * Only a program file that its user can run but not read (owner root, rights 0711) keeps the memory out of that. So this has to
 * be a file of our own, and it helps nobody whose copy belongs to them.
 */
#include <QCoreApplication>

#include <cstdarg>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

// All of Qt's own program lies in the library. These three it calls there have no header.
namespace QtWebEngineCore
{
int processMain(int argc, const char** argv);
}
namespace sandbox
{
tm* localtime_override(const time_t* time);
tm* localtime_r_override(const time_t* time, tm* result);
}

// In the sandbox the C library finds no time zones. Chromium asks another process, and its library expects that here, as in Qt's.
extern "C" __attribute__((visibility("default"))) tm* localtime(const time_t* time) noexcept
{
    return sandbox::localtime_override(time);
}

extern "C" __attribute__((visibility("default"))) tm* localtime_r(const time_t* time, tm* result) noexcept
{
    return sandbox::localtime_r_override(time, result);
}

/** Takes the library's calls on their way to the kernel: right after this one a process gets the filter that is the last of its sandbox. */
extern "C" __attribute__((visibility("default"))) int prctl(int option, ...) noexcept
{
    va_list list;
    va_start(list, option);
    unsigned long values[4];
    for (unsigned long& value : values) { value = va_arg(list, unsigned long); }
    va_end(list);
    if (option == PR_SET_NO_NEW_PRIVS) { syscall(SYS_prctl, PR_SET_DUMPABLE, 0, 0, 0, 0); }
    return static_cast<int>(syscall(SYS_prctl, option, values[0], values[1], values[2], values[3]));
}

int main(int argc, char** argv)
{
    // The process that all pages come from has to be open while it builds the sandbox, or that gets weaker without a word. It never
    // holds a page itself. The others are closed from the start, because nobody may read this file.
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--type=zygote") == 0) { syscall(SYS_prctl, PR_SET_DUMPABLE, 1, 0, 0, 0); }
    }
    // Chromium writes the name of the process over the arguments, and Qt goes on reading its own.
    std::vector<std::string> texts(argv, argv + argc);
    std::vector<char*> pointers;
    for (std::string& text : texts) { pointers.push_back(text.data()); }
    pointers.push_back(nullptr);
    int count = argc;
    const QCoreApplication application(count, pointers.data());
    return QtWebEngineCore::processMain(argc, const_cast<const char**>(argv));
}
