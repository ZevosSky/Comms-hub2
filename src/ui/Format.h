/**
 * @file Format.h
 * @brief Wording, number formatting and reordering rules of the shell. Port of src/lib/format.js and order.js.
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

/** Coarse state behind the rail cues and status chips. */
enum class Condition { Hidden, Asleep, Loading, Connected, SignedOut, Offline, Failed };
enum class ChipTone { Ok, Warn, Error, Muted };

inline constexpr double ZoomMinimum = 0.5;
inline constexpr double ZoomMaximum = 2.0;
inline constexpr int DockHeightMinimum = 280;
inline constexpr int DockHeightMaximum = 720;

bool hasReminders(const Service& service);      ///< Google Calendar: more than messages is missed while it sleeps.
Condition condition(const ServiceRow& row);
ChipTone tone(Condition condition);
QString stateLabel(const ServiceRow& row, const Settings& settings); ///< "Open now", "Sleeps after 10 min"...
QString describe(const ServiceRow& row, bool isActive); ///< Tooltip and accessible name of a rail button.
QString describeBadge(const ServiceRow& row);           ///< "3 unread", "1 new alert", or empty.
QString memory(qint64 bytes);                           ///< "210 MB", "1.4 GB", or a dash when unknown.
double stepZoom(double factor, int direction);          ///< One 10 % step, kept in range.

QString singleLine(const QString& text, int limit = 300); ///< No control characters, line breaks or bidi overrides.
/** The host in Punycode, so look-alike letters show. A long one loses its front: the end decides whose site it is. */
QString shortHost(const QUrl& url, int limit = 60);
QString menuText(const QString& text);                    ///< For QAction and buttons: "&" stays a character.
QString toolTip(const QString& text);                     ///< QToolTip guesses at rich text; this removes the guess.

QStringList enabledIds(const QVector<ServiceRow>& rows);
/** The full order after moving `id` one place among the visible apps; hidden apps keep their slots. */
std::optional<QStringList> moveAmongVisible(const QVector<ServiceRow>& rows, const QString& id, int direction);
/** The full order after dropping `id` at `index` of the visible apps counted without it. Nullopt: no change. */
std::optional<QStringList> dropAmongVisible(const QVector<ServiceRow>& rows, const QString& id, int index);

} // namespace hub::format
