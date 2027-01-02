/**
 * @file Format.h
 * @brief Formatting of numbers and foreign text, and the reordering rules. The words are in Words.h.
 *
 * Pure functions: no widgets. Everything that turns page-controlled or typed text into something a widget may show
 * goes through singleLine(), menuText() or toolTip(), so no name or title can become markup or a mnemonic.
 */
#pragma once

#include "ui/HubUi.h"

#include <QStringList>

#include <optional>

namespace hub::format
{

inline constexpr double ZoomMinimum = 0.5;
inline constexpr double ZoomMaximum = 2.0;
inline constexpr int DockHeightMinimum = 280;
inline constexpr int DockHeightMaximum = 720;
inline constexpr int DockHeightStep = 20;

int megabytes(qint64 bytes);                            ///< Whole MB, never GB, so figures compare by their length. -1: unknown.
QString count(int number);                               ///< With the user's thousands separator: "1,204".
double stepZoom(double factor, int direction);          ///< One 10 % step, kept in range.

QString singleLine(const QString& text, int limit = 300); ///< No control characters, line breaks or bidi overrides.
/** The host in Punycode, so look-alike letters show. A long one loses its front: the end decides whose site it is. */
QString shortHost(const QUrl& url, int limit = 60);
QString menuText(const QString& text);                    ///< For QAction and buttons: "&" stays a character.
QString toolTip(const QString& text);                     ///< QToolTip guesses at rich text; this removes the guess.

QStringList railIds(const HubSnapshot& snapshot);         ///< What one sees in the rail, in its order: the shown apps and the programs.

/** The rail after a move. In what follows `id` is that of an app, a program or a whole folder, and nullopt means no change. */
struct Arrangement
{
    QStringList ids;                                      ///< All of them. Hidden apps keep their slots.
    QList<Folder> folders;
};
/** `id` comes before `next`, or to the end if that is empty, and into `folder`, or into none. */
std::optional<Arrangement> drop(const HubSnapshot& snapshot, const QString& id, const QString& next, const QString& folder = {});
/** `id` comes to the end of the folder `other`, or makes a new one with the app `other`. */
std::optional<Arrangement> join(const HubSnapshot& snapshot, const QString& id, const QString& other);
/** One place up or down: past the whole of a folder, and never out of its own. */
std::optional<QStringList> moveAmongVisible(const HubSnapshot& snapshot, const QString& id, int direction);

} // namespace hub::format
