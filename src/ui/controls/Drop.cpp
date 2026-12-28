/**
 * @file Drop.cpp
 * @brief See Drop.h.
 */
#include "ui/controls/Drop.h"

#include "ui/Glass.h"
#include "ui/Theme.h"

#include <QPainter>

namespace hub
{

Drop::Drop(QWidget* parent, double radius, Paint below, Paint above)
    : QWidget(parent), m_radius(radius), m_below(std::move(below)), m_above(std::move(above)), m_way(new Tween(parent, [this](double) { follow(); }))
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

void Drop::go(const QRectF& from, const QRectF& to)
{
    m_from = isMoving() ? m_now : from;
    m_to = to;
    m_way->jump(0);
    m_now = m_from;
    m_way->go(1, GlideMs, QEasingCurve::Linear, [this] { stop(); }); // The curve is in the glide itself.
    if (!isMoving()) { return; }
    follow();
    raise();
    show();
    parentWidget()->update();                               // The one at rest is gone.
}

void Drop::stop()
{
    m_way->jump(1);
    hide();
    parentWidget()->update();
}

void Drop::follow()
{
    if (!isMoving()) { return; }
    constexpr int Room = 8;                                 // For the shadow.
    m_now = glass::glide(m_from, m_to, m_way->value());
    setGeometry(m_now.adjusted(-Room, -Room, Room, Room).toAlignedRect() & parentWidget()->rect());
    update();
}

void Drop::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.translate(-pos());
    theme::current().paintDrop(painter, m_now, m_radius, m_below);
    if (m_above) { m_above(painter); }
}

} // namespace hub
