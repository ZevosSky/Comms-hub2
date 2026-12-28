/**
 * @file SheetHead.h
 * @brief The first line of a dialog: its title at the left and the closing sign in the corner.
 */
#pragma once

#include "ui/controls/Button.h"
#include "ui/controls/Text.h"

#include <QBoxLayout>

namespace hub
{

struct SheetHead
{
    static constexpr int Below = 14;                        ///< From the title to a field's ground, in all dialogs, so that nothing jumps between two steps.

    /** `drop`: from the sheet's margin down to the title. The three belong to `parent`; the layout is still to be placed. */
    SheetHead(int drop, QWidget* parent)
        : row(new QHBoxLayout), title(new Label(Text::Title, &Colours::ink, parent, true)),
          close(new SignButton(Glyph::Close, QStringLiteral("Close"), QStringLiteral("Close (Esc)"), parent))
    {
        title->setContentsMargins(0, drop, 0, 0);
        row->addWidget(title, 1, Qt::AlignTop);
        row->addWidget(close, 0, Qt::AlignTop);
    }

    QHBoxLayout* row;
    Label* title;
    SignButton* close;
};

} // namespace hub
