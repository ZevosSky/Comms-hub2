/**
 * @file KeyFile.cpp
 * @brief See KeyFile.h.
 */
#include "vault/KeyFile.h"

#include "vault/KeyText.h"
#include "vault/PrivateFile.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr QLatin1StringView Ending { ".key" };

/** Systems clear away what is older than a month in the folder where a key on trial lies, and Comms Hub may run or rest for longer. */
void keepFromClearing(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)) { return; }
    const QDateTime late = QDateTime::currentDateTime().addYears(1);
    file.setFileTime(late, QFile::FileModificationTime);
    file.setFileTime(late, QFile::FileAccessTime);
}

} // namespace

QStringList KeyFile::filesOf(const QString& vault, const QJsonObject& unlock) const
{
    QStringList files;
    // First where it was put: the variables that name the usual place are not the same in every session.
    const QString noted = unlock.value("file"_L1).toString();
    if (QFileInfo(noted).isAbsolute() && noted.endsWith(vault + Ending)) { files.append(noted); }
    for (const QString& place : m_places) { files.append(place + vault + Ending); }
    files.removeDuplicates();
    return files;
}

bool KeyFile::keep(const QString& vault, SecretKey& key, QJsonObject& unlock)
{
    const SecretBytes text = textOf(key);
    for (const QString& place : std::as_const(m_places))
    {
        const QString file = place + vault + Ending;
        if (!makePrivateFolder(QFileInfo(file).path()) || !writePrivateFile(file, text)) { continue; }
        keepFromClearing(file);
        unlock = { { "by"_L1, "file"_L1 }, { "file"_L1, file } };
        return true;
    }
    return false;
}

KeyAnswer KeyFile::fetch(const QString& vault, const QJsonObject& unlock, const KeyCheck& fits, SecretKey& key)
{
    KeyAnswer answer = KeyAnswer::NotThere;
    for (const QString& path : filesOf(vault, unlock))
    {
        SecretBytes text;
        if (readPrivateFile(path, 2 * SecretKey::Bytes, text) != FileReading::Ok) { continue; }
        const auto found = keyFrom(text);
        if (!found || !fits(*found))
        {
            answer = KeyAnswer::Wrong;
            continue;
        }
        key = *found;
        // Whoever has copied the file back from somewhere may have given it other rights.
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
        keepFromClearing(path);
        return KeyAnswer::Here;
    }
    return answer;
}

bool KeyFile::forget(const QString& vault, const QJsonObject& unlock)
{
    const QStringList files = filesOf(vault, unlock);
    // Every one of them, also when one stays.
    return std::ranges::count_if(files, [](const QString& path) { return deletePrivateFile(path); }) == files.size();
}

} // namespace hub
