/**
 * @file UpdateInstallLinux.cpp
 * @brief See UpdateInstallLinux.h.
 */
#include "app/UpdateInstallLinux.h"

#include "core/Version.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QtEndian>

#include <chrono>
#include <csignal>
#include <functional>
#include <future>
#include <thread>

#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int TrialStartMs = 60000;
constexpr int UnpackMs = 15 * 60 * 1000;
constexpr int PackageManagerMs = 60 * 60 * 1000;            // With the time that the user takes for his password.
constexpr int StopCheckMs = 100;

/** A file without a name in `folder`. Our own memory is closed to other programs, and so are the files that it holds. */
bool openNameless(QFile& file, const QString& folder)
{
    file.close();
    int descriptor = ::open(QFile::encodeName(folder).constData(), O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
    if (descriptor < 0)
    {
        QByteArray name = QFile::encodeName(folder + u"/.comms-hub-XXXXXX"_s);
        descriptor = ::mkostemp(name.data(), O_CLOEXEC);
        if (descriptor >= 0) { ::unlink(name.constData()); }
    }
    return descriptor >= 0 && file.open(descriptor, QIODevice::ReadWrite, QFileDevice::AutoCloseHandle);
}

/** The bytes of all files below a folder, where another program may just be writing. */
qint64 sizeOf(const QString& folder)
{
    qint64 bytes = 0;
    for (QDirIterator files(folder, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories); files.hasNext();)
    {
        bytes += files.nextFileInfo().size();
    }
    return bytes;
}

/**
 * Runs a program that reads the open file `input` from where it stands. -1: nothing. `isTooMuch` is for one that writes: it is asked all the
 * while, and ends it. Such a one also ends with us, however that happens: alone it would write into what the next start clears away.
 * Its exit code, or -1 without one.
 */
int run(const QString& program, const QStringList& arguments, int input, int limitMs, const std::atomic_bool& stop, QByteArray* output = nullptr,
        const std::function<bool()>& isTooMuch = {})
{
    QProcess process;
    process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    if (!output) { process.setStandardOutputFile(QProcess::nullDevice()); }
    process.setChildProcessModifier([input, endsWithUs = static_cast<bool>(isTooMuch)]()
    {
        if (input >= 0) { ::dup2(input, STDIN_FILENO); }
        if (endsWithUs) { ::prctl(PR_SET_PDEATHSIG, SIGKILL); } // It counts from this thread, which waits below.
    });
    process.start(program, arguments);
    if (!process.waitForStarted()) { return -1; }
    for (int waited = 0; !process.waitForFinished(StopCheckMs) && process.state() != QProcess::NotRunning; waited += StopCheckMs)
    {
        if (stop || waited > limitMs || (isTooMuch && isTooMuch()))
        {
            process.kill();
            process.waitForFinished();
            return -1;
        }
    }
    if (output) { *output = process.readAllStandardOutput(); }
    return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1; // Not error(): that remembers each wait that was too short.
}

QString text(const update::Path& path)
{
    return QString::fromStdString(path.string());
}

const update::Path& programName()
{
    static const update::Path name("bin/comms-hub");
    return name;
}

} // namespace

// ------------------------------------------------------------------------------------------------------- the archive

ArchiveWay::ArchiveWay(update::Copy copy, qint64 maxUnpacked)
    : m_copy(std::move(copy)), m_maxUnpacked(maxUnpacked)
{
}

bool ArchiveWay::isPossible(const update::Copy& copy)
{
    const update::Path above = copy.root.parent_path();
    // The one above as well: anybody may write in /tmp, and then the folder beside ours could be anybody's.
    if (copy.kind != update::Copy::Kind::Archive || !update::isPrivateFolder(copy.root) || !update::isPrivateFolder(above)) { return false; }
    struct stat own {};
    struct stat other {};
    if (::stat(copy.root.c_str(), &own) != 0 || ::stat(above.c_str(), &other) != 0 || own.st_dev != other.st_dev) { return false; }
    return !update::hasForeignFiles(copy.root);
}

QString ArchiveWay::folder() const
{
    return text(m_copy.root.parent_path());
}

bool ArchiveWay::refuses(const QString& version) const
{
    return update::readState(m_copy.root).refuses(version.toStdString());
}

bool ArchiveWay::isOnTrial() const
{
    return update::readState(m_copy.root).isOnTrial();
}

QString ArchiveWay::prepared() const
{
    if (!update::isPrivateFolder(m_copy.hidden)) { return {}; }
    const update::State state = update::readState(m_copy.hidden);
    const bool isPrepared = state.tries == 0 && state.before == version() && update::isVersion(state.current)
        && update::compareNumbers(state.current, version()) > 0 && !update::readState(m_copy.root).refuses(state.current);
    return isPrepared ? QString::fromStdString(state.current) : QString();
}

/** The hidden folder is gone, or it has files that no update of ours has brought. Then it stays, and there is no update by itself. */
bool ArchiveWay::clear() const
{
    std::error_code error;
    if (!std::filesystem::exists(std::filesystem::symlink_status(m_copy.hidden, error))) { return true; }
    if (!update::isPrivateFolder(m_copy.hidden)) { return false; }
    std::filesystem::remove(m_copy.hidden / update::StateFile, error); // From here on it does not count.
    if (update::removeVersion(m_copy.hidden, programName())) { return true; }
    // The list is the first file of an archive. Ended in the middle of that one, there is nothing else yet.
    const update::Path list = m_copy.hidden / update::ListFile;
    const bool isAlone = !std::filesystem::is_symlink(list, error)
        && std::distance(std::filesystem::directory_iterator(m_copy.hidden, error), std::filesystem::directory_iterator()) == 1;
    if (isAlone && !update::readList(list)) { std::filesystem::remove(list, error); }
    return ::rmdir(m_copy.hidden.c_str()) == 0;
}

QString ArchiveWay::open(const QString&, const QByteArray&)
{
    if (!isPossible(m_copy)) { return u"The folder of the program is not one that it can replace."_s; }
    if (isOnTrial()) { return u"This version has only just come. Try again in a minute."_s; }
    // tar starts it, and looks for it in the same places. Asked before a hundred megabytes are fetched for nothing.
    if (QStandardPaths::findExecutable(u"xz"_s).isEmpty()) { return u"It cannot be unpacked without the program xz."_s; }
    if (!clear() || ::mkdir(m_copy.hidden.c_str(), 0700) != 0) { return u"The folder beside the program's cannot be written."_s; }
    // Not every disk can exchange two folders, and only the next start would find out.
    const update::Path other = m_copy.hidden.string() + ".try";
    ::rmdir(other.c_str());
    const bool canExchange = ::mkdir(other.c_str(), 0700) == 0 && update::exchange(m_copy.hidden, other);
    ::rmdir(other.c_str());
    if (!canExchange) { return u"This disk cannot replace a whole folder at once."_s; }
    return openNameless(m_file, folder()) ? QString() : u"The folder beside the program's cannot be written."_s;
}

QString ArchiveWay::prepare(const QString& version, const QByteArray& sha256, const std::atomic_bool& stop, bool& isWrong)
{
    const QString problem = unpack(version, sha256, stop, isWrong);
    if (problem.isEmpty() || stop) { return problem; }      // The program is ending, and tidy() comes later.
    m_file.close();
    clear();                                                // The disk may be full because of it.
    return problem;
}

QString ArchiveWay::unpack(const QString& version, const QByteArray& sha256, const std::atomic_bool& stop, bool& isWrong)
{
    const QString notUnpacked = u"It could not be unpacked."_s;
    if (!m_file.flush() || !m_file.seek(0)) { return notUnpacked; }
    const QByteArray hash = hashOf(m_file, stop);
    if (stop || hash.isEmpty()) { return notUnpacked; }
    if (hash != sha256) { isWrong = true; return u"It is not the file that was built for this version."_s; }

    ::lseek(m_file.handle(), 0, SEEK_SET);                  // Past QFile, which may have read ahead. tar goes on from here.
    const QString tar = QStandardPaths::findExecutable(u"tar"_s, { u"/usr/bin"_s, u"/bin"_s });
    const QStringList arguments { u"-xJ"_s, u"--strip-components=1"_s, u"--no-same-owner"_s, u"-C"_s, text(m_copy.hidden) };
    const auto isTooLarge = [this]() { return sizeOf(text(m_copy.hidden)) > m_maxUnpacked; };
    const bool isUnpacked = !tar.isEmpty() && run(tar, arguments, m_file.handle(), UnpackMs, stop, nullptr, isTooLarge) == 0;
    if (stop) { return notUnpacked; }
    if (isTooLarge()) { return u"It is far too large."_s; }
    if (!isUnpacked) { return u"It could not be unpacked. The disk may be full."_s; }
    m_file.close();

    // Does it find all its libraries on this PC? The words are those of answeredOnConsole().
    QByteArray answer;
    const QString program = text(m_copy.hidden / programName());
    const int code = run(program, { u"--version"_s }, -1, TrialStartMs, stop, &answer);
    if (stop) { return notUnpacked; }
    if (code != 0 || !answer.startsWith("Comms Hub " + version.toLatin1())) { return u"It does not start on this PC."_s; }
    if (update::hasForeignFiles(m_copy.hidden)) { return notUnpacked; }

    struct stat old {};                                     // Until now only for the user himself, which the old one may not be.
    if (::stat(m_copy.root.c_str(), &old) == 0) { ::chmod(m_copy.hidden.c_str(), old.st_mode & 0755); }
    // Everything on the disk first, and only then the mark that lets the next start take it.
    const int folder = ::open(m_copy.hidden.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    const bool isSafe = folder >= 0 && ::syncfs(folder) == 0;
    if (folder >= 0) { ::close(folder); }
    update::State state;
    state.current = version.toStdString();
    state.before = hub::version();
    state.tries = 0;
    if (!isSafe || !update::replaceText(m_copy.hidden / update::StateFile, update::formatState(state))) { return notUnpacked; }
    return {};
}

void ArchiveWay::drop()
{
    m_file.close();
    if (!prepared().isEmpty()) { clear(); }
}

void ArchiveWay::tidy()
{
    if (prepared().isEmpty() && !isOnTrial() && isPossible(m_copy)) { clear(); }
}

// ------------------------------------------------------------------------------------------------------ the packages

PackageWay::PackageWay(update::Package package, QString helper, QString pkexec)
    : m_package(package), m_helper(std::move(helper)), m_pkexec(std::move(pkexec))
{
}

bool PackageWay::isPossible(const QString& helper, const QString& pkexec)
{
    // On a system that starts from an image, only the image can be renewed.
    return QFileInfo(helper).isExecutable() && !pkexec.isEmpty() && !QFileInfo::exists(u"/run/ostree-booted"_s);
}

QString PackageWay::folder() const
{
    return QDir::tempPath();
}

QString PackageWay::open(const QString& version, const QByteArray& proof)
{
    close();
    const QString notWritable = u"The folder for temporary files cannot be written."_s;
    if (!openNameless(m_file, folder())) { return notWritable; }
    QByteArray header = version.toLatin1() + '\n';
    QByteArray length(4, Qt::Uninitialized);
    qToBigEndian(static_cast<quint32>(proof.size()), length.data());
    header += length + proof;
    m_start = header.size();
    return m_file.write(header) == m_start ? QString() : notWritable;
}

QString PackageWay::prepare(const QString& version, const QByteArray& sha256, const std::atomic_bool& stop, bool& isWrong)
{
    if (!m_file.flush() || !m_file.seek(m_start)) { return u"It could not be written."_s; }
    const QByteArray hash = hashOf(m_file, stop);
    if (stop || hash.isEmpty()) { return u"It could not be read."_s; }
    if (hash != sha256) { isWrong = true; return u"It is not the file that was built for this version."_s; }
    m_prepared = version;
    return {};
}

void PackageWay::close()
{
    m_file.close();
    m_prepared.clear();
}

QString PackageWay::finish(const std::atomic_bool& stop, bool& isCancelled)
{
    // The exit codes of the helper, and pkexec's own for "closed the window" and "not allowed".
    enum Code { Installed = 0, NotProven = 2, NotNewer = 3, ManagerRefused = 4, Dismissed = 126, NotAllowed = 127 };
    // A package manager is not stopped half way, and nobody but root could. So this has a thread that nobody waits for: when the user
    // quits, the system's window for the password stays, and what he has allowed is done.
    const int input = ::fcntl(m_file.handle(), F_DUPFD_CLOEXEC, 0);
    std::promise<int> promise;
    std::future<int> result = promise.get_future();
    std::thread([input, pkexec = m_pkexec, helper = m_helper, promise = std::move(promise)]() mutable
    {
        static const std::atomic_bool never = false;
        ::lseek(input, 0, SEEK_SET);
        const int code = run(pkexec, { helper }, input, PackageManagerMs, never);
        ::close(input);
        promise.set_value(code);
    }).detach();
    while (result.wait_for(std::chrono::milliseconds(StopCheckMs)) != std::future_status::ready)
    {
        if (stop) { return u"Comms Hub was quit."_s; }
    }
    const int code = result.get();
    isCancelled = code == Dismissed;
    switch (code)
    {
    case Installed: case Dismissed: return {};
    case NotProven: return u"It is not the file that was built for this version."_s;
    case NotNewer: return u"This version is installed already. Start Comms Hub again to use it."_s;
    case ManagerRefused: return u"The package manager did not install it."_s;
    case NotAllowed: return u"The system did not allow it."_s;
    default: return u"The installation did not end as it should."_s;
    }
}

std::unique_ptr<UpdateWay> makeUpdateWay(const QString&)
{
    const update::Copy& copy = update::ownCopy();
    if (copy.kind == update::Copy::Kind::Archive && ArchiveWay::isPossible(copy)) { return std::make_unique<ArchiveWay>(copy); }
    if (copy.kind == update::Copy::Kind::Deb || copy.kind == update::Copy::Kind::Rpm)
    {
        const QString helper = text(copy.root / "libexec/comms-hub-native/install-update");
        const QString pkexec = QStandardPaths::findExecutable(u"pkexec"_s, { u"/usr/bin"_s, u"/bin"_s });
        const update::Package package = copy.kind == update::Copy::Kind::Deb ? update::Package::Deb : update::Package::Rpm;
        if (PackageWay::isPossible(helper, pkexec)) { return std::make_unique<PackageWay>(package, helper, pkexec); }
    }
    return nullptr;
}

} // namespace hub
