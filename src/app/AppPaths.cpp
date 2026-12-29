/**
 * @file AppPaths.cpp
 * @brief Folder locations per platform, and their access rights.
 */
#include "app/AppPaths.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#ifdef Q_OS_UNIX
#include <grp.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <algorithm>
#include <cstring>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <memory>
#include <string>
#include <vector>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

#ifdef Q_OS_UNIX

/** The group that many systems make for each user, with nobody else in it. There a new folder is open to its group. */
bool isPrivateGroup(gid_t id)
{
    const passwd* const user = ::getpwuid(::geteuid());
    const group* const own = user && user->pw_gid == id ? ::getgrgid(id) : nullptr;
    return own && std::strcmp(own->gr_name, user->pw_name) == 0 && (!own->gr_mem || !*own->gr_mem);
}

/** Whether others could put a folder of their own in the place of one that lies in `path`. */
Reach reachInto(const QString& path)
{
    constexpr uid_t Unknown = 65534;                        // In a container also the system's own folders look like nobody's.
    struct stat info {};
    const QByteArray name = QFile::encodeName(path);
    if (::stat(name.constData(), &info) != 0) { return Reach::Perhaps; }
    if (info.st_uid != 0 && info.st_uid != Unknown && info.st_uid != ::geteuid()) { return Reach::Certain; }
    if (info.st_mode & S_ISVTX) { return Reach::None; }     // As in /tmp: everybody can only rename what is his.
    if (info.st_mode & S_IWOTH) { return Reach::Certain; }
    if (!(info.st_mode & S_IWGRP)) { return Reach::None; }
    // Where a folder has a list of who may do what, these bits stand for everybody in the list and not for the group.
    const bool hasList = ::getxattr(name.constData(), "system.posix_acl_access", nullptr, 0) > 0;
    return hasList || (info.st_gid != 0 && !isPrivateGroup(info.st_gid)) ? Reach::Perhaps : Reach::None;
}

} // namespace

Reach reachAbove(const QString& folder, bool knowsNoRights)
{
    struct stat own {};
    const bool hasDisk = knowsNoRights && ::stat(QFile::encodeName(folder).constData(), &own) == 0;
    Reach most = Reach::None;
    // A link on the way there can be put elsewhere as well, so both ways count.
    for (const QString& way : { folder, QFileInfo(folder).canonicalFilePath() })
    {
        for (QString path = way; !path.isEmpty() && path != QStringLiteral("/");)
        {
            path = QFileInfo(path).path();
            struct stat info {};
            const bool isSaidForAll = hasDisk && ::stat(QFile::encodeName(path).constData(), &info) == 0 && info.st_dev == own.st_dev;
            most = std::max(most, std::min(reachInto(path), isSaidForAll ? Reach::Perhaps : Reach::Certain));
        }
    }
    return most;
}

namespace
{

#endif
#ifdef Q_OS_WIN

struct FreeLocal { void operator()(void* memory) const { ::LocalFree(memory); } };

std::vector<BYTE> currentUser()
{
    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) { return {}; }
    DWORD size = 0;
    ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> user(size);
    const bool ok = size > 0 && ::GetTokenInformation(token, TokenUser, user.data(), size, &size);
    ::CloseHandle(token);
    return ok ? user : std::vector<BYTE>();
}

PSID sidOf(std::vector<BYTE>& user)
{
    return user.empty() ? nullptr : reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;
}

/** Makes a folder that only this user, the system and administrators can open, whatever the folder above it says. */
bool createPrivately(const QString& path)
{
    std::vector<BYTE> user = currentUser();
    LPWSTR text = nullptr;
    if (user.empty() || !::ConvertSidToStringSidW(sidOf(user), &text)) { return false; }
    const std::unique_ptr<void, FreeLocal> heldText(text);
    const std::wstring rights = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;" + std::wstring(text) + L")";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(rights.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) { return false; }
    const std::unique_ptr<void, FreeLocal> held(descriptor);
    SECURITY_ATTRIBUTES attributes { sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE };
    return ::CreateDirectoryW(QDir::toNativeSeparators(path).toStdWString().c_str(), &attributes);
}

/** Whether somebody else may read or write there. Administrators and the system get everywhere. */
bool isOpenToOthers(const QString& path)
{
    PACL list = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    if (::GetNamedSecurityInfoW(native.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &list, nullptr, &descriptor) != ERROR_SUCCESS)
    {
        return true;
    }
    const std::unique_ptr<void, FreeLocal> held(descriptor);
    if (!list) { return true; }                             // No list at all lets everybody in, as on a USB stick.
    std::vector<BYTE> user = currentUser();
    for (DWORD index = 0; index < list->AceCount; ++index)
    {
        void* entry = nullptr;
        if (!::GetAce(list, index, &entry)) { return true; }
        const auto* const allowed = static_cast<const ACCESS_ALLOWED_ACE*>(entry);
        if (allowed->Header.AceType != ACCESS_ALLOWED_ACE_TYPE) { continue; }
        constexpr DWORD Matters = FILE_READ_DATA | FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_DELETE_CHILD | WRITE_DAC | WRITE_OWNER |
                                  GENERIC_READ | GENERIC_WRITE | GENERIC_ALL;
        const PSID who = const_cast<DWORD*>(&allowed->SidStart);
        const bool isTrusted = (!user.empty() && ::EqualSid(who, sidOf(user))) || ::IsWellKnownSid(who, WinLocalSystemSid) ||
                               ::IsWellKnownSid(who, WinBuiltinAdministratorsSid) || ::IsWellKnownSid(who, WinCreatorOwnerSid);
        if ((allowed->Mask & Matters) && !isTrusted) { return true; }
    }
    return false;
}

bool isBelowHome(const QString& path)
{
    return path.startsWith(QDir::cleanPath(QDir::homePath()) + u'/', Qt::CaseInsensitive);
}

#endif

/** What Linux writes when a program crashes, and no other file that happens to have such a name. */
bool isCoreFile(const QString& path)
{
    constexpr int KindAt = 16;
    constexpr char Core = 4;
    QFile file(path);
    const QByteArray start = file.open(QIODevice::ReadOnly) ? file.read(KindAt + 2) : QByteArray();
    return start.startsWith("\x7f""ELF") && start.size() == KindAt + 2 && start.at(KindAt) == Core && start.at(KindAt + 1) == 0;
}

} // namespace

AppPaths AppPaths::standard()
{
    AppPaths paths;
    paths.data = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
#ifdef Q_OS_WIN
    // Electron keeps its data in the roaming folder; AppDataLocation is that folder plus our own name.
    const QString roaming = QFileInfo(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).path();
#else
    const QString roaming = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
#endif
    if (!roaming.isEmpty()) { paths.electron = roaming + QStringLiteral("/Comms Hub"); }
    return paths;
}

AppPaths AppPaths::custom(const QString& folder)
{
    AppPaths paths;
    paths.data = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    paths.isPicked = true;
    return paths;
}

QString AppPaths::prepare(QString* warning) const
{
    const QString shown = QDir::toNativeSeparators(data);
    if (data.isEmpty()) { return QStringLiteral("Comms Hub could not find a folder for its settings."); }
#ifdef Q_OS_WIN
    // Below the drive itself a new folder is open to everybody who can sign in on this PC. In the user's own folder it is not.
    if (isPicked && !QFileInfo::exists(data) && !isBelowHome(data) && QDir().mkpath(QFileInfo(data).path())) { createPrivately(data); }
#endif
    if (!QDir().mkpath(data)) { return QStringLiteral("Comms Hub could not create its folder %1.").arg(shown); }

    const QFileInfo folder(data);
    if (!folder.isDir() || !folder.isWritable()) { return QStringLiteral("Comms Hub cannot write to its folder %1.").arg(shown); }
#ifdef Q_OS_UNIX
    // Cookies live below: another account must not own the folder, nor be able to look inside it.
    if (folder.ownerId() != ::geteuid()) { return QStringLiteral("The folder %1 belongs to another user.").arg(shown); }
    const bool isPrivate = QFile::setPermissions(data, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    // USB sticks and some network drives know no rights, and a few of them say yes all the same.
    struct stat info {};
    const bool isOpen = ::stat(QFile::encodeName(data).constData(), &info) != 0 || (info.st_mode & (S_IRWXG | S_IRWXO)) != 0;
    if (!isPrivate && !isPicked) { return QStringLiteral("Comms Hub could not make its folder %1 private.").arg(shown); }
    const Reach reach = isPicked ? reachAbove(data, isOpen) : Reach::None;
    if (reach == Reach::Certain)
    {
        return QStringLiteral("Other users may write in a folder above %1, and could put one of their own in its place. "
                              "Change the rights of that folder, or choose another place.").arg(shown);
    }
    const bool isShared = reach == Reach::Perhaps || isOpen;
#else
    const bool isShared = isPicked && !isBelowHome(data) && isOpenToOthers(data);
#endif
    if (warning && isShared)
    {
        *warning = QStringLiteral("Other users of this computer may be able to open %1, where your sign-ins are kept.").arg(shown);
    }
    return {};
}

void AppPaths::discardDumps() const
{
    QDir reports(profiles() + u"/EBWebView/Crashpad/reports"_s); // Edge's own, and it makes them when the user has never been asked.
    for (const QString& name : reports.entryList({ u"*.dmp"_s }, QDir::Files | QDir::Hidden)) { reports.remove(name); }
    if (isPicked) { return; }
    QDir folder(data);
    for (const QString& name : folder.entryList({ u"core"_s, u"core.*"_s }, QDir::Files | QDir::Hidden))
    {
        if (isCoreFile(folder.filePath(name))) { folder.remove(name); }
    }
}

} // namespace hub
