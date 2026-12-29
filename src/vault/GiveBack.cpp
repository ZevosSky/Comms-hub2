/**
 * @file GiveBack.cpp
 * @brief See GiveBack.h.
 */
#include "vault/GiveBack.h"

#include "vault/PrivateFile.h"
#include "vault/TakeOver.h"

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

GiveBack::GiveBack(const QString& plain, const QString& shown, std::function<bool()> goOn)
    : m_plain(FolderCopy::pathOf(plain)), m_shown(FolderCopy::pathOf(shown)), m_beside(m_plain / Beside), m_goOn(std::move(goOn)), m_copy(m_goOn)
{
}

/** Those that are to be copied: not where one lies in the clear already and counts. */
QStringList GiveBack::profiles() const
{
    QStringList names = TakeOver::profilesIn(m_shown);
    const QStringList there = TakeOver::profilesIn(m_plain);
    names.removeIf([&](const QString& name)
    {
        const Path one = FolderCopy::pathOf(name);
        return there.contains(name) && TakeOver::counts(m_plain / one, m_shown / one);
    });
    return names;
}

qint64 GiveBack::neededFor(const Path& root, const QStringList& names)
{
    FolderCopy::Size all;
    for (const QString& name : names) { all += FolderCopy::sizeOf(root / FolderCopy::pathOf(name)); }
    return all.needed();
}

qint64 GiveBack::missing() const
{
    const qint64 needed = neededFor(m_shown, profiles());
    return FolderCopy::hasRoom(FolderCopy::isThere(m_plain) ? m_plain : m_plain.parent_path(), needed) ? 0 : needed;
}

GiveBack::Result GiveBack::copyAll()
{
    using Outcome = Result::Outcome;
    m_copy.begin();
    undo();                                                 // From a time before, when somebody has ended it.
    if (!isReached(Step::Emptied)) { return { .outcome = Outcome::Stopped }; }

    const QStringList names = profiles();
    const qint64 needed = neededFor(m_shown, names);
    const auto failed = [&](const QString& name) -> Result
    {
        if (!m_goOn()) { return { .outcome = Outcome::Stopped }; }
        if (m_copy.isFull()) { return { .outcome = Outcome::NoRoom, .needed = needed }; }
        return { .outcome = Outcome::Failed, .profile = name, .why = m_copy.why() };
    };
    // One that is still there could not be deleted, and what is in it would count later.
    if (!makePrivateFolder(QFile::decodeName(m_plain.c_str())) || ::mkdir(m_beside.c_str(), S_IRWXU) != 0) { m_copy.fail(m_plain, errno); return failed({}); }
    if (!FolderCopy::hasRoom(m_plain, needed)) { return { .outcome = Outcome::NoRoom, .needed = needed }; }

    for (const QString& name : names)
    {
        const Path one = FolderCopy::pathOf(name);
        if (!m_copy.copy(m_shown / one, m_beside / one)) { return failed(name); }
        if (!isReached(Step::Copied)) { return { .outcome = Outcome::Stopped }; }
    }
    if (!m_copy.syncDisk(m_plain)) { return failed({}); }
    if (!isReached(Step::OnDisk)) { return { .outcome = Outcome::Stopped }; }
    for (const QString& name : names)
    {
        const Path one = FolderCopy::pathOf(name);
        if (!m_copy.compare(m_shown / one, m_beside / one)) { return failed(name); }
        if (!isReached(Step::Compared)) { return { .outcome = Outcome::Stopped }; }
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
