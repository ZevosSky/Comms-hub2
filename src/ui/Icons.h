/**
 * @file Icons.h
 * @brief The shell's own line icons and the apps' pictures, rendered on demand into Qt's bounded pixmap cache.
 */
#pragma once

#include "core/Types.h"

#include <QColor>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <QRectF>

class QPainter;

namespace hub
{

enum class Glyph { None, Back, Forward, Home, Reload, Search, Close, Up, Down, Minimize, Expand, Corner, Plus, Moon, Dock,
                   Settings, Check, Brand };

void drawGlyph(QPainter& painter, Glyph glyph, const QRectF& rect, const QColor& color);

/** The same drawing as an icon for buttons that also have a text. */
QIcon glyphIcon(Glyph glyph, const QColor& color);

/** An app's icon, `size` logical pixels square with rounded corners. Dimmed: faded and grey, for apps that are asleep. */
QPixmap servicePixmap(const Service& service, const QString& folder, int size, qreal devicePixelRatio, bool dimmed);

/**
 * Decodes a picture to a `pixels` square, cropped to fill it. Null for anything that is not a small PNG, JPEG, GIF, WebP,
 * ICO or SVG. The picture is untrusted: its size is checked before decoding and an SVG cannot animate.
 */
QImage loadPicture(const QString& path, int pixels);

/** The folder with uploaded icons, which the app layer sets as the application property "iconsFolder". */
QString iconsFolder();

} // namespace hub
