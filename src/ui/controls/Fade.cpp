/**
 * @file Fade.cpp
 * @brief See Fade.h.
 */
#include "ui/controls/Fade.h"

#include <QGraphicsOpacityEffect>

namespace hub
{

namespace
{

void setOpacity(QWidget* widget, double opacity)
{
    auto* effect = qobject_cast<QGraphicsOpacityEffect*>(widget->graphicsEffect());
    if (opacity >= 1.0)
    {
        if (effect) { widget->setGraphicsEffect(nullptr); } // Deletes it.
        return;
    }
    if (!effect)
    {
        effect = new QGraphicsOpacityEffect;
        widget->setGraphicsEffect(effect);                  // Owns it from here on.
    }
    effect->setOpacity(opacity);
}

} // namespace

Fade::Fade(QWidget* widget) : Tween(widget, [widget](double opacity) { setOpacity(widget, opacity); })
{
    jump(1);
}

void Fade::appear(QWidget* widget, int milliseconds)
{
    if (motion::reduced() || !widget->isVisible()) { return; }
    Fade* fade = nullptr;                                   // One that has arrived is about to be deleted.
    for (Fade* running : widget->findChildren<Fade*>(Qt::FindDirectChildrenOnly)) { if (running->isMoving()) { fade = running; } }
    if (!fade) { fade = new Fade(widget); }
    fade->jump(0);
    fade->go(1, milliseconds, QEasingCurve::Linear, [fade] { fade->deleteLater(); });
}

} // namespace hub
