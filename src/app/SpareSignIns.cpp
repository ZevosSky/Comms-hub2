/**
 * @file SpareSignIns.cpp
 * @brief See SpareSignIns.h.
 */
#include "app/SpareSignIns.h"

#include "update/Source.h"

#include <QDir>
#include <QFile>

#include <algorithm>
#include <cstdio>

using namespace Qt::StringLiterals;

namespace hub::spare
{

namespace
{

constexpr qint64 MaxBytes = 64 * 1024 * 1024;               // Chromium keeps some 3000 cookies in a profile.
constexpr auto Name = "Cookies"_L1;
constexpr auto Journal = "-journal"_L1;                     // SQLite's own. After a power cut it is needed to read the file at all.

/** The folders with cookies, as ProfileHost.cpp lays them out. */
QStringList foldersIn(const QString& profilesFolder)
{
    QStringList folders;
    for (const QString& profile : QDir(profilesFolder).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks))
    {
        folders.append(profilesFolder + u'/' + profile + u"/data/"_s);
    }
    return folders;
}

/**
 * The oldest format whose engines can read the file, or -1. Chromium writes it into a table of two columns, and SQLite puts the text
 * of the second one right behind that of the first. An old line may still lie in a page that is free again, hence the largest.
 */
int formatOf(const QString& name)
{
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly)) { return -1; }
    const QByteArray all = file.read(MaxBytes);
    constexpr QByteArrayView Key("last_compatible_version");
    int format = -1;
    for (qsizetype at = all.indexOf(Key); at >= 0; at = all.indexOf(Key, at + 1))
    {
        qsizetype end = at + Key.size();
        while (end < all.size() && end < at + Key.size() + 4 && all.at(end) >= '0' && all.at(end) <= '9') { ++end; }
        const QByteArray digits = all.mid(at + Key.size(), end - at - Key.size());
        if (!digits.isEmpty()) { format = std::max(format, digits.toInt()); }
    }
    return format;
}

} // namespace

void keep(const QString& profilesFolder, const QString& before)
{
    if (!update::isVersion(before)) { return; }
    for (const QString& folder : foldersIn(profilesFolder))
    {
        const QString copy = folder + Name + u'.' + before;
        if (!QFile::exists(folder + Name) || QFile::exists(copy)) { continue; } // From the first try: the second one may find a changed file.
        const QString journal = folder + Name + Journal;
        const bool hasJournal = QFile(journal).size() > 0;
        QFile::remove(copy + Journal);
        const bool isKept = (!hasJournal || QFile::copy(journal, copy + Journal)) && QFile::copy(folder + Name, copy);
        if (!isKept) { std::fprintf(stderr, "Comms Hub: %s could not be copied.\n", qUtf8Printable(QDir::toNativeSeparators(folder + Name))); }
    }
}

void settle(const QString& profilesFolder, const QString& own)
{
    const QString prefix = Name + u'.';
    for (const QString& folder : foldersIn(profilesFolder))
    {
        for (const QString& name : QDir(folder).entryList({ prefix + u'*' }, QDir::Files | QDir::Hidden | QDir::NoSymLinks))
        {
            const QString version = name.sliced(prefix.size());
            if (!update::isVersion(version)) { continue; }
            const QString copy = folder + name;
            const int kept = formatOf(copy);
            const int now = formatOf(folder + Name);
            if (version == own && kept >= 0 && (now < 0 || now > kept))
            {
                QFile::remove(folder + Name + Journal);
                QFile::remove(folder + Name);
                QFile::rename(copy + Journal, folder + Name + Journal);
                QFile::rename(copy, folder + Name);
            }
            QFile::remove(copy);
            QFile::remove(copy + Journal);
        }
    }
}

} // namespace hub::spare
