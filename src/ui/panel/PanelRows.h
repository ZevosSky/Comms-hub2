/**
 * @file PanelRows.h
 * @brief The items of the panel as widgets, for the default panel. Each ties one panel::Item to a control.
 *
 * A row is made once for an id and is then only told what it shows now, so the keyboard's focus and a movement in it
 * survive, also when an app falls asleep. It reports the item's own Action; what that does is decided far from here.
 */
#pragma once

#include "ui/PanelModel.h"

#include <QWidget>

namespace hub
{

class PanelRow : public QWidget
{
    Q_OBJECT

public:
    PanelRow(const panel::Item& item, QWidget* parent) : QWidget(parent), m_item(item) {}

    const panel::Item& item() const { return m_item; }
    void render(const panel::Item& item);                   ///< Compares first.

    /** The column of commands at the right edge, equal in all rows so that the figures before it line up. */
    virtual int neededColumn() const { return 0; }
    virtual void setColumn(int width) { Q_UNUSED(width); }
    /** The command that takes the row away. When it has gone, the keyboard goes on with the next one. */
    virtual QWidget* command() const { return nullptr; }
    virtual void closeList() {}
    /** The ground of a row that is on its way over others to another place. Invalid: it has arrived. */
    virtual void setGround(const QColor& colour) { Q_UNUSED(colour); }

    bool hasHeightForWidth() const override { return true; }

signals:
    void triggered(const hub::panel::Action& action);
    void listToggled(bool open);
    void heightChanged();

protected:
    virtual void fill(const panel::Item& item) = 0;

private:
    panel::Item m_item;
};

/** An app at rest without a command: such rows stand two beside each other. */
bool standsInColumns(const panel::Item& item);
/** Whether a row made for `row` can show `item` as well. */
bool canShow(const PanelRow& row, const panel::Item& item);
/** The right row for the item's kind, already rendered. The parent owns it. */
PanelRow* makePanelRow(const panel::Item& item, QWidget* parent);

} // namespace hub
