/**
 * @file UpdateInstallWindows.cpp
 * @brief Runs our own installer beside the running program. It only unpacks into a new folder, see src/starter/main.cpp.
 */
#include "app/UpdateInstall.h"

#include "core/Version.h"
#include "update/Copy.h"

#include <QDir>
#include <QFile>
#include <QUuid>

#include <qt_windows.h>

#include <chrono>
#include <vector>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int InstallMs = 10 * 60 * 1000;
constexpr DWORD StopCheckMs = 100;
/** A folder that nobody uses may be one that an installer is just filling. */
constexpr std::chrono::hours TidyAge(24);

struct CloseIt { void operator()(void* handle) const { CloseHandle(handle); } };
using Handle = std::unique_ptr<void, CloseIt>;

Handle open(const QString& path, DWORD access, DWORD share, DWORD flags = 0)
{
    const std::wstring name = QDir::toNativeSeparators(path).toStdWString();
    const HANDLE handle = CreateFileW(name.c_str(), access, share, nullptr, OPEN_EXISTING, flags, nullptr);
    return Handle(handle == INVALID_HANDLE_VALUE ? nullptr : handle);
}

bool isSameFile(HANDLE one, HANDLE other)
{
    FILE_ID_INFO a {};
    FILE_ID_INFO b {};
    return GetFileInformationByHandleEx(one, FileIdInfo, &a, sizeof a) && GetFileInformationByHandleEx(other, FileIdInfo, &b, sizeof b)
        && a.VolumeSerialNumber == b.VolumeSerialNumber && std::memcmp(&a.FileId, &b.FileId, sizeof a.FileId) == 0;
}

/** The program that this process runs, as Windows has opened it. */
bool runsFrom(HANDLE process, HANDLE file)
{
    std::wstring name(32768, L'\0');
    DWORD length = static_cast<DWORD>(name.size());
    if (!QueryFullProcessImageNameW(process, 0, name.data(), &length)) { return false; }
    const Handle image = open(QString::fromWCharArray(name.data(), length), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    return image && isSameFile(image.get(), file);
}

QString reasonFor(DWORD code)
{
    switch (code) // See TakeResult in src/starter/main.cpp.
    {
    case 2:                                                 // The installer's own, when it cannot write.
    case 11: return u"Some of its files are missing. The disk may be full, or a virus scanner has taken them away."_s;
    case 12: return u"Windows or a virus scanner does not let it run on this PC."_s;
    case 13: return u"This version is not installed by itself, because it did not work here before."_s;
    case 14: return u"The folder of the program cannot be written."_s;
    default: return u"The installer did not end as it should."_s;
    }
}

class InstallerWay : public UpdateWay
{
public:
    InstallerWay(update::Copy copy, const QString& dataFolder)
        : m_copy(std::move(copy)), m_base(dataFolder + u"/update"_s) {}
    ~InstallerWay() override { InstallerWay::close(); }

    update::Package package() const override { return update::Package::WindowsInstaller; }
    qint64 maxBytes() const override { return 200LL * 1024 * 1024; }
    bool refuses(const QString& version) const override { return update::readState(m_copy.root).refuses(version.toStdString()); }
    QIODevice* file() override { return &m_file; }
    QString folder() const override { return QString::fromStdWString(m_copy.root.wstring()); }

    QString prepared() const override
    {
        const update::State state = update::readState(m_copy.root);
        const bool isPrepared = state.tries == 0 && update::compareNumbers(state.current, version()) > 0;
        return isPrepared ? QString::fromStdString(update::versionOf(state.current)) : QString();
    }

    QString open(const QString&, const QByteArray&) override
    {
        close();
        clearOld();
        // A new folder with nothing else in it: an installer also loads libraries that lie beside it.
        m_place = m_base + u'/' + QUuid::createUuid().toString(QUuid::Id128);
        m_file.setFileName(m_place + u'/' + update::fileName(package(), QString::fromLatin1(version())));
        if (!QDir().mkpath(m_base) || !QDir().mkdir(m_place) || !m_file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        {
            return u"The folder %1 cannot be written."_s.arg(QDir::toNativeSeparators(m_base));
        }
        return {};
    }

    QString prepare(const QString& version, const QByteArray& sha256, const std::atomic_bool& stop, bool& isWrong) override
    {
        const QString unreadable = u"The installer could not be read."_s;
        if (!m_file.flush()) { return u"The installer could not be written. The disk may be full."_s; }
        m_file.close();
        markAsFromTheInternet();
        // From here on until the installer has ended, nobody can write to the file, rename it or put another one in its place. Only
        // now its hash means something. The folder as well: with another one under its name, the path would lead to another file.
        const Handle folder = hub::open(m_place, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_FLAG_BACKUP_SEMANTICS);
        const Handle held = hub::open(m_file.fileName(), GENERIC_READ, FILE_SHARE_READ);
        if (!folder || !held) { return unreadable; }
        QFile reader(m_file.fileName());
        const Handle opened = reader.open(QIODevice::ReadOnly) ? hub::open(reader.fileName(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ) : nullptr;
        if (!opened || !isSameFile(opened.get(), held.get())) { return unreadable; }
        const QByteArray hash = hashOf(reader, stop);
        if (stop || hash.isEmpty()) { return unreadable; }
        if (hash != sha256) { isWrong = true; return u"It is not the file that was built for this version."_s; }

        DWORD code = 0;
        const QString problem = run(held.get(), stop, code);
        if (!problem.isEmpty()) { return problem; }
        if (code != 0) { return reasonFor(code); }
        return prepared() == version ? QString() : reasonFor(0xffffffff);
    }

    void close() override
    {
        m_file.close();
        if (m_place.isEmpty()) { return; }
        QFile::remove(m_file.fileName());                   // Not while an installer runs that goes on without us. Then the next one does it.
        QDir().rmdir(m_place);
        QDir().rmdir(m_base);
        m_place.clear();
    }

    void drop() override
    {
        close();
        const QString dropped = prepared();
        if (dropped.isEmpty()) { return; }
        update::changeState(m_copy.root, [&](update::State& state)
        {
            if (state.tries != 0 || state.before.empty() || update::versionOf(state.current) != dropped.toStdString()) { return false; }
            state.current = state.before;
            state.before.clear();
            state.tries = update::State::RanWell;
            return true;
        });
    }

    void tidy() override
    {
        const update::State state = update::readState(m_copy.root);
        if (state.current.empty() || state.isOnTrial()) { return; }
        std::vector<update::Path> old;
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(m_copy.root, error))
        {
            const std::u8string wide = entry.path().filename().u8string();
            const std::string name(wide.begin(), wide.end());
            if (!update::isFolderName(name) || name == state.current || name == state.before || entry.path() == m_copy.folder) { continue; }
            const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(entry.path(), error);
            if (!error && age > TidyAge) { old.push_back(entry.path()); }
        }
        for (const update::Path& folder : old) { update::removeVersion(folder, "comms-hub.dll"); }
    }

private:
    /** So a virus scanner knows what it is. */
    void markAsFromTheInternet() const
    {
        QFile mark(m_file.fileName() + u":Zone.Identifier"_s);
        if (mark.open(QIODevice::WriteOnly)) { mark.write("[ZoneTransfer]\r\nZoneId=3\r\n"); }
    }

    /** What an installer has held that went on when the program had ended. Only the one name, and only empty folders. */
    void clearOld() const
    {
        const QString name = update::fileName(package(), QString::fromLatin1(version()));
        for (const QString& folder : QDir(m_base).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks))
        {
            QFile::remove(m_base + u'/' + folder + u'/' + name);
            QDir().rmdir(m_base + u'/' + folder);
        }
    }

    QString run(HANDLE held, const std::atomic_bool& stop, DWORD& code) const
    {
        const std::wstring path = QDir::toNativeSeparators(m_file.fileName()).toStdWString();
        std::wstring line = L"\"" + path + L"\" /S";        // Nothing in here comes from the network.
        STARTUPINFOW start {};
        start.cb = sizeof start;
        PROCESS_INFORMATION made {};
        if (!CreateProcessW(path.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr,
                            QDir::toNativeSeparators(m_place).toStdWString().c_str(), &start, &made))
        {
            return reasonFor(12);
        }
        const Handle process(made.hProcess);
        const Handle thread(made.hThread);
        if (!runsFrom(process.get(), held))
        {
            TerminateProcess(process.get(), 1);
            return u"Another program was started in the place of the installer."_s;
        }
        ResumeThread(thread.get());
        for (int waited = 0; WaitForSingleObject(process.get(), StopCheckMs) == WAIT_TIMEOUT; waited += static_cast<int>(StopCheckMs))
        {
            if (stop) { return u"Comms Hub was quit."_s; }  // The installer goes on alone.
            if (waited > InstallMs)
            {
                TerminateProcess(process.get(), 1);
                return reasonFor(0xffffffff);
            }
        }
        return GetExitCodeProcess(process.get(), &code) ? QString() : reasonFor(0xffffffff);
    }

    update::Copy m_copy;
    QString m_base;
    QString m_place;                                        ///< The folder of this attempt.
    QFile m_file;
};

} // namespace

std::unique_ptr<UpdateWay> makeUpdateWay(const QString& dataFolder)
{
    const update::Copy& copy = update::ownCopy();
    return copy.kind == update::Copy::Kind::Installer ? std::make_unique<InstallerWay>(copy, dataFolder) : nullptr;
}

} // namespace hub
