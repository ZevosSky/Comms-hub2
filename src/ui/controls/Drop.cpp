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
    if (isMoving()) { m_glide.turn(time(), to); }
    else { m_glide.start(from, to); }
    m_way->jump(0);
    m_now = m_glide.at(0);
    m_way->go(1, qRound(glass::Glide::Ms), QEasingCurve::Linear, [this] { stop(); }); // The curve is in the glide itself.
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
    m_now = m_glide.at(time());
    setGeometry(m_now.adjusted(-Room, -Room, Room, Room).toAlignedRect() & parentWidget()->rect());
    update();
}

double Drop::time() const
{
    return m_way->value() * glass::Glide::Ms;
}

/** At rest nothing is bent. So the bend comes as it leaves, and goes with the last of the way, when its end draws in over the new place. */
double Drop::bend() const
{
    constexpr double Comes = 50;
    constexpr double Goes = 12;
    const double now = time();
    return std::min(m_fromBend + (1 - m_fromBend) * std::min(now / Comes, 1.0), std::min(m_glide.left(now) / theme::current().measure(Goes), 1.0));
}

QColor Drop::trace() const
{
    return m_fromTrace.isValid() && m_toTrace.isValid() ? theme::mix(m_fromTrace, m_toTrace, m_glide.done(time())) : m_toTrace;
}

void Drop::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.translate(-pos());
    theme::current().paintDrop(painter, m_now, m_radius, { .trace = trace(), .bend = bend() }, m_below);
    if (m_above) { m_above(painter); }
}

} // namespace hub
