/**
 * @file Accessible.h
 * @brief What screen readers cannot learn from Qt by itself.
 *
 * They ask what lies at a point when it is touched, or when the mouse rests there. Qt answers with the first child whose
 * place holds the point. Where one widget goes on below another, as the panel does below the title bar, that is the lower one.
 * So it is in a row of the panel, where the command lies on the button or the text that fills the row.
 *
 * And they press buttons themselves, as does whoever controls the computer by voice. Qt's own answer to that gives a switch its
 * other mark without a click: it then says "on", and nobody has heard of it. Every button of the program answers here instead,
 * and all of its actions are a click.
 */
#pragma once

#include <QWidget>

#include <optional>

namespace hub::accessible
{

/** A plain widget whose children lie over each other. */
class Layers : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
};

/** What of a button only the eye would know. */
struct Painted
{
    std::optional<bool> isOpen {};                          ///< It opens a list below it, and has.
    std::optional<bool> isOn {};                            ///< It is a switch in the shape of a sign, and is on.
    bool isText = false;                                    ///< There is never anything to press.
};

/** What Qt tells nobody because it does not know it. */
enum class Change { Useful, Open, On };
void tell(QWidget& button, Change change);

/**
 * From now on Layers, the main window and the rows of the panel answer with the child that is on top, and buttons are clicked.
 * Once is enough.
 */
void install();

} // namespace hub::accessible
