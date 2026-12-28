/**
 * @file Glass.cpp
 * @brief See Glass.h.
 */
#include "ui/Glass.h"

#include <QDeadlineTimer>
#include <QEasingCurve>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPixmapCache>
#include <QStyleHints>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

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

struct Pixel
{
    float blue = 0, green = 0, red = 0, alpha = 0;          ///< 0 .. 255, premultiplied.

    void cover(const QColor& colour, float share)
    {
        const float a = colour.alphaF() * share;
        const float rest = 1 - a;
        blue = blue * rest + float(colour.blue()) * a;
        green = green * rest + float(colour.green()) * a;
        red = red * rest + float(colour.red()) * a;
        alpha = alpha * rest + 255 * a;
    }
};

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
        pixel.cover(body.tint, 1);
        return packed(pixel);
    };
    QColor gathered = body.trace;
    if (!gathered.isValid())
    {
        gathered = body.light;
        gathered.setAlphaF(float(gathered.alphaF() * body.glow));
    }
    const QRgb plain = flat(0);
    const bool tinted = body.tint.alpha() > 0;

    const int width = size.width();
    for (int row = 0; row < size.height(); ++row)
    {
        auto* const out = reinterpret_cast<QRgb*>(image.scanLine(row));
        const float y = float(row) + .5f - middleY;
        // In the middle nothing is bent. These pixels are most of them, and only copied.
        const float reach = std::fabs(y) <= insideY ? halfX - rim : std::fabs(y) <= halfY - rim ? insideX : 0.f;
        const int from = std::clamp(int(std::ceil(middleX - reach)), 0, width);
        const int to = reach > 0 ? std::clamp(int(std::floor(middleX + reach)), from, width) : from;
        if (seen.isNull()) { std::fill(out + from, out + to, plain); }
        else
        {
            const auto* const in = reinterpret_cast<const QRgb*>(seen.constScanLine(row));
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
            const float x = float(column) + .5f - middleX;
            const float distance = apart(x, y);
            const float inside = std::clamp(.5f - distance, 0.f, 1.f);
            Pixel pixel;
            if (inside < 1)
            {
                const float shade = std::clamp(.5f - apart(x, y - fall) / (2 * blur), 0.f, 1.f);
                if (shade <= 0 && inside <= 0)
                {
                    out[column] = 0;
                    continue;
                }
                pixel.cover(body.shadow, shade * shade * (3 - 2 * shade));
            }
            if (inside > 0)
            {
                // The way to the nearest edge. Where two straight sides meet it changes softly, or the light would show a crease.
                const float overX = std::fabs(x) - insideX;
                const float overY = std::fabs(y) - insideY;
                const bool corners = overX > .01f || overY > .01f;
                const float dx = corners ? std::max(overX, 0.f) + .001f : overX > overY ? 1.f : 0.f;
                const float dy = corners ? std::max(overY, 0.f) + .001f : overX > overY ? 0.f : 1.f;
                const float length = std::sqrt(dx * dx + dy * dy);
                const float towardsX = std::copysign(dx / length, x);
                const float towardsY = std::copysign(dy / length, y);

                const float depth = std::max(-distance, 0.f);
                const float part = std::min(depth / rim, 1.f);
                Pixel glass;
                if (!seen.isNull())
                {
                    const float at = part * Steps;
                    const int step = int(at);
                    const float by = shifts[step] + (shifts[step + 1] - shifts[step]) * (at - float(step));
                    glass = sample(seen, float(column) + .5f - towardsX * by, float(row) + .5f - towardsY * by);
                }
                glass.cover(body.tint, 1);
                const float curved = (1 - part) * (1 - part);
                const float facing = towardsX * LightX + towardsY * LightY;
                const float lit = std::max(facing, 0.f);
                const float away = std::max(-facing, 0.f);
                // As in a drop of water: what comes in at the lit side gathers at the other one.
                glass.cover(body.dark, curved * lit);
                glass.cover(gathered, curved * away);
                const float edge = std::max(1 - depth / line, 0.f);
                glass.cover(body.light, std::min(1.f, edge * 1.4f) * std::min(1.f, .14f + lit * lit + float(body.back) * away * away));
                const float rest = 1 - inside;
                pixel = { pixel.blue * rest + glass.blue * inside, pixel.green * rest + glass.green * inside, pixel.red * rest + glass.red * inside, pixel.alpha * rest + glass.alpha * inside };
            }
            out[column] = packed(pixel);
        }
    }
    return image;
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
        const QRect place = screen.mapRect(shape.adjusted(-around, -around, around, around)).toAlignedRect();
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

    // Kept as narrow as it can be: between its two ends a wider one is the same all along.
    const QRect whole = screen.mapRect(shape).toRect();
    const int edge = int(std::ceil(around * scale));
    const int end = int(std::ceil(std::max(std::min({ radius * scale, whole.width() / 2.0, whole.height() / 2.0 }), body.rim * scale))) + 1;
    const int wide = std::min(whole.width(), 2 * end + 2);
    const auto part = [](const QColor& colour) { return QString::number(colour.rgba(), 36); };
    const QString key = QStringLiteral("glass/%1/%2/%3/%4/").arg(wide).arg(whole.height()).arg(radius * scale).arg(scale)
                      + QStringLiteral("%1/%2/%3/%4/%5/%6").arg(body.rim).arg(body.bend).arg(body.back).arg(body.glow).arg(body.fall).arg(body.blur)
                      + part(body.tint) + QLatin1Char('/') + part(body.light) + QLatin1Char('/') + part(body.dark) + QLatin1Char('/') + part(body.shadow)
                      + (body.trace.isValid() ? QLatin1Char('/') + part(body.trace) : QString());
    QPixmap kept;
    if (!QPixmapCache::find(key, &kept))
    {
        kept = QPixmap::fromImage(render({ wide + 2 * edge, whole.height() + 2 * edge }, QRectF(edge, edge, wide, whole.height()), radius, body, scale, {}));
        QPixmapCache::insert(key, kept);
    }
    const OnScreen pixels(painter, screen);
    const int left = whole.left() - edge;
    const int top = whole.top() - edge;
    if (wide == whole.width())
    {
        painter.drawPixmap(left, top, kept);
        return;
    }
    const int half = kept.width() / 2;
    const int rest = kept.width() - half;
    const int right = whole.right() + 1 + edge - rest;
    painter.drawPixmap(left, top, kept, 0, 0, half, kept.height());
    painter.drawPixmap(QRect(left + half, top, right - left - half, kept.height()), kept, QRect(half, 0, 1, kept.height()));
    painter.drawPixmap(right, top, kept, half, 0, rest, kept.height());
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

QRectF glide(const QRectF& from, const QRectF& to, double way)
{
    if (way <= 0) { return from; }
    if (way >= 1) { return to; }
    constexpr double There = .78;                           // Of the way; in what is left it comes to rest.
    constexpr double Most = 20;                             // It is a drop and not a rope, however far it goes.
    const double moved = QEasingCurve(QEasingCurve::InOutCubic).valueForProgress(std::min(way / There, 1.0));
    const double apart = std::hypot(to.center().x() - from.center().x(), to.center().y() - from.center().y());
    const double most = std::min(Most, apart * .4);
    const double stretch = way < There ? most * std::pow(std::sin(std::numbers::pi * way / There), 2)
                                       : -most * .08 * std::sin(std::numbers::pi * (way - There) / (1 - There));
    const auto between = [moved](double a, double b) { return a + (b - a) * moved; };
    QSizeF size(between(from.width(), to.width()), between(from.height(), to.height()));
    // What it gains in length it loses in width.
    const bool upright = std::abs(to.center().y() - from.center().y()) > std::abs(to.center().x() - from.center().x());
    size += upright ? QSizeF(-stretch * .22, stretch) : QSizeF(stretch, -stretch * .22);
    const QPointF centre(between(from.center().x(), to.center().x()), between(from.center().y(), to.center().y()));
    return { centre - QPointF(size.width() / 2, size.height() / 2), size };
}

bool isUnwanted()
{
    if (told) { return *told; }
    // Asked for while something is painted, so not each time.
    static bool plain = false;
    static QDeadlineTimer asked(0);
    if (asked.hasExpired())
    {
        plain = systemWantsPlain();
        asked.setRemainingTime(2000);
    }
    return plain;
}

void setUnwanted(std::optional<bool> unwanted)
{
    told = unwanted;
}

} // namespace hub::glass
