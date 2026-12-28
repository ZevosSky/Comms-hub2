/**
 * @file PanelRows.h
 * @brief The items of the panel as widgets, for every panel made of rows. Each ties one panel::Item to a control.
 *
 * A row is made once for an id and is then only told what it shows now, so the keyboard's focus and a movement in it
 * survive, also when an app falls asleep. It reports the item's own Action; what that does is decided far from here.
 */
#pragma once

#include "ui/PanelModel.h"
#include "ui/Theme.h"

#include <QWidget>

namespace hub
{

/** What a panel sets in the rows it shares with the others. As it stands here it is the look of ListPanel. */
struct RowLook
{
    Text name = Text::Body;                                 ///< Of an app's name and figure.
    Text answer = Text::Body;                               ///< Of "not available here".
    int app = 34;                                           ///< Height of an app's row.
    int resting = 32;                                       ///< The same for one that is only a name.
    int icon = 20;                                          ///< Side of an app's icon. 0: none.
    int picture = 48;                                       ///< The same beside the name of the open app. 0: none.
    int space = 7;                                          ///< Between a name, its count and what is said about the app.
    int factSpace = 4;                                      ///< The same in the other rows.
    bool openGround = true;                                 ///< The open app stands on a ground. Else the panel marks it, and pointing at it changes nothing.
    bool wholeRow = true;                                   ///< Pointing at an app lights the whole row. Else only up to its figure.
    bool evenCommands = true;                               ///< Commands are as wide as their column.
    bool countIsWord = false;                               ///< The count is a word in red, not a figure on red.
    bool wordChoice = false;                                ///< All values of a choice are in sight.
    bool hiddenQuiet = false;                               ///< A hidden app's name is secondary text.
    QColor Colours::* own = &Colours::quiet;                ///< The figure of Comms Hub itself.
};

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
PanelRow* makePanelRow(const panel::Item& item, const RowLook& look, QWidget* parent);

} // namespace hub
