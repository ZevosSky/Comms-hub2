/**
 * @file OtherProgram.h
 * @brief Finds the program of core/Programs.h on this computer and starts it, the way the desktop's own menu would.
 *
 * Only the system's registration counts. On Windows that is its entry in the list of installed programs for all users, which takes an
 * administrator to change. Not the "weixin:" scheme, whose command line is made to be followed by text from a web page. On Linux it is
 * the desktop entry that the menu would take: one in the user's own folder comes before the one of a package.
 *
 * A program that runs already gets started again, as with its icon in the menu. That it then brings its own window to the front is its own
 * business, and with WeChat nobody has tried it yet. We look at nobody's windows or processes for that.
 */
#pragma once

#include "core/Programs.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

class QWidget;

namespace hub
{

struct FoundProgram
{
    QString file;                       ///< The whole path.
    QStringList arguments;
    QString folder;                     ///< Where it runs. Never ours: an update could not take our folder away while it runs.
    bool operator==(const FoundProgram&) const = default;
};

/** Looks at the system each time, because it can be installed while we run. Nothing: it is not installed. */
std::optional<FoundProgram> findProgram(const programs::Program& program);

#ifdef Q_OS_LINUX
/** The same in these folders of desktop entries. The first folder that has one of that name decides about it. */
std::optional<FoundProgram> findProgramIn(const QStringList& folders, const programs::Program& program);
#endif

/**
 * Asks a Wayland desktop for its leave that a program started now comes to the front. Only for a press that the user has just made. `ours`:
 * the window that asks when the press has closed its own, a menu for example. `answer` gets it, or an empty text where there is none to be
 * had. At once or half a second later at most, unless `context` goes first.
 */
void askLeave(const QObject* context, const QWidget* ours, const std::function<void(const QString&)>& answer);

/** Starts it and does not wait for it. It gets none of our files, and it goes on when we end. `leave`: what askLeave() has brought. */
bool startProgram(const FoundProgram& program, const QString& leave);

/** Whoever is started from now on gets none of the files that we have open. Nothing to do on Windows, where each start says so for itself. */
void keepFilesToOurselves();

} // namespace hub
