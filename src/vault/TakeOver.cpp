/**
 * @file TakeOver.cpp
 * @brief See TakeOver.h.
 */
#include "vault/TakeOver.h"

#include <QFile>
#include <QUuid>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace fs = std::filesystem;

namespace hub
{

namespace
{

const fs::path Cookies { "data/Cookies" };
constexpr const char* Coming = ".coming";
constexpr const char* Aside = ".aside";

constexpr const char* Trash = FolderCopy::Trash;

fs::path pathOf(const QString& path) { return FolderCopy::pathOf(path); }
bool isThere(const fs::path& path) { return FolderCopy::isThere(path); }

fs::path with(const fs::path& folder, const char* ending) { return fs::path(folder.native() + ending); }

/** False as well when the file could no longer be read. The helper shows it as empty then. */
bool hasCookies(const fs::path& profile)
{
    std::error_code error;
    const auto bytes = fs::file_size(profile / Cookies, error);
    return !error && bytes > 0;
}

/** From the day the folder was made to the last change in it. 0: this disk does not note the first. */
std::chrono::seconds usedFor(const fs::path& profile)
{
    struct statx made {};
    struct stat data {};
    struct stat cookies {};
    if (::statx(AT_FDCWD, profile.c_str(), 0, STATX_BTIME, &made) != 0 || !(made.stx_mask & STATX_BTIME)) { return {}; }
    if (::stat((profile / Cookies.parent_path()).c_str(), &data) != 0 || ::stat((profile / Cookies).c_str(), &cookies) != 0) { return {}; }
    return std::chrono::seconds(std::max(data.st_mtim.tv_sec, cookies.st_mtim.tv_sec) - made.stx_btime.tv_sec);
}

} // namespace

bool TakeOver::counts(const Path& plain, const Path& encrypted)
{
    return !hasCookies(encrypted) || (hasCookies(plain) && usedFor(plain) > std::chrono::days(OlderDays));
}

TakeOver::TakeOver(Folders folders, std::function<bool()> goOn)
    : m_plain(pathOf(folders.plain)), m_shown(pathOf(folders.shown)), m_stored(pathOf(folders.stored)), m_goOn(std::move(goOn)), m_copy(m_goOn)
{
}

QStringList TakeOver::waiting() const { return profilesIn(m_plain); }

QStringList TakeOver::profilesIn(const Path& root, int* error)
{
    QStringList names;
    std::error_code end;
    for (fs::directory_iterator entry(root, end), none; !end && entry != none; entry.increment(end))
    {
        const std::string name = entry->path().filename().native();
        int unknown = 0;
        const fs::file_type kind = FolderCopy::kindOf(*entry, unknown);
        const bool isFolder = kind == fs::file_type::directory || unknown != 0;
        if (!FolderCopy::isProfileName(name) || !isFolder || FolderCopy::isMarked(entry->path())) { continue; }
        const FolderCopy::Size size = FolderCopy::sizeOf(entry->path(), true);
        if (size.files > 0 || size.error != 0) { names.append(QFile::decodeName(name.c_str())); }
    }
    if (error) { *error = end == std::errc::no_such_file_or_directory ? 0 : end.value(); }
    return names;
}

bool TakeOver::wouldCount(const QString& name) const { return counts(m_plain / pathOf(name), m_shown / pathOf(name)); }

TakeOver::Result TakeOver::take(const QString& name)
{
    const fs::path from = m_plain / pathOf(name);
    const fs::path to = m_shown / pathOf(name);
    const fs::path coming = with(to, Coming);
    // What the pages wrote last is not on the disk yet. After a power cut while this copies, the logs of their databases would end in half a
    // record, and the browser throws such a database away at the start after the next. If this fails, nothing is worse than without it.
    static_cast<void>(m_copy.syncDisk(m_plain));
    m_copy.begin();
    std::error_code ignored;
    fs::remove_all(coming, ignored);
    if (!isReached(Step::Emptied)) { return { Outcome::Stopped, 0, {} }; }

    const bool isKept = !counts(from, to);
    const qint64 needed = FolderCopy::sizeOf(from).needed();
    if (!FolderCopy::hasRoom(m_shown, needed)) { return { isKept ? Outcome::Kept : Outcome::NoRoom, needed, {} }; }

    fs::path aside;                                         // Once something has been put there.
    bool isRenamed = false;
    const auto giveUp = [&]() -> Result
    {
        // All as it was: next time a copy must not look as if somebody had used it.
        if (isRenamed) { fs::rename(to, coming, ignored); }
        if (!aside.empty()) { fs::rename(aside, isKept ? coming : to, ignored); }
        if (!m_goOn()) { return { Outcome::Stopped, 0, {} }; }
        fs::remove_all(coming, ignored);
        if (isKept) { return { Outcome::Kept, 0, m_copy.why() }; }
        if (m_copy.isFull()) { return { Outcome::NoRoom, needed, {} }; }
        return { Outcome::Failed, 0, m_copy.why() };
    };
    if (!m_copy.copy(from, coming)) { return giveUp(); }
    if (!isReached(Step::Copied)) { return { Outcome::Stopped, 0, {} }; }
    if (!m_copy.compare(from, coming)) { return giveUp(); }
    // The files are closed, so all of it has gone through the helper. Now it goes to the disk, all at once. EVERYTHING OF THE OLD PROFILE DEPENDS ON
    // THIS: it is deleted below, and without this line a power cut can leave empty files under the new names. No usual test notices that, and
    // an ordinary ext4 hides it as well. tests/powercut does not, with the mount option ",noauto_da_alloc".
    if (!m_copy.syncDisk(m_stored)) { return giveUp(); }
    if (!m_goOn()) { return giveUp(); }                     // That can have taken a while.
    if (!isReached(Step::Compared)) { return { Outcome::Stopped, 0, {} }; }

    if (isKept || isThere(to))
    {
        // Its time is that of the day it is put aside.
        const fs::path place = with(to, Aside) += "-" + QUuid::createUuid().toString(QUuid::Id128).first(8).toStdString();
        const fs::path& old = isKept ? coming : to;
        ::utimensat(AT_FDCWD, old.c_str(), nullptr, 0);
        if (!m_copy.rename(old, place)) { return giveUp(); }
        aside = place;
    }
    if (!isReached(Step::PutAside)) { return { Outcome::Stopped, 0, {} }; }
    if (!isKept)
    {
        if (!m_copy.rename(coming, to)) { return giveUp(); }
        isRenamed = true;
    }
    if (!m_copy.syncFolder(m_shown)) { return giveUp(); }
    if (!isReached(Step::Renamed)) { return { Outcome::Stopped, 0, {} }; }

    // From here on the encrypted one counts, and that has to be on the disk before anybody uses it. After a power cut the next start would
    // otherwise find the old one again, and take it for the newer.
    if (!m_copy.throwAway(m_plain, from)) { return giveUp(); }
    if (!isReached(Step::Moved)) { return { Outcome::Stopped, 0, {} }; }
    fs::remove_all(m_plain / Trash, ignored);
    isReached(Step::Deleted);
    return {};
}

/** The copies of this profile that nobody uses. */
std::vector<fs::path> TakeOver::beside(const QString& name) const
{
    const std::string start = pathOf(name).native() + '.';
    std::vector<fs::path> found;
    std::error_code error;
    for (fs::directory_iterator entry(m_shown, error), end; !error && entry != end; entry.increment(error))
    {
        if (entry->path().filename().native().starts_with(start)) { found.push_back(entry->path()); }
    }
    return found;
}

bool TakeOver::hasMore(const QString& name, bool isPlain) const
{
    return isThere((isPlain ? m_shown : m_plain) / pathOf(name)) || !beside(name).empty();
}

void TakeOver::markForDeletion(const QString& name) const
{
    for (const fs::path& root : { m_plain, m_shown })
    {
        if (!isThere(root / pathOf(name))) { continue; }
        const int mark = ::open((root / pathOf(name) / FolderCopy::DeleteMark).c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, S_IRUSR | S_IWUSR);
        if (mark >= 0) { ::close(mark); }
    }
}

void TakeOver::forget(const QString& name, bool isPlain)
{
    std::error_code ignored;
    for (const fs::path& folder : beside(name)) { fs::remove_all(folder, ignored); }
    const fs::path& root = isPlain ? m_shown : m_plain;
    if (!isThere(root / pathOf(name))) { return; }
    m_copy.throwAway(root, root / pathOf(name));
    fs::remove_all(root / Trash, ignored);
}

void TakeOver::clearAway()
{
    std::error_code error;
    std::vector<fs::path> doomed;
    for (fs::directory_iterator entry(m_plain, error), end; !error && entry != end; entry.increment(error))
    {
        if (FolderCopy::isProfileName(entry->path().filename().native()) && FolderCopy::isMarked(entry->path())) { doomed.push_back(entry->path()); }
    }
    for (const fs::path& folder : doomed) { m_copy.throwAway(m_plain, folder); }

    const auto oldest = fs::file_time_type::clock::now() - std::chrono::days(AsideDays);
    std::vector<fs::path> old { m_plain / Trash };
    for (fs::directory_iterator entry(m_shown, error), end; !error && entry != end; entry.increment(error))
    {
        const std::string name = entry->path().filename().native();
        std::error_code ignored;
        const auto dot = name.find('.', 1);
        if (dot == std::string::npos) { continue; }
        const bool isAside = std::string_view(name).substr(dot).starts_with(Aside);
        if (name.ends_with(Coming) || (isAside && entry->last_write_time(ignored) < oldest && !ignored)) { old.push_back(entry->path()); }
    }
    for (const fs::path& folder : old)
    {
        if (!m_goOn()) { return; }
        fs::remove_all(folder, error);
    }
}

} // namespace hub
