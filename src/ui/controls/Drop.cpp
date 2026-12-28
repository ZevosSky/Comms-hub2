/**
 * @file Drop.cpp
 * @brief See Drop.h.
 */
#include "ui/controls/Drop.h"

#include "ui/Glass.h"
#include "ui/Theme.h"

#include <QPainter>

#include <algorithm>

namespace hub
{

Drop::Drop(QWidget* parent, double radius, Paint below, Paint above)
    : QWidget(parent), m_radius(radius), m_below(std::move(below)), m_above(std::move(above)), m_way(new Tween(parent, [this](double) { follow(); }))
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

void Drop::go(const QRectF& from, const QRectF& to, const QColor& fromTrace, const QColor& toTrace)
{
    m_fromBend = isMoving() ? bend() : 0.0;
    m_fromTrace = isMoving() ? trace() : fromTrace;
    m_toTrace = toTrace;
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

/** At rest nothing is bent. So the bend comes as it leaves and has gone when it arrives, each in this share of the way. */
double Drop::bend() const
{
    constexpr double Share = .2;
    const double way = m_way->value();
    return std::min(m_fromBend + (1 - m_fromBend) * std::min(way / Share, 1.0), std::min((1 - way) / Share, 1.0));
}

QColor Drop::trace() const
{
    return m_fromTrace.isValid() && m_toTrace.isValid() ? theme::mix(m_fromTrace, m_toTrace, m_way->value()) : m_toTrace;
}

void Drop::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.translate(-pos());
    theme::current().paintDrop(painter, m_now, m_radius, { .trace = trace(), .bend = bend() }, m_below);
    if (m_above) { m_above(painter); }
}

} // namespace hub
