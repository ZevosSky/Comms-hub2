/**
 * @file Fade.h
 * @brief Lets a widget, with all it holds, appear and go by its opacity, and come a short way while it appears.
 *
 * An effect does it, and only while the widget is not wholly there: at rest it is painted directly again. Effects do not
 * nest, so nothing inside a widget may fade while the widget itself does.
 */
#pragma once

#include "ui/Motion.h"

#include <QPoint>

namespace hub
{

/** A child of the widget it fades. Its value is the opacity. */
class Fade : public Tween
{
    Q_OBJECT

public:
    /** `from`: how far from its place it begins to appear. Only its picture moves; when it goes it stays where it is. */
    explicit Fade(QWidget* widget, QPoint from = {});

    /** From nothing to wholly there, for what was not on screen before. Nothing of it stays. */
    static void appear(QWidget* widget, int milliseconds, QPoint from = {});
};

} // namespace hub
