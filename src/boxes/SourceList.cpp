/**
 * @file SourceList.cpp
 * @brief See SourceList.h.
 */
#include "boxes/SourceList.h"

#include <QEvent>
#include <QItemSelectionModel>

namespace hub
{

SourceList::SourceList(QWidget* parent) : QListView(parent)
{
    setFrameShape(QFrame::NoFrame);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setTextElideMode(Qt::ElideRight);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setMouseTracking(true);
}

bool SourceList::event(QEvent* event)
{
    const bool done = QListView::event(event);
    // Rows that were there from the start have been put in place without the style sheet, too close together. They would be
    // painted over each other, and a click on one would choose the next.
    if (event->type() == QEvent::Polish) { scheduleDelayedItemsLayout(); }
    return done;
}

void SourceList::rowsAboutToBeRemoved(const QModelIndex& parent, int start, int end)
{
    // The current row as well as the chosen one: Qt chooses the neighbour of the current one.
    if (const QModelIndex now = currentIndex(); now.isValid() && now.parent() == parent && now.row() >= start && now.row() <= end) { selectionModel()->clear(); }
    QListView::rowsAboutToBeRemoved(parent, start, end);
}

} // namespace hub
