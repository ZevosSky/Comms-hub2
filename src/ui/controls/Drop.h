/**
 * @file Drop.h
 * @brief The drop that marks the chosen one of several while it glides to another, in a theme that has drops.
 *
 * At rest there is none: whoever holds the several paints the drop below them, as part of its ground. Only on the way
 * this widget lies over them, as small as the drop itself, and shows them bent through it.
 */
#pragma once

#include "ui/Glass.h"
#include "ui/Motion.h"

namespace hub
{

class Drop : public QWidget
{
    Q_OBJECT

public:
    using Paint = std::function<void(QPainter&)>;

    /** Both paint in the parent's coordinates: `below` what the drop passes over, `above` what stays clear of it. */
    Drop(QWidget* parent, double radius, Paint below, Paint above = {});

    /** If it is still moving it goes on from where it is. Where nothing moves it is there at once. The colours are DropLook::trace. */
    void go(const QRectF& from, const QRectF& to, const QColor& fromTrace = {}, const QColor& toTrace = {});
    void stop();
    bool isMoving() const { return m_way->isMoving(); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void follow();
    double time() const;                                    ///< Since it left, in milliseconds.
    double bend() const;
    QColor trace() const;

    double m_radius;
    Paint m_below;
    Paint m_above;
    glass::Glide m_glide;
    QRectF m_now;
    QColor m_fromTrace;
    QColor m_toTrace;
    double m_fromBend = 0.0;
    Tween* m_way;                                           ///< The time, 0 .. 1. A child of the parent, which is what can be seen when it starts.
};

} // namespace hub
