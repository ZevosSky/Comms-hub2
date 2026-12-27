/**
 * @file Icons.cpp
 * @brief Renders glyphs and app icons. Nothing is kept outside QPixmapCache, whose size Qt limits.
 */
#include "ui/Icons.h"

#include "ui/Format.h"
#include "ui/Windows.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QPixmapCache>
#include <QSvgRenderer>
#include <QVariant>

#include <algorithm>

namespace hub
{

namespace
{

constexpr qint64 MaximumPictureBytes = 4 * 1024 * 1024;
constexpr int MaximumPictureSide = 8192;

QByteArray glyphBody(Glyph glyph)
{
    switch (glyph)
    {
    case Glyph::None: break;
    case Glyph::Back: return R"(<path d="M15 18l-6-6 6-6"/>)";
    case Glyph::Forward: return R"(<path d="M9 18l6-6-6-6"/>)";
    case Glyph::Home: return R"(<path d="M4 11l8-7 8 7"/><path d="M6 9.5V20h4.5v-5.5h3V20H18V9.5"/>)";
    case Glyph::Reload: return R"(<path d="M20 12a8 8 0 1 1-2.34-5.66"/><path d="M20 4v5h-5"/>)";
    case Glyph::Search: return R"(<circle cx="11" cy="11" r="6.5"/><path d="M20 20l-4.2-4.2"/>)";
    case Glyph::Close: return R"(<path d="M6 6l12 12M18 6L6 18"/>)";
    case Glyph::Up: return R"(<path d="M6 15l6-6 6 6"/>)";
    case Glyph::Down: return R"(<path d="M6 9l6 6 6-6"/>)";
    case Glyph::Minus: return R"(<path d="M5 12h14"/>)";
    case Glyph::Expand: return R"(<path d="M4 9V4h5"/><path d="M20 15v5h-5"/><path d="M4 4l6 6"/><path d="M20 20l-6-6"/>)";
    case Glyph::Corner: return R"(<rect x="4" y="4" width="16" height="16" rx="3"/><path d="M13 17h4v-4"/>)";
    case Glyph::Plus: return R"(<path d="M12 5v14M5 12h14"/>)";
    case Glyph::Moon: return R"(<path d="M20 14.5A8 8 0 0 1 9.5 4a8 8 0 1 0 10.5 10.5z"/>)";
    case Glyph::Dock: return R"(<rect x="3" y="4" width="18" height="16" rx="3"/><path d="M9 4v16"/>)";
    case Glyph::Settings:
        return R"(<circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06)"
               R"(a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 )"
               R"(0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06A1.65 1.65 0 0 0 4.68 15a1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h)"
               R"(.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06A1.65 1.65 0 0 0 9 4.68)"
               R"(a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1)"
               R"( 2.83 2.83l-.06.06A1.65 1.65 0 0 0 19.4 9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z"/>)";
    case Glyph::Check: return R"(<path d="M5 12.5l4.5 4.5L19 7.5"/>)";
    case Glyph::Edit: return R"(<path d="M4 20l1-4.5L16 4.5l3.5 3.5L8.5 19z"/><path d="M13.5 7l3.5 3.5"/>)";
    case Glyph::External:
        return R"(<path d="M14 4h6v6"/><path d="M20 4l-8.5 8.5"/><path d="M18 14v4.5a1.5 1.5 0 0 1-1.5 1.5h-11A1.5 1.5 0 0 1 4 18.5v-11A1.5 1.5 0 0 1 5.5 6H10"/>)";
    case Glyph::Alert: return R"(<path d="M12 5v9"/><path d="M12 18.4v.1"/>)";
    case Glyph::Brand:
        return R"svg(<g transform="scale(0.375)" stroke-width="4"><path d="M20 32h10M30 12v40M30 12h8M30 25.33h8M30 38.67h8M30 52h8"/>)svg"
               R"(<g fill="COLOR" stroke="none"><circle cx="14" cy="32" r="6"/><circle cx="44" cy="12" r="5.5"/>)"
               R"(<circle cx="44" cy="25.33" r="5.5"/><circle cx="44" cy="38.67" r="5.5"/><circle cx="44" cy="52" r="5.5"/></g></g>)";
    }
    return {};
}

QByteArray glyphSvg(Glyph glyph, const QColor& color)
{
    QByteArray svg = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="COLOR" stroke-width="1.6" )"
                     R"(stroke-linecap="round" stroke-linejoin="round">)" + glyphBody(glyph) + "</svg>";
    return svg.replace("COLOR", color.name(QColor::HexRgb).toLatin1());
}

/** The rectangle that covers a square of `pixels` while keeping the source's proportions. */
QRectF coverRect(QSizeF source, int pixels)
{
    if (source.isEmpty()) { source = QSizeF(1, 1); }
    const QSizeF size = source.scaled(QSizeF(pixels, pixels), Qt::KeepAspectRatioByExpanding);
    return QRectF(QPointF((pixels - size.width()) / 2.0, (pixels - size.height()) / 2.0), size);
}

QImage renderSvg(const QByteArray& data, int pixels)
{
    QSvgRenderer renderer;
    renderer.setOptions(QtSvg::Tiny12FeaturesOnly);
    renderer.setAnimationEnabled(false);
    if (!renderer.load(data) || !renderer.isValid()) { return {}; }
    QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter, coverRect(renderer.viewBoxF().size(), pixels));
    return image;
}

QImage readRaster(const QString& path, int pixels)
{
    static const QList<QByteArray> known { "png", "jpeg", "jpg", "gif", "webp", "ico" };
    QImageReader reader(path);
    if (!known.contains(reader.format())) { return {}; } // By content, so a renamed PDF or TIFF is refused too.
    reader.setAutoTransform(true);
    const QSize source = reader.size();
    if (!source.isValid() || source.isEmpty() || source.width() > MaximumPictureSide || source.height() > MaximumPictureSide)
    {
        return {};
    }
    const QSize wanted = source.scaled(pixels, pixels, Qt::KeepAspectRatioByExpanding);
    if (wanted.width() < source.width()) { reader.setScaledSize(wanted); }
    const QImage decoded = reader.read();
    if (decoded.isNull()) { return {}; }
    QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(coverRect(decoded.size(), pixels), decoded);
    return image;
}

/** File names only: a stored icon can never point outside the icons folder. */
bool isPlainFileName(const QString& name)
{
    return !name.isEmpty() && name.size() <= 255 && !name.contains(u'/') && !name.contains(u'\\') && !name.contains(u':')
        && name != QLatin1String(".") && name != QLatin1String("..");
}

QImage loadServicePicture(const QString& icon, const QString& folder, int pixels)
{
    static const QString prefix = QStringLiteral("builtin:");
    if (icon.startsWith(prefix))
    {
        const QString key = icon.mid(prefix.size());
        if (!isPlainFileName(key)) { return {}; }
        QFile file(QStringLiteral(":/icons/%1.svg").arg(key));
        return file.open(QIODevice::ReadOnly) ? renderSvg(file.readAll(), pixels) : QImage();
    }
    if (folder.isEmpty() || !isPlainFileName(icon)) { return {}; }
    return loadPicture(QDir(folder).filePath(icon), pixels);
}

/** An own app that nobody gave a picture. Among the choices of the form there is no address yet, so the globe shows there. */
bool hasNoPicture(const Service& service)
{
    return !service.builtIn && service.icon == QLatin1String("builtin:globe") && !service.url.host().isEmpty();
}

/** 0 to 359, from the address, so that a new name keeps the colour. */
int tileHue(const Service& service)
{
    uint seed = 0;
    for (const QChar character : service.url.host() + service.url.path()) { seed = seed * 31 + character.unicode(); }
    return static_cast<int>(seed % 360);
}

/** What an app without a picture shows, or one whose picture is missing: the first letter on a colour of its own. */
QImage letterTile(const QString& name, int hue, int pixels)
{
    const QString line = format::singleLine(name);
    QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor::fromHsl(hue, 110, 90));
    QPainter painter(&image);
    QFont font = theme::current().font(Text::Body, true);
    font.setPixelSize(std::max(6, pixels / 2));
    painter.setFont(font);
    painter.setPen(Qt::white);
    const QString letter = line.isEmpty() ? QStringLiteral("?") : line.left(line.front().isHighSurrogate() ? 2 : 1).toUpper();
    painter.drawText(image.rect(), Qt::AlignCenter, letter);
    return image;
}

QImage rounded(const QImage& source, double share)
{
    if (share <= 0.0) { return source; }
    QImage image(source.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QBrush(source));
    const double radius = source.width() * share;
    painter.drawRoundedRect(QRectF(source.rect()), radius, radius);
    return image;
}

/** Towards grey: 1 keeps the colours, 0 leaves none. */
void fade(QImage& image, double saturation)
{
    const int kept = qRound(saturation * 256);
    for (int y = 0; y < image.height(); ++y)
    {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
        {
            const QRgb pixel = line[x];
            const int grey = qGray(pixel);
            const auto mix = [grey, kept](int channel) { return (channel * kept + grey * (256 - kept)) / 256; };
            line[x] = qRgba(mix(qRed(pixel)), mix(qGreen(pixel)), mix(qBlue(pixel)), qAlpha(pixel));
        }
    }
}

} // namespace

QString iconsFolder()
{
    return qApp->property("iconsFolder").toString();
}

QImage loadPicture(const QString& path, int pixels)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.size() <= 0 || info.size() > MaximumPictureBytes) { return {}; }
    if (info.suffix().compare(QLatin1String("svg"), Qt::CaseInsensitive) != 0) { return readRaster(path, pixels); }
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? renderSvg(file.read(MaximumPictureBytes), pixels) : QImage();
}

void drawGlyph(QPainter& painter, Glyph glyph, const QRectF& rect, const QColor& color)
{
    if (glyph == Glyph::None || rect.isEmpty()) { return; }
    const qreal ratio = painter.device() ? painter.device()->devicePixelRatio() : 1.0;
    const int pixels = std::max(1, qCeil(rect.width() * ratio));
    const QString key = QStringLiteral("hub:glyph:%1:%2:%3").arg(static_cast<int>(glyph)).arg(color.rgb()).arg(pixels);
    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap))
    {
        pixmap = QPixmap::fromImage(renderSvg(glyphSvg(glyph, color), pixels));
        QPixmapCache::insert(key, pixmap);
    }
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setOpacity(painter.opacity() * color.alphaF());
    painter.drawPixmap(rect, pixmap, QRectF(pixmap.rect()));
    painter.restore();
}

QPixmap servicePixmap(const Service& service, const QString& folder, int size, qreal devicePixelRatio, const IconLook& look)
{
    const int pixels = std::max(1, qRound(size * devicePixelRatio));
    const int hue = tileHue(service);
    // Name and colour are part of the key because they decide the letter tile of an app without a picture.
    const QString key = QStringLiteral("hub:app:%1:%2:%3:").arg(pixels).arg(qRound(look.radius * 1000)).arg(qRound(look.saturation * 1000))
        + QString::number(hue) + (hasNoPicture(service) ? QStringLiteral(":letter:") : QStringLiteral(":")) + service.icon + u'\n' + service.name;
    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap))
    {
        QImage image = hasNoPicture(service) ? QImage() : loadServicePicture(service.icon, folder, pixels);
        if (image.isNull()) { image = letterTile(service.name, hue, pixels); }
        image = rounded(image, look.radius);
        if (look.saturation < 1.0) { fade(image, look.saturation); }
        pixmap = QPixmap::fromImage(std::move(image));
        QPixmapCache::insert(key, pixmap);
    }
    pixmap.setDevicePixelRatio(devicePixelRatio);
    return pixmap;
}

void paintServiceIcon(QPainter& painter, const QRectF& rect, const Service& service, const IconLook& look, int size)
{
    if (rect.isEmpty()) { return; }
    const qreal ratio = painter.device() ? painter.device()->devicePixelRatio() : 1.0;
    const QPixmap picture = servicePixmap(service, iconsFolder(), size > 0 ? size : qRound(rect.width()), ratio, look);
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setOpacity(painter.opacity() * look.opacity);
    painter.drawPixmap(rect, picture, QRectF(picture.rect()));
    painter.restore();
}

QIcon serviceIcon(const Service& service, const QString& folder)
{
    // Only the sizes a tray, a task bar and a title bar ask for, so a QIcon someone keeps stays small. The same in every
    // theme: outside our windows an app should not change its picture.
    QIcon icon;
    for (const int size : { 16, 24, 32, 48, 64 }) { icon.addPixmap(servicePixmap(service, folder, size, 1.0, {})); }
    return icon;
}

} // namespace hub
