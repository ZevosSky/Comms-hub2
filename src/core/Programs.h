/**
 * @file Programs.h
 * @brief Programs of others that get a button in the rail, for those whose page on the web is of no use. The button starts the
 *        program or brings it to the front, and that is all: it has no page, no profile, no memory and no count.
 *
 * What can be started stands in the table here. The settings know a row's key and a place in the rail, nothing else, so no file,
 * page or message can name a program. Where it is on this computer only the system says, see platform/OtherProgram.h.
 */
#pragma once

#include "core/Types.h"

#include <QStringList>

#include <span>

namespace hub::programs
{

/** How Windows lists it among the installed programs, and what is started in the folder that the entry names. */
struct WindowsEntry
{
    QLatin1StringView entry {};
    QLatin1StringView file {};
};

struct Program
{
    QLatin1StringView key {};                       ///< In the settings. Also the name of the picture: icons/<key>.svg.
    QString name {};
    std::span<const QStringView> words {};          ///< The search finds these too, folded.
    std::span<const WindowsEntry> windows {};       ///< The first one that is there counts, as with the next.
    std::span<const QLatin1StringView> desktop {};  ///< Linux: the names of its desktop entries.
    QUrl page {};                                   ///< Its maker's own, where one gets it for this system.
};

std::span<const Program> all();
const Program* byKey(QStringView key);

/** Where an app has its id, a program has this: "program:wechat". No app's id has a colon in it. */
QString idOf(QAnyStringView key);
const Program* byId(QStringView id);                ///< Null for an app, and for what is not in the table.

/** What stands for it where otherwise an app does: its id, its name and its picture. It has no address. */
Service picture(const Program& program);

/** The ids of the whole rail in order. `services`: all apps, hidden ones too, because places count them. */
QStringList railOrder(const QStringList& services, const QList<ProgramEntry>& programs);
/** The reverse: the places after the rail has got this order. Apps that it does not name come after the others. */
QList<ProgramEntry> placedBy(const QStringList& order, const QStringList& services, QList<ProgramEntry> programs);
/** Gives both this order. Unknown names are ignored. */
void putInOrder(HubConfig& config, const QStringList& order);
/** Only what the table knows, each once, sorted by a place that exists among so many apps. */
QList<ProgramEntry> normalized(const QList<ProgramEntry>& raw, qsizetype services);

/**
 * The folder where a program is installed, from the values of its entry in Windows' list of programs. Any of them can be missing. In
 * their order: InstallLocation, DisplayIcon ("C:\X\x.exe,0"), UninstallString ("\"C:\X\Uninstall.exe\" /S"). Only folders on a drive with
 * a letter, never "\\server\folder".
 */
QStringList installFolders(const QString& location, const QString& icon, const QString& uninstaller);

} // namespace hub::programs
