/**
 * @file Theme.h
 * @brief Colours, fonts and small painting helpers shared by the widgets.
 */
#pragma once

#include <QColor>
#include <QFont>
#include <QRectF>

class QPainter;
class QWidget;

namespace hub::theme
{

inline constexpr int RailWidth = 88;
inline constexpr int SidebarWidth = 320;
inline constexpr int TitleRowHeight = 44;
inline constexpr int NarrowWidth = 1000; ///< Below this the sidebar leaves a page too little room.

inline constexpr QColor Accent { 0x7d, 0xd3, 0xfc };
inline constexpr QColor AccentStrong { 0x0e, 0xa5, 0xe9 };
inline constexpr QColor AccentDeep { 0x25, 0x63, 0xeb };
inline constexpr QColor Bright { 0xf8, 0xfb, 0xff };
inline constexpr QColor Text { 0xe5, 0xee, 0xfc };
inline constexpr QColor TextSoft { 0xdc, 0xe7, 0xf8 };
inline constexpr QColor TextMuted { 0x9f, 0xb1, 0xca };
inline constexpr QColor TextFaint { 0x85, 0xa0, 0xbf };
inline constexpr QColor Danger { 0xe1, 0x1d, 0x48 };
inline constexpr QColor Ok { 0x86, 0xef, 0xac };
inline constexpr QColor Warn { 0xfc, 0xd3, 0x4d };
inline constexpr QColor Error { 0xfd, 0xa4, 0xaf };
inline constexpr QColor TitleRow { 0x08, 0x11, 0x1d };
inline constexpr QColor GradientTop { 0x08, 0x10, 0x1d };
inline constexpr QColor GradientBottom { 0x10, 0x18, 0x28 };
inline constexpr QColor RailBase { 0x05, 0x0b, 0x16 };
inline constexpr QColor Raised { 0x0f, 0x17, 0x2a };
inline constexpr QColor RaisedHover { 0x1e, 0x29, 0x3b };
inline constexpr QColor Line { 0x94, 0xa3, 0xb8 };

inline QColor withAlpha(QColor color, int alpha)
{
    return QColor(color.red(), color.green(), color.blue(), alpha);
}

/** The application font at `scale` times the body size. The body size follows the system within sane limits. */
QFont font(double scale = 1.0, QFont::Weight weight = QFont::Normal);

/** Fills and outlines a rounded rectangle on crisp pixel edges. An invalid colour skips that part. */
void paintPanel(QPainter& painter, const QRectF& rect, double radius, const QBrush& fill, const QColor& outline);
void paintFocusRing(QPainter& painter, const QRectF& rect, double radius);

/** Reads a short message out in a screen reader. Does nothing when none is running. */
void announce(QWidget* source, const QString& text, bool urgent);

} // namespace hub::theme
