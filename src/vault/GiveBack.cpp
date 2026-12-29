/**
 * @file GiveBack.cpp
 * @brief See GiveBack.h.
 */
#include "vault/GiveBack.h"

#include "vault/PrivateFile.h"

#include <QFile>

#include <cerrno>
#include <system_error>
#include <vector>

#include <sys/stat.h>

namespace fs = std::filesystem;

namespace hub
{

namespace
{

constexpr const char* Beside = ".back";

} // namespace

GiveBack::GiveBack(const TakeOver::Folders& folders, std::function<bool()> goOn)
    : m_plain(FolderCopy::pathOf(folders.plain)), m_shown(FolderCopy::pathOf(folders.shown)), m_stored(FolderCopy::pathOf(folders.stored)),
      m_beside(m_plain / Beside), m_goOn(std::move(goOn)), m_copy(m_goOn)
{
}

QStringList GiveBack::wanted(const QStringList& all) const
{
    QStringList names = all;
    const QStringList there = TakeOver::profilesIn(m_plain);
    names.removeIf([&](const QString& name)                 // One lies in the clear already, and counts.
    {
        const Path one = FolderCopy::pathOf(name);
        return there.contains(name) && TakeOver::counts(m_plain / one, m_shown / one);
    });
    return names;
}

bool GiveBack::isShown(const QString& name)
{
    const Path one = m_shown / FolderCopy::pathOf(name);
    std::error_code error;
    if (fs::is_directory(fs::status(one, error))) { return true; }
    return m_copy.fail(one, error ? error.value() : ENOTDIR);
}

qint64 GiveBack::missing() const
{
    FolderCopy::Size size;
    for (const QString& name : wanted(TakeOver::profilesIn(m_stored))) { size += FolderCopy::sizeOf(m_shown / FolderCopy::pathOf(name)); }
    const qint64 needed = size.needed();
    return FolderCopy::hasRoom(FolderCopy::isThere(m_plain) ? m_plain : m_plain.parent_path(), needed) ? 0 : needed;
}

GiveBack::Result GiveBack::copyAll()
{
    using Outcome = Result::Outcome;
    static_cast<void>(m_copy.syncDisk(m_stored));           // As in TakeOver::take(): what the pages wrote last.
    m_copy.begin();
    undo();                                                 // From a time before, when somebody has ended it.
    if (!isReached(Step::Emptied)) { return { .outcome = Outcome::Stopped }; }

    qint64 needed = 0;
    const auto failed = [&](const QString& name) -> Result
    {
        if (!m_goOn()) { return { .outcome = Outcome::Stopped }; }
        if (m_copy.isFull()) { return { .outcome = Outcome::NoRoom, .needed = needed }; }
        return { .outcome = Outcome::Failed, .profile = name, .why = m_copy.why() };
    };
    int error = 0;
    const QStringList all = TakeOver::profilesIn(m_stored, &error);
    if (error != 0) { m_copy.fail(m_stored, error); return failed({}); }
    const QStringList names = wanted(all);
    FolderCopy::Size size;
    for (const QString& name : all)
    {
        if (!isShown(name)) { return failed(name); }
        const Path one = m_shown / FolderCopy::pathOf(name);
        const FolderCopy::Size more = FolderCopy::sizeOf(one);
        if (more.error != 0) { m_copy.fail(one, more.error); return failed(name); }
        if (names.contains(name)) { size += more; }
    }
    needed = size.needed();
    // One that is still there could not be deleted, and what is in it would count later.
    if (!makePrivateFolder(QFile::decodeName(m_plain.c_str())) || ::mkdir(m_beside.c_str(), S_IRWXU) != 0) { m_copy.fail(m_plain, errno); return failed({}); }
    if (!FolderCopy::hasRoom(m_plain, needed)) { return { .outcome = Outcome::NoRoom, .needed = needed }; }

    for (const QString& name : names)
    {
        const Path one = FolderCopy::pathOf(name);
        if (!m_copy.copy(m_shown / one, m_beside / one)) { return failed(name); }
        if (!isReached(Step::Copied)) { return { .outcome = Outcome::Stopped }; }
    }
    if (!m_copy.syncDisk(m_plain)) { return failed({}); }   // All that is encrypted is deleted after this: see TakeOver::take().
    if (!isReached(Step::OnDisk)) { return { .outcome = Outcome::Stopped }; }
    for (const QString& name : names)
    {
        const Path one = FolderCopy::pathOf(name);
        if (!m_copy.compare(m_shown / one, m_beside / one)) { return failed(name); }
        if (!isReached(Step::Compared)) { return { .outcome = Outcome::Stopped }; }
    }
    // Had the helper gone at any time, it would still be so. And there are as many files as on the disk itself, whatever it has said.
    for (const QString& name : all) { if (!isShown(name)) { return failed(name); } }
    for (const QString& name : names)
    {
        const Path one = FolderCopy::pathOf(name);
        const FolderCopy::Size before = FolderCopy::sizeOf(m_stored / one);
        const FolderCopy::Size after = FolderCopy::sizeOf(m_beside / one);
        if (before.error == 0 && after.error == 0 && before.files == after.files) { continue; }
        m_copy.fail(m_stored / one, before.error != 0 ? before.error : after.error != 0 ? after.error : EIO);
        return failed(name);
    }
    if (!m_goOn()) { return { .outcome = Outcome::Stopped }; }
    return {};
}

bool GiveBack::isToFinish() const { return FolderCopy::isThere(m_beside); }

bool GiveBack::finish()
{
    if (!isToFinish()) { return true; }
    std::error_code error;
    std::vector<Path> copies;
    fs::directory_iterator entry(m_beside, error);
    for (const fs::directory_iterator end; !error && entry != end; entry.increment(error)) { copies.push_back(entry->path()); }
    if (error) { return false; }
    for (const Path& copy : copies)
    {
        const Path place = m_plain / copy.filename();
        if (FolderCopy::isThere(place))
        {
            // Since the copy was made, an older Comms Hub can have made this one.
            const bool isOther = FolderCopy::sizeOf(place, true).files > 0 && TakeOver::counts(place, copy);
            if (!m_copy.throwAway(m_plain, isOther ? copy : place)) { return false; }
            if (!isReached(Step::OldGone)) { return false; }
            if (isOther) { continue; }
        }
        if (!m_copy.rename(copy, place)) { return false; }
        if (!isReached(Step::Named)) { return false; }
    }
    // What is encrypted is deleted after this, so the names have to last.
    if (!m_copy.syncFolder(m_beside) || !m_copy.syncFolder(m_plain) || !fs::remove(m_beside, error)) { return false; }
    fs::remove_all(m_plain / FolderCopy::Trash, error);
    return isReached(Step::Cleared);
}

void GiveBack::undo()
{
    std::error_code ignored;
    fs::remove_all(m_beside, ignored);
}

} // namespace hub
