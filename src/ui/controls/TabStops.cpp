/**
 * @file TabStops.cpp
 * @brief See TabStops.h.
 */
#include "ui/controls/TabStops.h"

#include <QWidget>

namespace hub
{

QList<QWidget*> stopsOf(const QWidget* part)
{
    QList<QWidget*> stops = part ? part->findChildren<QWidget*>() : QList<QWidget*>();
    stops.removeIf([](const QWidget* child) { return !(child->focusPolicy() & Qt::TabFocus); });
    return stops;
}

void orderTabStops(const QList<QWidget*>& stops)
{
    for (qsizetype i = 1; i < stops.size(); ++i) { QWidget::setTabOrder(stops.at(i - 1), stops.at(i)); }
}

} // namespace hub
