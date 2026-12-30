/**
 * @file TabStops.cpp
 * @brief See TabStops.h.
 */
#include "ui/controls/TabStops.h"

#include <QWidget>

#include <algorithm>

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

bool goToNextStop(QList<QWidget*> stops, const QWidget* from, bool forward)
{
    stops.removeIf([from](const QWidget* one) { return one != from && !(one->isVisible() && one->isEnabled()); });
    if (stops.isEmpty()) { return false; }
    // What holds some of them, as a panel does, stands right before the first one.
    const auto at = std::ranges::find_if(stops, [from](const QWidget* one) { return from && (one == from || from->isAncestorOf(one)); });
    const qsizetype here = at == stops.end() ? 0 : at - stops.begin();
    const bool isOne = at != stops.end() && *at == from;
    const qsizetype next = forward ? (isOne ? here + 1 : here) : here - 1;
    QWidget* const to = stops.at((next + stops.size()) % stops.size());
    if (to == from) { return false; }
    to->setFocus(forward ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    return true;
}

} // namespace hub
