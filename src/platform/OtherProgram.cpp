/**
 * @file OtherProgram.cpp
 * @brief The list of installed programs on Windows, the desktop entries on Linux.
 */
#include "platform/OtherProgram.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>

#ifdef Q_OS_LINUX
#include "core/DesktopEntry.h"
#include "platform/dock/LayerStage.h"

#include <QFile>
#include <QGuiApplication>
#include <QPointer>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QWidget>

#include <fcntl.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

#ifdef Q_OS_LINUX

namespace
{

constexpr qint64 MaxEntryBytes = 256 * 1024;                // One has a few KiB, with all its languages.

/** Null for a name that is not to be found. One with a folder in it has to have all of them. */
QString executable(const QString& name)
{
    if (name.isEmpty() || (name.contains(u'/') && !name.startsWith(u'/'))) { return {}; }
    return QStandardPaths::findExecutable(name);
}

std::optional<FoundProgram> usable(const DesktopEntry& entry)
{
    const QString file = entry.command.isEmpty() ? QString() : executable(entry.command.constFirst());
    if (file.isEmpty() || (!entry.tryExec.isEmpty() && executable(entry.tryExec).isEmpty())) { return std::nullopt; }
    const bool hasFolder = entry.folder.startsWith(u'/') && QFileInfo(entry.folder).isDir();
    return FoundProgram { file, entry.command.sliced(1), hasFolder ? entry.folder : QDir::homePath() };
}

} // namespace

std::optional<FoundProgram> findProgramIn(const QStringList& folders, const programs::Program& program)
{
    for (const QLatin1StringView name : program.desktop)
    {
        for (const QString& folder : folders)
        {
            QFile file(folder + u'/' + name);
            if (!file.open(QIODevice::ReadOnly)) { continue; }
            const std::optional<DesktopEntry> entry = readDesktopEntry(file.read(MaxEntryBytes), file.fileName());
            if (!entry) { break; }
            if (std::optional<FoundProgram> found = usable(*entry)) { return found; }
            break;
        }
    }
    return std::nullopt;
}

std::optional<FoundProgram> findProgram(const programs::Program& program)
{
    QStringList folders = QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation);
    // Flatpak tells its own to the desktop's session. One that has begun before Flatpak was installed does not know them.
    folders.append(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/flatpak/exports/share/applications"_s);
    folders.append(u"/var/lib/flatpak/exports/share/applications"_s);
    return findProgramIn(folders, program);
}

void askLeave(const QObject* context, const QWidget* ours, const std::function<void(const QString&)>& answer)
{
    const auto later = [context = QPointer(context), answer](const QString& leave) { if (context) { answer(leave); } };
    if (!QGuiApplication::platformName().startsWith("wayland"_L1) || !askStartToken(ours ? ours->windowHandle() : nullptr, later)) { answer({}); }
}

bool startProgram(const FoundProgram& program, const QString& leave)
{
    keepFilesToOurselves();
    QProcess process;
    process.setProgram(program.file);
    process.setArguments(program.arguments);
    process.setWorkingDirectory(program.folder);
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // The second one is the older name, for programs that still run on X11.
    for (const QString& name : { u"XDG_ACTIVATION_TOKEN"_s, u"DESKTOP_STARTUP_ID"_s })
    {
        if (leave.isEmpty()) { environment.remove(name); }  // One of our own start would be used up.
        else { environment.insert(name, leave); }
    }
    process.setProcessEnvironment(environment);
    return process.startDetached();
}

void keepFilesToOurselves()
{
    // The engine opens the files of the profiles in a way that lets every program we start have them, some even for writing.
    for (const QString& open : QDir(u"/proc/self/fd"_s).entryList(QDir::Files | QDir::System))
    {
        if (const int number = open.toInt(); number > STDERR_FILENO) { ::fcntl(number, F_SETFD, FD_CLOEXEC); }
    }
}

#elif defined(Q_OS_WIN)

namespace
{

QString valueOf(HKEY key, const wchar_t* name)
{
    wchar_t text[1024] {};
    DWORD bytes = sizeof text;
    return RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, text, &bytes) == ERROR_SUCCESS ? QString::fromWCharArray(text) : QString();
}

/** `view`: programs of 32 bits and of 64 have a list each. */
QStringList foldersOf(QLatin1StringView entry, REGSAM view)
{
    const std::wstring path = (uR"(SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\)"_s + entry).toStdWString();
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_QUERY_VALUE | view, &key) != ERROR_SUCCESS) { return {}; }
    const QStringList folders = programs::installFolders(valueOf(key, L"InstallLocation"), valueOf(key, L"DisplayIcon"), valueOf(key, L"UninstallString"));
    RegCloseKey(key);
    return folders;
}

} // namespace

std::optional<FoundProgram> findProgram(const programs::Program& program)
{
    for (const programs::WindowsEntry& one : program.windows)
    {
        for (const REGSAM view : { REGSAM(KEY_WOW64_64KEY), REGSAM(KEY_WOW64_32KEY) })
        {
            for (const QString& folder : foldersOf(one.entry, view))
            {
                const QString file = QDir(folder).filePath(one.file);
                if (QFileInfo(file).isFile()) { return FoundProgram { QDir::toNativeSeparators(file), {}, folder }; }
            }
        }
    }
    return std::nullopt;
}

void askLeave(const QObject*, const QWidget*, const std::function<void(const QString&)>& answer)
{
    answer({});
}

bool startProgram(const FoundProgram& program, const QString&)
{
    QProcess process;
    process.setProgram(program.file);
    process.setArguments(program.arguments);
    process.setWorkingDirectory(program.folder);
    // Qt lets it have whatever a library in our process has opened for programs that it starts itself.
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* how)
    {
        how->inheritHandles = false;
        how->startupInfo->dwFlags &= ~DWORD(STARTF_USESTDHANDLES); // They would have to be inherited.
    });
    qint64 id = 0;
    if (!process.startDetached(&id)) { return false; }
    // Windows lets only the program in front, or the one that got the last click, hand the front on. That is us, for this moment.
    if (id > 0) { AllowSetForegroundWindow(DWORD(id)); }
    return true;
}

void keepFilesToOurselves() {}

#endif

} // namespace hub
