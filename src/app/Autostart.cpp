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

#include <array>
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
// Where Windows keeps the switches of its own list of startup apps, under the same value name.
constexpr wchar_t ApprovedKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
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
    // Both packages have this name for it, so an item that uses it survives the change from one to the other.
    const QString packaged = u"/usr/bin/comms-hub"_s;
    if (QFileInfo(packaged).canonicalFilePath() == QFileInfo(self).canonicalFilePath()) { return packaged; }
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
        if (status == ERROR_SUCCESS) { ::RegDeleteKeyValueW(HKEY_CURRENT_USER, ApprovedKey, RunValue); }
    }
    else
    {
        status = ::RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey, RunValue);
        if (status == ERROR_FILE_NOT_FOUND) { status = ERROR_SUCCESS; }
    }
    return status == ERROR_SUCCESS ? QString() : u"Windows did not accept the change (error %1)."_s.arg(status);
}

Item item(const QString& program)
{
    // One more than a Run value may hold. A longer one is not ours, and RegGetValueW refuses it.
    std::array<wchar_t, 2048> text {};
    DWORD bytes = static_cast<DWORD>(text.size() * sizeof(wchar_t));
    const LSTATUS found = ::RegGetValueW(HKEY_CURRENT_USER, RunKey, RunValue, RRF_RT_REG_SZ, nullptr, text.data(), &bytes);
    if (found == ERROR_FILE_NOT_FOUND) { return Item::None; }

    // An odd first byte means that the user switched the item off there.
    std::array<BYTE, 12> approved {};
    DWORD size = static_cast<DWORD>(approved.size());
    const LSTATUS asked = ::RegGetValueW(HKEY_CURRENT_USER, ApprovedKey, RunValue, RRF_RT_REG_BINARY, nullptr, approved.data(), &size);
    if (asked == ERROR_SUCCESS && size > 0 && (approved.front() & 1) != 0) { return Item::Off; }

    const bool ours = found == ERROR_SUCCESS && QString::fromWCharArray(text.data()).compare(runCommand(program), Qt::CaseInsensitive) == 0;
    return ours ? Item::On : Item::Foreign;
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

Item item(const QString& program)
{
    QFile file(desktopFilePath());
    if (!file.open(QIODevice::ReadOnly)) { return Item::None; }
    const QStringList lines = QString::fromUtf8(file.read(64 * 1024)).split(u'\n');
    // What the settings of KDE, Xfce and GNOME write when an item is switched off there.
    if (lines.contains(u"Hidden=true"_s) || lines.contains(u"X-GNOME-Autostart-enabled=false"_s)) { return Item::Off; }
    return lines.contains(u"Exec=%1 --hidden"_s.arg(quoteExecArgument(program))) ? Item::On : Item::Foreign;
}

#endif

} // namespace hub::autostart
