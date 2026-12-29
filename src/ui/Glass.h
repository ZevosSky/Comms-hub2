/**
 * @file Glass.h
 * @brief A body of clear glass with thickness, drawn by ourselves with a plain QPainter.
 *
 * It is a rounded shape whose middle is flat and whose rim is curved. What lies below is seen through it: unchanged in the
 * middle, and at the rim shifted, the more the closer to the edge. On the rim lies a thin line of light where the
 * light comes from and a fainter one opposite, where also gathers what colour the glass has; and around it lies a soft shadow.
 *
 * Words that stand on it need a calm ground, whatever comes to lie below. For them the middle can be hazy and nearly full,
 * while the rim stays clear and shows what goes under it.
 *
 * It bends only what the caller draws into it. Without anything below, the same body is a picture that is kept; with it,
 * it is worked out for each painting, some thousand pixels. Nothing here runs by itself.
 */
#pragma once

#include <QColor>
#include <QRectF>

#include <functional>
#include <optional>

class QPainter;

namespace hub::glass
{

/** Draws what is seen through the glass, in the coordinates of the painter that the glass is painted with. */
using Below = std::function<void(QPainter&)>;

/** In logical pixels. */
struct Body
{
    double rim = 6;             ///< Width of the curved edge.
    double bend = 7;            ///< How far the outermost points are shifted: inwards, which draws them out. Negative: outwards,
                                ///< and what lies around the glass goes on in its rim, pressed together.
    QColor tint = Qt::transparent; ///< Over what is seen through it.
    QColor rimTint {};          ///< The same at the edge, where another one runs into it. Invalid: all of it has one tint.
    double haze = 0;            ///< How far what lies below is blurred in the middle. The rim is clear at its edge.
    QColor light = Qt::transparent; ///< The line on the side of the light.
    double back = .4;           ///< The share of it on the other side.
    double glow = .3;           ///< The share of it that gathers inside the rim there,
    QColor trace {};            ///< and a colour that gathers there instead. Invalid: none.
    QColor dark = Qt::transparent; ///< Inside the rim on the side of the light.
    QColor shadow = Qt::transparent;
    double fall = .75;          ///< How far the shadow is shifted down,
    double blur = 2;            ///< and how far it reaches.
    bool isKept = true;         ///< As a picture. Not for one that stretches: each frame would leave another one behind.
};

/** How far a body's shadow reaches beyond it. */
double room(const Body& body);

/** `below`: what it bends. Without it the glass lies on whatever is painted there already, and may be kept as a picture. */
void paint(QPainter& painter, const QRectF& shape, double radius, const Body& body, const Below& below = {});

/**
 * Draws `area` on a clear picture of its own, so that `draw` can take away again what it has drawn. The picture is kept under
 * `key`, for what is made with some work, painted often and seldom different; without a key it is for this one time.
 */
void paintApart(QPainter& painter, const QRectF& area, const QString& key, const Below& draw);

/**
 * The way of a drop from one place to another. Each edge hangs on a spring of its own, and the one in front has the stiffer one:
 * so the drop answers at once, grows long while it is fast, and is caught up with by its own end as it settles. Sent somewhere
 * else on the way it keeps its speed.
 */
class Glide
{
public:
    static constexpr double Ms = 460;                       ///< Then it rests. Nine tenths of the way take less than half of that.

    void start(const QRectF& from, const QRectF& to);
    void turn(double ms, const QRectF& to);                 ///< From where it is by then. That is its new beginning.
    QRectF at(double ms) const;
    double left(double ms) const;                           ///< How far its end still has to go, in logical pixels.
    double done(double ms) const;                           ///< The share of the way, for a colour that changes with it.

private:
    struct Edge
    {
        double to = 0;
        double away = 0;                                    ///< At the beginning, and with which speed, in pixels a second.
        double speed = 0;
        bool leads = false;

        double now(double seconds) const;
        double pace(double seconds) const;
    };
    void send(const QRectF& to, const QPointF& way);

    Edge m_left, m_top, m_right, m_bottom;
    QSizeF m_size;                                          ///< At the beginning.
    QRectF m_to;
    double m_far = 0;
    bool m_upright = true;
};

/**
 * The system asks for plain grounds: high contrast, no transparency, a remote session or a battery that has to last. When the
 * answer has changed since the last time, all windows are drawn anew.
 */
bool isUnwanted();
/** What the system says no longer counts. For tests: the computer they run on may ask for either. */
void setUnwanted(std::optional<bool> unwanted);

} // namespace hub::glass
