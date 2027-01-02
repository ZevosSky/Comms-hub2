/**
 * @file Icons.cpp
 * @brief Renders glyphs and app icons. Nothing is kept outside QPixmapCache, whose size Qt limits.
 */
#include "ui/Icons.h"

#include "core/Catalog.h"
#include "ui/Format.h"
#include "ui/Windows.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QPixmapCache>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QVariant>

#include <algorithm>

namespace hub
{

namespace
{

constexpr qint64 MaximumPictureBytes = 4 * 1024 * 1024;
constexpr int MaximumPictureSide = 8192;
constexpr int PlateMinimum = 18;                            // In a smaller picture no letter could be read.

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
    case Glyph::Previous: return R"(<path d="M12 19.5V5M6 11l6-6 6 6"/>)";
    case Glyph::Next: return R"(<path d="M12 4.5V19M6 13l6 6 6-6"/>)";
    case Glyph::Down: return R"(<path d="M6 9l6 6 6-6"/>)";
    case Glyph::Minus: return R"(<path d="M5 12h14"/>)";
    case Glyph::Expand: return R"(<path d="M4 9V4h5"/><path d="M20 15v5h-5"/><path d="M4 4l6 6"/><path d="M20 20l-6-6"/>)";
    case Glyph::Collapse: return R"(<path d="M20 4l-6.5 6.5M13.5 5.5v5h5M4 20l6.5-6.5M10.5 18.5v-5h-5"/>)";
    case Glyph::Corner: return R"(<rect x="4" y="4" width="16" height="16" rx="3"/><path d="M13 17h4v-4"/>)";
    case Glyph::Plus: return R"(<path d="M12 5v14M5 12h14"/>)";
    case Glyph::Moon: return R"(<path d="M20 14.5A8 8 0 0 1 9.5 4a8 8 0 1 0 10.5 10.5z"/>)";
    case Glyph::Dock: return R"(<rect x="3.5" y="4.5" width="17" height="15" rx="2.5"/><path d="M9.5 4.5v15"/>)";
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
    case Glyph::Hide:
        return R"(<path d="M9.9 5.4A9.6 9.6 0 0 1 12 5.2c4.6 0 8 3.6 9.3 6.8a12 12 0 0 1-2.6 3.8"/>)"
               R"(<path d="M6.3 7.2A12.3 12.3 0 0 0 2.7 12c1.3 3.2 4.7 6.8 9.3 6.8a9.5 9.5 0 0 0 4.7-1.2"/><path d="M4 4l16 16"/>)";
    case Glyph::Show:
        return R"(<path d="M2.7 12C4 8.8 7.4 5.2 12 5.2s8 3.6 9.3 6.8c-1.3 3.2-4.7 6.8-9.3 6.8S4 15.2 2.7 12z"/><circle cx="12" cy="12" r="2.9"/>)";
    case Glyph::Trash: return R"(<path d="M4.5 7h15M9.5 7V4.5h5V7M6.5 7l1 13h9l1-13"/>)";
    case Glyph::Send: return R"(<path d="M20.5 3.5L3.5 10.3l6.7 3.5 3.5 6.7zM20.5 3.5L10.2 13.8"/>)";
    case Glyph::Sync:
        return R"(<path d="M4.3 10.5A8 8 0 0 1 18.7 7.7M19.7 13.5A8 8 0 0 1 5.3 16.3"/><path d="M19.2 3.7v4.3h-4.3M4.8 20.3V16h4.3"/>)";
    case Glyph::Download: return R"(<path d="M12 4v11M7 10.5l5 5 5-5M5 20h14"/>)";
    case Glyph::Picture:
        return R"(<rect x="3.5" y="5" width="17" height="14" rx="2.5"/><path d="M4 16l4.5-4 4 3.5 3-2.5 4.5 4"/><circle cx="15.5" cy="9.3" r="1.2"/>)";
    case Glyph::Undo: return R"(<path d="M9 5L4.5 9.5 9 14M4.5 9.5H14a5 5 0 0 1 0 10H9.5"/>)";
    case Glyph::Folder: return R"(<path d="M3.5 7.5a2 2 0 0 1 2-2h4l2.5 3h6.5a2 2 0 0 1 2 2v6.5a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2z"/>)";
    case Glyph::Brand:
        return R"svg(<g transform="scale(0.375)" stroke-width="4"><path d="M20 32h10M30 12v40M30 12h8M30 25.33h8M30 38.67h8M30 52h8"/>)svg"
               R"(<g fill="COLOR" stroke="none"><circle cx="14" cy="32" r="6"/><circle cx="44" cy="12" r="5.5"/>)"
               R"(<circle cx="44" cy="25.33" r="5.5"/><circle cx="44" cy="38.67" r="5.5"/><circle cx="44" cy="52" r="5.5"/></g></g>)";
    }
    return {};
}

/** `line` is in units of the drawing, 24 to a side. */
QByteArray glyphSvg(Glyph glyph, const QColor& color, double line)
{
    QByteArray svg = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="COLOR" stroke-width="WIDTH" )"
                     R"(stroke-linecap="round" stroke-linejoin="round">)" + glyphBody(glyph) + "</svg>";
    return svg.replace("COLOR", color.name(QColor::HexRgb).toLatin1()).replace("WIDTH", QByteArray::number(line, 'f', 3));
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

/**
 * The picture an app shows. An own app that nobody gave one has that of the ready-made app at its address, or none: empty,
 * and it shows a letter. Without an address, as in the form before one is typed, the globe is a picture like any other.
 */
QString pictureOf(const Service& service)
{
    static const QString globe = QStringLiteral("builtin:globe");
    if (service.builtIn || service.icon != globe || service.url.host().isEmpty()) { return service.icon; }
    const catalog::App* app = catalog::forAddress(service.url);
    // One that can be chosen in the form was not chosen: the letter tells a second Gmail from the first.
    return app && !catalog::isChoice(*app) ? QStringLiteral("builtin:") + app->key : QString();
}

/**
 * What tells a second account from the first, which has the same picture: of what its name adds to the provider's, the
 * first letter or the number. "Yahoo Mail 2" has "2", "Yahoo work" has "W", and "Yahoo" has nothing.
 */
QString markOf(const Service& service, const QString& shown)
{
    const catalog::App* const app = service.builtIn ? nullptr : catalog::forAddress(service.url);
    if (!app || shown != QStringLiteral("builtin:") + app->key) { return {}; }
    static const QRegularExpression between(QStringLiteral("[^\\p{L}\\p{N}]+"));
    const auto split = [](const QString& text) { return text.toCaseFolded().split(between, Qt::SkipEmptyParts); };
    QStringList known { QStringLiteral("mail"), QStringLiteral("email"), QStringLiteral("e"), QStringLiteral("www") };
    known += split(app->name) + split(service.url.host());
    for (const QStringView word : app->words) { known += split(word.toString()); }
    for (const QString& word : split(format::singleLine(service.name)))
    {
        if (known.contains(word)) { continue; }
        if (word.front().isDigit()) { return word.left(2); }
        return word.left(word.front().isHighSurrogate() ? 2 : 1).toUpper().left(2);
    }
    return {};
}

/** At the lower left: a count stands at the upper right, and a failure below it. A gap parts it from the picture. */
void plate(QImage& image, const QString& mark)
{
    const double side = image.width() * 0.46;
    const double gap = std::max(1.0, image.width() / 20.0);
    const QRectF place(0, image.height() - side, side, side);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setCompositionMode(QPainter::CompositionMode_Clear);
    painter.drawRoundedRect(place.adjusted(-gap, -gap, gap, gap), side * .34 + gap, side * .34 + gap);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setBrush(QColor(0x3a, 0x3d, 0x45));
    painter.drawRoundedRect(place, side * .34, side * .34);
    QFont font = theme::current().font(Text::Body, true);
    font.setPixelSize(std::max(5, qRound(side * (mark.size() > 1 ? .62 : .78))));
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(place, Qt::AlignCenter, mark);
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
    if (!theme::measures().arrows) { glyph = glyph == Glyph::Previous ? Glyph::Up : glyph == Glyph::Next ? Glyph::Down : glyph; }
    const qreal ratio = painter.device() ? painter.device()->devicePixelRatio() : 1.0;
    const int pixels = std::max(1, qCeil(rect.width() * ratio));
    const double width = theme::measures().glyphLine;
    const double line = width > 0.0 ? width * 24.0 / rect.width() : 1.6;
    const QString key = QStringLiteral("hub:glyph:%1:%2:%3:%4").arg(static_cast<int>(glyph)).arg(color.rgb()).arg(pixels).arg(qRound(line * 1000));
    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap))
    {
        pixmap = QPixmap::fromImage(renderSvg(glyphSvg(glyph, color, line), pixels));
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
    const QString shown = pictureOf(service);
    // Name and colour are part of the key because they decide the letter tile of an app without a picture.
    const QString key = QStringLiteral("hub:app:%1:%2:%3:").arg(pixels).arg(qRound(look.radius * 1000)).arg(qRound(look.saturation * 1000))
        + QString::number(hue) + u':' + shown + u'\n' + service.name;
    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap))
    {
        QImage image = loadServicePicture(shown, folder, pixels);
        if (image.isNull()) { image = letterTile(service.name, hue, pixels); }
        image = rounded(image, look.radius);
        if (const QString mark = pixels >= PlateMinimum ? markOf(service, shown) : QString(); !mark.isEmpty()) { plate(image, mark); }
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
