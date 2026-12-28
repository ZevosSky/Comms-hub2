/**
 * @file Fade.cpp
 * @brief See Fade.h.
 */
#include "ui/controls/Fade.h"

#include "ui/Theme.h"

#include <QGraphicsEffect>
#include <QPainter>

namespace hub
{

namespace
{

/** Paints what the widget would have painted, fainter and a little beside its place. */
class Passing : public QGraphicsEffect
{
public:
    void set(double opacity, QPointF off)
    {
        m_opacity = opacity;
        m_off = off;
        updateBoundingRect();
        update();
    }
    QRectF boundingRectFor(const QRectF& source) const override { return source | source.translated(m_off); }

protected:
    void draw(QPainter* painter) override
    {
        if (m_opacity <= 0.0) { return; }
        QPoint at;
        const QPixmap picture = sourcePixmap(Qt::DeviceCoordinates, &at, NoPad);
        painter->save();
        painter->setOpacity(m_opacity);
        painter->setWorldTransform({});
        painter->drawPixmap(QPointF(at) + m_off, picture);
        painter->restore();
    }

private:
    double m_opacity = 1.0;
    QPointF m_off;
};

void show(QWidget* widget, double opacity, QPointF off)
{
    auto* effect = dynamic_cast<Passing*>(widget->graphicsEffect());
    if (opacity >= 1.0)
    {
        if (effect) { widget->setGraphicsEffect(nullptr); } // Deletes it.
        return;
    }
    if (!effect)
    {
        effect = new Passing;
        widget->setGraphicsEffect(effect);                  // Owns it from here on.
    }
    effect->set(opacity, off);
}

} // namespace

Fade::Fade(QWidget* widget, QPoint from) : Tween(widget, [this, widget, from](double share)
    {
        const bool comes = target() == 1.0 && !from.isNull();
        show(widget, share, comes ? QPointF(from) * (1.0 - theme::current().motion().out.valueForProgress(share)) : QPointF());
    })
{
    jump(1);
}

void Fade::appear(QWidget* widget, int milliseconds, QPoint from)
{
    if (motion::reduced() || !widget->isVisible()) { return; }
    Fade* fade = nullptr;                                   // One that has arrived is about to be deleted.
    for (Fade* running : widget->findChildren<Fade*>(Qt::FindDirectChildrenOnly)) { if (running->isMoving()) { fade = running; } }
    if (!fade) { fade = new Fade(widget, from); }
    fade->jump(0);
    fade->go(1, milliseconds, QEasingCurve::Linear, [fade] { fade->deleteLater(); });
}

} // namespace hub
