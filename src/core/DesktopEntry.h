/**
 * @file DesktopEntry.h
 * @brief Reads how a Linux desktop starts a program: the "Exec" line of its desktop entry, taken apart as the specification says.
 *
 * No shell ever sees the line. What a shell would act on, such as ";" or "$(...)", is a plain letter of an argument here.
 */
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <optional>

namespace hub
{

struct DesktopEntry
{
    QStringList command;                ///< The program and its arguments, without the places for files and addresses.
    QString tryExec;                    ///< Empty, or a program without which the entry does not count.
    QString folder;                     ///< Where the program wants to run. Empty: it does not say.
    bool isHidden = false;              ///< Deleted by the user. An entry of the same name further down the search does not count either.
};

/** Nothing, when the file is not an entry of a program with a window that can be started like this. `file`: its path, for "%k". */
std::optional<DesktopEntry> readDesktopEntry(const QByteArray& text, const QString& file);

} // namespace hub
