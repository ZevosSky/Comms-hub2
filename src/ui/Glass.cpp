/**
 * @file Glass.cpp
 * @brief See Glass.h.
 */
#include "ui/Glass.h"

#include <QApplication>
#include <QDeadlineTimer>
#include <QImage>
#include <QPainter>
#include <QPixmapCache>
#include <QStyleHints>
#include <QTransform>
#include <QWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

#if __has_include(<QAccessibilityHints>)
#include <QAccessibilityHints>                              // Without it wantsContrast() below would not see that Qt has them.
#endif

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace hub::glass
{

namespace
{

constexpr double Refraction = 1.5;                          // Of window glass.
constexpr float LightX = -.45f;                             // It comes from above, a little from the left.
constexpr float LightY = -.893f;

/** A colour in numbers that thousands of pixels can take. */
struct Coat
{
    Coat(const QColor& colour) : blue(float(colour.blue())), green(float(colour.green())), red(float(colour.red())), alpha(colour.alphaF()) {}
    float blue, green, red;                                 ///< 0 .. 255.
    float alpha;                                            ///< 0 .. 1.
};

struct Pixel
{
    float blue = 0, green = 0, red = 0, alpha = 0;          ///< 0 .. 255, premultiplied.

    void cover(const Coat& colour, float share)
    {
        const float a = colour.alpha * share;
        const float rest = 1 - a;
        blue = blue * rest + colour.blue * a;
        green = green * rest + colour.green * a;
        red = red * rest + colour.red * a;
        alpha = alpha * rest + 255 * a;
    }
};

Pixel between(const Pixel& a, const Pixel& b, float share)
{
    const auto mix = [share](float from, float to) { return from + (to - from) * share; };
    return { mix(a.blue, b.blue), mix(a.green, b.green), mix(a.red, b.red), mix(a.alpha, b.alpha) };
}

/** By how much a ray is shifted that enters at `depth` (0 the edge .. 1 the flat middle), as a share of the most. */
float shift(double depth)
{
    // Of a rim that is a quarter of a circle but for its last bit, where a pixel would have to show too much at once.
    constexpr double Steepest = .92;
    const auto turned = [](double slope) { return std::tan(std::asin(slope) - std::asin(slope / Refraction)); };
    return float(turned(Steepest * (1 - depth)) / turned(Steepest));
}

/** Between four pixels. Outside the picture its edge goes on. */
Pixel sample(const QImage& image, float x, float y)
{
    x = std::clamp(x - .5f, 0.f, float(image.width() - 1));
    y = std::clamp(y - .5f, 0.f, float(image.height() - 1));
    const int left = int(x);
    const int top = int(y);
    const int right = std::min(left + 1, image.width() - 1);
    const int bottom = std::min(top + 1, image.height() - 1);
    const float fx = x - float(left);
    const float fy = y - float(top);
    const auto* upper = reinterpret_cast<const QRgb*>(image.constScanLine(top));
    const auto* lower = reinterpret_cast<const QRgb*>(image.constScanLine(bottom));
    const auto mix = [&](int place)                         // Of a colour in the four bytes.
    {
        const auto part = [place](QRgb pixel) { return float((pixel >> place) & 0xff); };
        const float above = part(upper[left]) * (1 - fx) + part(upper[right]) * fx;
        const float under = part(lower[left]) * (1 - fx) + part(lower[right]) * fx;
        return above * (1 - fy) + under * fy;
    };
    return { mix(0), mix(8), mix(16), mix(24) };
}

/** Made small and large again: `reach` pixels run into each other, and what is left of them is a cloud. */
QImage blurred(const QImage& image, int reach)
{
    const QSize small(std::max(1, image.width() / reach), std::max(1, image.height() / reach));
    return image.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).scaled(image.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(image.format());
}

/** `shape` in pixels of the picture, as all lengths here; `scale`: how many of them are a logical one. */
QImage render(const QSize& size, const QRectF& shape, double radius, const Body& body, double scale, const QImage& seen)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    const float middleX = float(shape.center().x());
    const float middleY = float(shape.center().y());
    const float halfX = float(shape.width() / 2);
    const float halfY = float(shape.height() / 2);
    const float corner = std::min({ float(radius * scale), halfX, halfY });
    const float insideX = halfX - corner;                   // Half of the part without corners.
    const float insideY = halfY - corner;
    const float rim = std::min({ float(body.rim * scale), halfX, halfY });
    const float line = float(std::max(1.0, 1.1 * scale));
    const float fall = float(body.fall * scale);
    const float blur = float(std::max(.5, body.blur * scale));
    constexpr int Steps = 64;
    float shifts[Steps + 2];
    for (int i = 0; i < Steps + 2; ++i) { shifts[i] = shift(std::min(1.0, double(i) / Steps)) * float(body.bend * scale); }
    // What stands in the middle of a hazy glass lies on this, and at the rim it goes over into the clear picture.
    const QImage calm = body.haze > 0 && !seen.isNull() ? blurred(seen, std::max(1, qRound(body.haze * scale))) : seen;
    const Coat tint = body.tint;
    const Coat rimTint = body.rimTint.isValid() ? body.rimTint : body.tint;
    const Coat dark = body.dark;
    const Coat light = body.light;
    const Coat shadow = body.shadow;
    const auto apart = [insideX, insideY, corner](float x, float y) // From the edge; within the shape it is negative.
    {
        const float qx = std::fabs(x) - insideX;
        const float qy = std::fabs(y) - insideY;
        const float outX = std::max(qx, 0.f);
        const float outY = std::max(qy, 0.f);
        return std::sqrt(outX * outX + outY * outY) + std::min(std::max(qx, qy), 0.f) - corner;
    };
    const auto packed = [](const Pixel& pixel)
    {
        const int alpha = int(pixel.alpha + .5f);
        return qRgba(std::min(int(pixel.red + .5f), alpha), std::min(int(pixel.green + .5f), alpha), std::min(int(pixel.blue + .5f), alpha), alpha);
    };
    const auto flat = [&](QRgb below)
    {
        Pixel pixel { float(qBlue(below)), float(qGreen(below)), float(qRed(below)), float(qAlpha(below)) };
        pixel.cover(tint, 1);
        return packed(pixel);
    };
    Coat gathered = body.trace.isValid() ? body.trace : body.light;
    if (!body.trace.isValid()) { gathered.alpha *= float(body.glow); }
    const QRgb plain = flat(0);
    const bool tinted = body.tint.alpha() > 0;

    /** All that a point of the glass is but for what is seen there. */
    struct Point
    {
        float inside;                                       ///< The share of the pixel that the glass has.
        float shade;                                        ///< And of the shadow, where the glass has not all of it.
        float towardsX, towardsY;                           ///< The way to the nearest edge.
        float depth, part, calmed;                          ///< From there, and as shares of the rim.
    };
    const auto pointAt = [&](float x, float y)
    {
        Point point {};
        const float distance = apart(x, y);
        point.inside = std::clamp(.5f - distance, 0.f, 1.f);
        if (point.inside < 1)
        {
            const float share = std::clamp(.5f - apart(x, y - fall) / (2 * blur), 0.f, 1.f);
            point.shade = share * share * (3 - 2 * share);
        }
        if (point.inside <= 0) { return point; }
        // Where two straight sides meet the way changes softly, or the light would show a crease.
        const float overX = std::fabs(x) - insideX;
        const float overY = std::fabs(y) - insideY;
        const bool corners = overX > .01f || overY > .01f;
        const float dx = corners ? std::max(overX, 0.f) + .001f : overX > overY ? 1.f : 0.f;
        const float dy = corners ? std::max(overY, 0.f) + .001f : overX > overY ? 0.f : 1.f;
        const float length = std::sqrt(dx * dx + dy * dy);
        point.towardsX = std::copysign(dx / length, x);
        point.towardsY = std::copysign(dy / length, y);
        point.depth = std::max(-distance, 0.f);
        point.part = std::min(point.depth / rim, 1.f);
        point.calmed = body.rimTint.isValid() || body.haze > 0 ? point.part * point.part * (3 - 2 * point.part) : 1.f;
        return point;
    };
    const auto shifted = [&](const Point& point)
    {
        const float at = point.part * Steps;
        const int step = int(at);
        return shifts[step] + (shifts[step + 1] - shifts[step]) * (at - float(step));
    };
    const auto finished = [&](const Point& point, Pixel glass)
    {
        Pixel pixel;
        pixel.cover(shadow, point.shade);
        if (point.inside <= 0) { return pixel; }
        glass.cover(rimTint, 1 - point.calmed);
        glass.cover(tint, point.calmed);
        const float curved = (1 - point.part) * (1 - point.part);
        const float facing = point.towardsX * LightX + point.towardsY * LightY;
        const float lit = std::max(facing, 0.f);
        const float away = std::max(-facing, 0.f);
        // As in a drop of water: what comes in at the lit side gathers at the other one.
        glass.cover(dark, curved * lit);
        glass.cover(gathered, curved * away);
        const float edge = std::max(1 - point.depth / line, 0.f);
        glass.cover(light, std::min(1.f, edge * 1.4f) * std::min(1.f, .14f + lit * lit + float(body.back) * away * away));
        return between(pixel, glass, point.inside);
    };

    const int width = size.width();
    // Between the corners a row of the rim is the same all along but for what is seen there, and that is most of a wide one.
    const int straightFrom = std::clamp(int(std::ceil(middleX - insideX)), 0, width);
    const int straightTo = std::clamp(int(std::floor(middleX + insideX)), straightFrom, width);
    const auto fillStraight = [&](QRgb* out, const Point& point, float rowAt)
    {
        const Pixel base = finished(point, {});
        if (seen.isNull() || point.inside <= 0)
        {
            std::fill(out + straightFrom, out + straightTo, packed(base));
            return;
        }
        const float share = finished(point, { 1, 1, 1, 1 }).alpha - base.alpha;
        const float from = std::clamp(rowAt - point.towardsY * shifted(point), 0.f, float(size.height() - 1));
        const int upper = int(from);
        const int lower = std::min(upper + 1, size.height() - 1);
        const float under = from - float(upper);
        const float hazy = body.haze > 0 ? point.calmed : 0.f;
        constexpr float One = 1 << 16;
        const auto whole = [](float value) { return uint(std::max(value, 0.f) * One); };
        const uint shares[] = { whole(share * (1 - hazy) * (1 - under)), whole(share * (1 - hazy) * under), whole(share * hazy * (1 - under)), whole(share * hazy * under) };
        const uint added[] = { whole(base.blue + .5f), whole(base.green + .5f), whole(base.red + .5f), whole(base.alpha + .5f) };
        const uchar* const rows[] = { seen.constScanLine(upper), seen.constScanLine(lower), calm.constScanLine(upper), calm.constScanLine(lower) };
        auto* const bytes = reinterpret_cast<uchar*>(out);
        for (int column = straightFrom; column < straightTo; ++column)
        {
            uint parts[4];
            for (int part = 0; part < 4; ++part)
            {
                const int at = column * 4 + part;
                parts[part] = (rows[0][at] * shares[0] + rows[1][at] * shares[1] + rows[2][at] * shares[2] + rows[3][at] * shares[3] + added[part]) >> 16;
            }
            for (int part = 0; part < 4; ++part) { bytes[column * 4 + part] = uchar(std::min(parts[part], std::min(parts[3], 255u))); }
        }
    };

    for (int row = 0; row < size.height(); ++row)
    {
        auto* const out = reinterpret_cast<QRgb*>(image.scanLine(row));
        const float y = float(row) + .5f - middleY;
        // In the middle nothing is bent. These pixels are most of them, and only copied.
        const float reach = std::fabs(y) <= insideY ? halfX - rim : std::fabs(y) <= halfY - rim ? insideX : 0.f;
        int from = std::clamp(int(std::ceil(middleX - reach)), 0, width);
        int to = reach > 0 ? std::clamp(int(std::floor(middleX + reach)), from, width) : from;
        if (reach <= 0)
        {
            from = straightFrom;
            to = straightTo;
            fillStraight(out, pointAt(0, y), float(row));
        }
        else if (seen.isNull()) { std::fill(out + from, out + to, plain); }
        else
        {
            const auto* const in = reinterpret_cast<const QRgb*>(calm.constScanLine(row));
            if (tinted) { std::transform(in + from, in + to, out + from, flat); }
            else { std::copy(in + from, in + to, out + from); }
        }
        for (int column = 0; column < width; ++column)
        {
            if (column == from && to > from)
            {
                column = to - 1;
                continue;
            }
            const Point point = pointAt(float(column) + .5f - middleX, y);
            if (point.inside <= 0 && point.shade <= 0)
            {
                out[column] = 0;
                continue;
            }
            Pixel glass;
            if (point.inside > 0 && !seen.isNull())
            {
                const float by = shifted(point);
                const float fromX = float(column) + .5f - point.towardsX * by;
                const float fromY = float(row) + .5f - point.towardsY * by;
                glass = sample(seen, fromX, fromY);
                if (body.haze > 0) { glass = between(glass, sample(calm, fromX, fromY), point.calmed); }
            }
            out[column] = packed(finished(point, glass));
        }
    }
    return image;
}

/** Of a kept picture in one direction, and what it fills on the screen. */
struct Part
{
    int from, length;
    int to, fills;                                          ///< 0: nothing. There are three only where the body is longer than its picture.
};

/** A body from `start` on that is `length` long, of a picture where it is `kept` long: both ends, and between them one line again and again. */
std::array<Part, 3> partsOf(int start, int length, int kept, int edge)
{
    const int all = kept + 2 * edge;
    const int first = start - edge;
    if (kept == length) { return { { { 0, all, first, all }, {}, {} } }; }
    const int half = all / 2;
    const int second = start + length + edge - (all - half);
    return { { { 0, half, first, half }, { half, 1, first + half, second - first - half }, { half, all - half, second, all - half } } };
}

/** The painter in the pixels of the screen until the end of the scope. */
class OnScreen
{
public:
    OnScreen(QPainter& painter, const QTransform& screen) : m_painter(painter)
    {
        painter.save();
        painter.setWorldTransform(screen.inverted() * painter.worldTransform());
    }
    ~OnScreen() { m_painter.restore(); }
    OnScreen(const OnScreen&) = delete;
    OnScreen& operator=(const OnScreen&) = delete;

private:
    QPainter& m_painter;
};

/** Newer versions of Qt know it themselves. Asked for by feature, not by version number. */
template <typename Hints>
bool wantsContrast(const Hints* hints)
{
    if constexpr (requires { hints->accessibility()->contrastPreference(); })
    {
        using Preference = decltype(hints->accessibility()->contrastPreference());
        return hints->accessibility()->contrastPreference() == Preference::HighContrast;
    }
    else { return false; }
}

bool systemWantsPlain()
{
#ifdef Q_OS_WIN
    if (::GetSystemMetrics(SM_REMOTESESSION)) { return true; }
    HIGHCONTRASTW contrast {};
    contrast.cbSize = sizeof(contrast);
    if (::SystemParametersInfoW(SPI_GETHIGHCONTRAST, contrast.cbSize, &contrast, 0) && (contrast.dwFlags & HCF_HIGHCONTRASTON)) { return true; }
    SYSTEM_POWER_STATUS power {};
    if (::GetSystemPowerStatus(&power) && power.SystemStatusFlag == 1) { return true; } // The battery saver is on.
    DWORD clear = 1;
    DWORD size = sizeof(clear);
    const LSTATUS found = ::RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency",
                                         RRF_RT_REG_DWORD, nullptr, &clear, &size);
    if (found == ERROR_SUCCESS && !clear) { return true; }
#endif
    return wantsContrast(QGuiApplication::styleHints());
}

std::optional<bool> told;                                   // By a test.

} // namespace

double room(const Body& body)
{
    return std::ceil(body.blur + body.fall);
}

void paint(QPainter& painter, const QRectF& shape, double radius, const Body& body, const Below& below)
{
    if (shape.isEmpty()) { return; }
    // Its pixels are those of the screen, also where a logical one is not a whole number of them.
    const QTransform screen = painter.deviceTransform();
    const double scale = screen.m11();
    const double around = room(body);
    if (below)
    {
        const double reach = std::max(around, -body.bend);
        const QRect place = screen.mapRect(shape.adjusted(-reach, -reach, reach, reach)).toAlignedRect();
        QImage seen(place.size(), QImage::Format_ARGB32_Premultiplied);
        seen.setDevicePixelRatio(scale);                    // By this a picture tells how sharp it has to be.
        seen.fill(Qt::transparent);
        QPainter inner(&seen);
        inner.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        inner.setTransform(screen * QTransform::fromTranslate(-place.x(), -place.y()) * QTransform::fromScale(1 / scale, 1 / scale));
        below(inner);
        inner.end();
        const QImage image = render(place.size(), screen.mapRect(shape).translated(-place.topLeft()), radius, body, scale, seen);
        const OnScreen pixels(painter, screen);
        painter.drawImage(place.topLeft(), image);
        return;
    }

    // Kept as small as it can be: between its corners a larger one is the same all along, and one picture is that of every menu.
    const QRect whole = screen.mapRect(shape).toRect();
    const int edge = int(std::ceil(around * scale));
    const int end = int(std::ceil(std::max(std::min({ radius * scale, whole.width() / 2.0, whole.height() / 2.0 }), body.rim * scale))) + 1;
    const int wide = std::min(whole.width(), 2 * end + 2);
    const int tall = std::min(whole.height(), 2 * (end + int(std::ceil(body.fall * scale))) + 2); // Its shadow is not in the middle.
    const auto part = [](const QColor& colour) { return QString::number(colour.rgba(), 36); };
    const QString key = !body.isKept ? QString() : QStringLiteral("glass/%1/%2/%3/%4/").arg(wide).arg(tall).arg(radius * scale).arg(scale)
                      + QStringLiteral("%1/%2/%3/%4/%5/%6").arg(body.rim).arg(body.bend).arg(body.back).arg(body.glow).arg(body.fall).arg(body.blur)
                      + part(body.tint) + QLatin1Char('/') + part(body.light) + QLatin1Char('/') + part(body.dark) + QLatin1Char('/') + part(body.shadow)
                      + (body.trace.isValid() ? QLatin1Char('/') + part(body.trace) : QString()) + (body.rimTint.isValid() ? QLatin1String("/r") + part(body.rimTint) : QString());
    QPixmap kept;
    if (!body.isKept || !QPixmapCache::find(key, &kept))
    {
        kept = QPixmap::fromImage(render({ wide + 2 * edge, tall + 2 * edge }, QRectF(edge, edge, wide, tall), radius, body, scale, {}));
        if (body.isKept) { QPixmapCache::insert(key, kept); }
    }
    const OnScreen pixels(painter, screen);
    const std::array<Part, 3> rows = partsOf(whole.top(), whole.height(), tall, edge);
    for (const Part& column : partsOf(whole.left(), whole.width(), wide, edge))
    {
        for (const Part& row : rows)
        {
            if (column.fills <= 0 || row.fills <= 0) { continue; }
            painter.drawPixmap(QRect(column.to, row.to, column.fills, row.fills), kept, QRect(column.from, row.from, column.length, row.length));
        }
    }
}

void paintApart(QPainter& painter, const QRectF& area, const QString& key, const Below& draw)
{
    const QTransform screen = painter.deviceTransform();
    const QRect place = screen.mapRect(area).toAlignedRect();
    // Between two pixels of the screen it is another picture.
    const QPointF off = screen.map(area.topLeft()) - QPointF(place.topLeft());
    const QString whole = QStringLiteral("%1/%2/%3/%4/%5/%6").arg(key).arg(place.width()).arg(place.height()).arg(screen.m11()).arg(qRound(off.x() * 8)).arg(qRound(off.y() * 8));
    QPixmap kept;
    if (key.isEmpty() || !QPixmapCache::find(whole, &kept))
    {
        kept = QPixmap(place.size());
        kept.fill(Qt::transparent);
        QPainter inner(&kept);
        inner.setTransform(screen * QTransform::fromTranslate(-place.x(), -place.y()));
        draw(inner);
        inner.end();
        if (!key.isEmpty()) { QPixmapCache::insert(whole, kept); }
    }
    const OnScreen pixels(painter, screen);
    painter.drawPixmap(place.topLeft(), kept);
}

namespace
{

/** A damped spring: `stiff` in radians a second, and below 1 it passes its place by a trace before it rests. */
struct Spring
{
    double stiff;
    double damped;

    double fall() const { return stiff * damped; }
    double swing() const { return stiff * std::sqrt(1 - damped * damped); }
};
constexpr Spring InFront { 22, .8 };
constexpr Spring Behind { 15, .92 };

} // namespace

double Glide::Edge::now(double seconds) const
{
    const Spring& spring = leads ? InFront : Behind;
    const double swing = spring.swing();
    const double other = (speed + spring.fall() * away) / swing;
    return to + std::exp(-spring.fall() * seconds) * (away * std::cos(swing * seconds) + other * std::sin(swing * seconds));
}

double Glide::Edge::pace(double seconds) const
{
    const Spring& spring = leads ? InFront : Behind;
    const double swing = spring.swing();
    const double other = (speed + spring.fall() * away) / swing;
    return std::exp(-spring.fall() * seconds) * ((other * swing - spring.fall() * away) * std::cos(swing * seconds)
                                                 - (away * swing + spring.fall() * other) * std::sin(swing * seconds));
}

void Glide::start(const QRectF& from, const QRectF& to)
{
    m_left = { .to = from.left() };
    m_top = { .to = from.top() };
    m_right = { .to = from.right() };
    m_bottom = { .to = from.bottom() };
    m_size = from.size();
    send(to, to.center() - from.center());
}

void Glide::turn(double ms, const QRectF& to)
{
    const double seconds = ms / 1000;
    const QRectF seen = at(ms);
    const QSizeF usual = m_size + (m_to.size() - m_size) * done(ms);
    const bool wasUpright = m_upright;
    const bool forward = m_upright ? m_bottom.leads : m_right.leads;
    for (Edge* edge : { &m_left, &m_top, &m_right, &m_bottom }) { *edge = { .to = edge->now(seconds), .speed = edge->pace(seconds) }; }
    // The springs may be further apart than the drop is long, and at() measures from the one in front. If the other one is in
    // front now, that one belongs where it is seen.
    const QPointF way = to.center() - seen.center();
    if (((m_upright ? way.y() : way.x()) > 0) != forward)
    {
        Edge& front = m_upright ? (forward ? m_top : m_bottom) : (forward ? m_left : m_right);
        Edge& back = m_upright ? (forward ? m_bottom : m_top) : (forward ? m_right : m_left);
        const double place = m_upright ? (forward ? seen.top() : seen.bottom()) : (forward ? seen.left() : seen.right());
        back.to += place - front.to;
        front.to = place;
    }
    m_size = usual;
    send(to, way);
    if (m_upright != wasUpright) { m_size = seen.size(); }
}

/** The edges stand where they are, and have their speed. */
void Glide::send(const QRectF& to, const QPointF& way)
{
    m_to = to;
    m_far = std::hypot(to.center().x() - (m_left.to + m_right.to) / 2, to.center().y() - (m_top.to + m_bottom.to) / 2);
    m_upright = std::abs(way.y()) > std::abs(way.x());
    const auto pull = [](Edge& edge, double place, bool leads)
    {
        edge.away = edge.to - place;
        edge.to = place;
        edge.leads = leads;
    };
    pull(m_left, to.left(), way.x() < 0);
    pull(m_right, to.right(), way.x() > 0);
    pull(m_top, to.top(), way.y() < 0);
    pull(m_bottom, to.bottom(), way.y() > 0);
}

QRectF Glide::at(double ms) const
{
    constexpr double Most = 26;                             // It is a drop and not a rope, however far it goes.
    if (ms >= Ms) { return m_to; }
    const double seconds = std::max(ms, 0.0) / 1000;
    const QRectF drawn(QPointF(m_left.now(seconds), m_top.now(seconds)), QPointF(m_right.now(seconds), m_bottom.now(seconds)));
    const double share = done(ms);
    const QSizeF usual = m_size + (m_to.size() - m_size) * share;
    const double longer = m_upright ? drawn.height() - usual.height() : drawn.width() - usual.width();
    const double stretch = Most * std::tanh(longer / Most);
    // What it gains in length it loses in width.
    const QSizeF size = usual + (m_upright ? QSizeF(-stretch * .16, stretch) : QSizeF(stretch, -stretch * .16));
    // What is too long is taken from its end: in front it stays where the spring has it.
    const double back = (longer - stretch) / 2;
    QPointF centre = drawn.center();
    if (m_upright) { centre.ry() += m_bottom.leads ? back : -back; }
    else { centre.rx() += m_right.leads ? back : -back; }
    return { centre - QPointF(size.width() / 2, size.height() / 2), size };
}

double Glide::left(double ms) const
{
    if (ms >= Ms) { return 0; }
    const Edge& end = m_upright ? (m_top.leads ? m_bottom : m_top) : (m_left.leads ? m_right : m_left);
    return std::abs(end.now(std::max(ms, 0.0) / 1000) - end.to);
}

double Glide::done(double ms) const
{
    if (ms >= Ms || m_far <= 0) { return 1; }
    const double seconds = std::max(ms, 0.0) / 1000;
    const QPointF centre((m_left.now(seconds) + m_right.now(seconds)) / 2, (m_top.now(seconds) + m_bottom.now(seconds)) / 2);
    const QPointF still = m_to.center() - centre;
    return std::clamp(1 - std::hypot(still.x(), still.y()) / m_far, 0.0, 1.0);
}

bool isUnwanted()
{
    // Asked for while something is painted, so not each time.
    static bool plain = false;
    static QDeadlineTimer asked(0);
    if (!told && !asked.hasExpired()) { return plain; }
    const bool now = told ? *told : systemWantsPlain();
    asked.setRemainingTime(2000);
    if (std::exchange(plain, now) != now)
    {
        // What is not painted by chance would keep its old ground, and a window would be half glass.
        QMetaObject::invokeMethod(qApp, [] { for (QWidget* widget : QApplication::allWidgets()) { widget->update(); } }, Qt::QueuedConnection);
    }
    return plain;
}

void setUnwanted(std::optional<bool> unwanted)
{
    told = unwanted;
}

} // namespace hub::glass
