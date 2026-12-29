/**
 * @file Accessible.h
 * @brief What screen readers cannot learn from Qt by itself.
 *
 * They ask what lies at a point when it is touched, or when the mouse rests there. Qt answers with the first child whose
 * place holds the point. Where one widget goes on below another, as the panel does below the title bar, that is the lower one.
 * So it is in a row of the panel, where the command lies on the button or the text that fills the row.
 */
#pragma once

#include <QWidget>

namespace hub::accessible
{

/** A plain widget whose children lie over each other. */
class Layers : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
};

/** From now on Layers, the main window and the rows of the panel answer with the child that is on top. Once is enough. */
void install();

} // namespace hub::accessible
