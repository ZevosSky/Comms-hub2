/**
 * @file Icons.h
 * @brief The shell's own line icons and the apps' pictures, rendered on demand into Qt's bounded pixmap cache.
 */
#pragma once

#include "core/Types.h"
#include "ui/Theme.h"

#include <QColor>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <QRectF>

class QPainter;

namespace hub
{

/** Up and Down are angles: something goes on there. Previous and Next step by one: arrows in some themes. */
enum class Glyph { None, Back, Forward, Home, Reload, Search, Close, Up, Down, Previous, Next, Minus, Expand, Collapse, Corner, Plus, Moon, Dock,
                   Settings, Check, Edit, External, Hide, Show, Trash, Send, Sync, Download, Picture, Undo, Folder, Brand };

/** Its lines are as wide as the theme says. */
void drawGlyph(QPainter& painter, Glyph glyph, const QRectF& rect, const QColor& color);

/** An app's icon, `size` logical pixels square, in the shape and strength the look says. */
QPixmap servicePixmap(const Service& service, const QString& folder, int size, qreal devicePixelRatio, const IconLook& look);
/** The same from the usual folder, painted. `opacity` of the look is applied here, so it can change without a new picture.
 *  `size` is for an icon that grows or shrinks: the picture of that size is used on the whole way. */
void paintServiceIcon(QPainter& painter, const QRectF& rect, const Service& service, const IconLook& look, int size = 0);

/**
 * Decodes a picture to a `pixels` square, cropped to fill it. Null for anything that is not a small PNG, JPEG, GIF, WebP,
 * ICO or SVG. The picture is untrusted: its size is checked before decoding and an SVG cannot animate.
 */
QImage loadPicture(const QString& path, int pixels);

/** The folder with uploaded icons, which the app layer sets as the application property "iconsFolder". */
QString iconsFolder();

} // namespace hub
