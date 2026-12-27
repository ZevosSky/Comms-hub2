/**
 * @file Autostart.cpp
 * @brief Login item for both platforms.
 */
#include "app/Autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace hub::autostart
{

namespace
{

#ifdef Q_OS_WIN
// The uninstaller (packaging/windows/installer.nsi) removes the same value.
constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RunValue[] = L"CommsHubNative";
#else
QString desktopFilePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + u"/autostart/com.garyyang.commshub.native.desktop"_s;
}
#endif

} // namespace

QString programPath()
{
    const QString self = QCoreApplication::applicationFilePath();
#ifdef Q_OS_LINUX
    // Trusted only when this very program runs from the image: a parent process may have left its own values behind.
    const QString image = qEnvironmentVariable("APPIMAGE");
    const QString mount = qEnvironmentVariable("APPDIR");
    if (!image.isEmpty() && !mount.isEmpty() && self.startsWith(QDir(mount).absolutePath() + u'/')) { return image; }
#endif
    return self;
}

QString quoteExecArgument(const QString& argument)
{
    QString quoted = u"\""_s;
    for (const QChar c : argument)
    {
        // Nothing in the format can carry a line break or another control character.
        if (c.unicode() < 0x20 || c.unicode() == 0x7f) { return {}; }
        // Inside quotes these four take a backslash, and the file format wants that backslash doubled.
        if (c == u'\\') { quoted += u"\\\\\\\\"_s; }
        else if (c == u'"' || c == u'`' || c == u'$') { quoted += u"\\\\"_s + c; }
        else if (c == u'%') { quoted += u"%%"_s; }
        else { quoted += c; }
    }
    return quoted + u'"';
}

QString desktopEntry(const QString& program)
{
    const QString exec = program.isEmpty() ? QString() : quoteExecArgument(program);
    if (exec.isEmpty()) { return {}; }
    return u"[Desktop Entry]\n"
           "Type=Application\n"
           "Name=Comms Hub\n"
           "Comment=Start Comms Hub in the background\n"
           "Exec=%1 --hidden\n"
           "Icon=com.garyyang.commshub.native\n"
           "Terminal=false\n"
           "X-GNOME-Autostart-enabled=true\n"_s.arg(exec);
}

QString runCommand(const QString& program)
{
    // A path cannot contain a quote on Windows, so wrapping it is enough.
    return u"\"%1\" --hidden"_s.arg(QDir::toNativeSeparators(program));
}

#ifdef Q_OS_WIN

QString setEnabled(bool enabled, const QString& program)
{
    LSTATUS status = ERROR_SUCCESS;
    if (enabled)
    {
        const std::wstring command = runCommand(program).toStdWString();
        const DWORD bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
        status = ::RegSetKeyValueW(HKEY_CURRENT_USER, RunKey, RunValue, REG_SZ, command.c_str(), bytes);
    }
    else
    {
        status = ::RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey, RunValue);
        if (status == ERROR_FILE_NOT_FOUND) { status = ERROR_SUCCESS; }
    }
    return status == ERROR_SUCCESS ? QString() : u"Windows did not accept the change (error %1)."_s.arg(status);
}

bool isEnabled()
{
    return ::RegGetValueW(HKEY_CURRENT_USER, RunKey, RunValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

#else

QString setEnabled(bool enabled, const QString& program)
{
    const QString path = desktopFilePath();
    if (!enabled)
    {
        return !QFileInfo::exists(path) || QFile::remove(path) ? QString() : u"%1 could not be removed."_s.arg(path);
    }
    const QString entry = desktopEntry(program);
    if (entry.isEmpty()) { return u"The program's path cannot be written to a desktop file."_s; }
    QSaveFile file(path);
    if (!QDir().mkpath(QFileInfo(path).path()) || !file.open(QIODevice::WriteOnly) || file.write(entry.toUtf8()) < 0
        || !file.commit())
    {
        return u"%1 could not be written: %2"_s.arg(path, file.errorString());
    }
    return {};
}

bool isEnabled()
{
    return QFileInfo::exists(desktopFilePath());
}

#endif

} // namespace hub::autostart
