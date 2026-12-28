/**
 * @file TabStops.h
 * @brief The order in which Tab goes through a window. Qt's own is that in which things were made, and here the parts of
 *        a window are made again and again: it is put right at the moment somebody presses Tab.
 */
#pragma once

#include <QList>

class QWidget;

namespace hub
{

QList<QWidget*> stopsOf(const QWidget* part);               ///< As they lie in it. Hidden ones too, which Qt passes over. Null: none.
void orderTabStops(const QList<QWidget*>& stops);           ///< One right behind the other; everything else in the window comes after them.

} // namespace hub
