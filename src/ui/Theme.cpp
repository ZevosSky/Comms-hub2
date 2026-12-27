/**
 * @file Theme.cpp
 * @brief The application palette, font and style sheet, and shared painting helpers.
 */
#include "ui/Theme.h"

#include "ui/Windows.h"

#include <QAccessible>
#include <QApplication>
#include <QBrush>
#include <QFontInfo>
#include <QPainter>
#include <QPalette>
#include <QStyleFactory>

#include <algorithm>

namespace hub
{

namespace theme
{

QFont font(double scale, QFont::Weight weight)
{
    QFont result = QApplication::font();
    const int body = std::clamp(QFontInfo(result).pixelSize(), 14, 18);
    result.setPixelSize(std::max(10, qRound(body * scale)));
    result.setWeight(weight);
    return result;
}

void paintPanel(QPainter& painter, const QRectF& rect, double radius, const QBrush& fill, const QColor& outline)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(fill);
    if (outline.isValid() && outline.alpha() > 0)
    {
        painter.setPen(QPen(outline, 1.0));
        painter.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    }
    else
    {
        painter.setPen(Qt::NoPen);
        painter.drawRoundedRect(rect, radius, radius);
    }
    painter.restore();
}

void paintFocusRing(QPainter& painter, const QRectF& rect, double radius)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(Accent, 2.0));
    painter.drawRoundedRect(rect.adjusted(1.0, 1.0, -1.0, -1.0), radius, radius);
    painter.restore();
}

void announce(QWidget* source, const QString& text, bool urgent)
{
    if (!QAccessible::isActive() || text.isEmpty()) { return; }
    QAccessibleAnnouncementEvent event(source, text);
    event.setPoliteness(urgent ? QAccessible::AnnouncementPoliteness::Assertive
                               : QAccessible::AnnouncementPoliteness::Polite);
    QAccessible::updateAccessibility(&event);
}

} // namespace theme

namespace
{

QPalette hubPalette()
{
    QPalette palette;
    const auto set = [&palette](QPalette::ColorRole role, const QColor& normal, const QColor& disabled)
    {
        palette.setColor(QPalette::Active, role, normal);
        palette.setColor(QPalette::Inactive, role, normal);
        palette.setColor(QPalette::Disabled, role, disabled);
    };
    const QColor dimmed(0x64, 0x74, 0x8b);
    set(QPalette::Window, theme::Raised, theme::Raised);
    set(QPalette::WindowText, theme::Text, dimmed);
    set(QPalette::Base, QColor(0x0b, 0x14, 0x24), QColor(0x0b, 0x14, 0x24));
    set(QPalette::AlternateBase, theme::RaisedHover, theme::RaisedHover);
    set(QPalette::Text, theme::Bright, dimmed);
    set(QPalette::PlaceholderText, QColor(0x71, 0x84, 0x9e), dimmed);
    set(QPalette::Button, theme::RaisedHover, theme::Raised);
    set(QPalette::ButtonText, theme::Text, dimmed);
    set(QPalette::BrightText, Qt::white, dimmed);
    set(QPalette::ToolTipBase, QColor(0x13, 0x20, 0x35), QColor(0x13, 0x20, 0x35));
    set(QPalette::ToolTipText, theme::Text, theme::Text);
    set(QPalette::Highlight, QColor(0x02, 0x84, 0xc7), theme::RaisedHover);
    set(QPalette::HighlightedText, Qt::white, dimmed);
    set(QPalette::Link, theme::Accent, dimmed);
    set(QPalette::Light, QColor(0x33, 0x41, 0x55), theme::RaisedHover);
    set(QPalette::Midlight, QColor(0x28, 0x35, 0x49), theme::RaisedHover);
    set(QPalette::Mid, QColor(0x17, 0x21, 0x35), theme::Raised);
    set(QPalette::Dark, QColor(0x0a, 0x11, 0x20), theme::Raised);
    set(QPalette::Shadow, QColor(0x02, 0x06, 0x12), QColor(0x02, 0x06, 0x12));
    set(QPalette::Accent, theme::AccentStrong, dimmed);
    return palette;
}

QString hubStyleSheet()
{
    return QStringLiteral(R"(
QToolTip { background: #132035; color: #e5eefc; border: 1px solid #33455f; padding: 5px 8px; }

QMenu { background: #0f1a2d; color: #e5eefc; border: 1px solid #2b3a52; padding: 6px; }
QMenu::item { padding: 7px 26px 7px 30px; border-radius: 7px; background: transparent; }
QMenu::item:selected { background: #1c3a57; }
QMenu::item:disabled { color: #64748b; }
QMenu::separator { height: 1px; margin: 6px 8px; background: #24324a; }
QMenu::indicator { left: 9px; width: 14px; height: 14px; }

QLineEdit, QSpinBox { padding: 8px 12px; border: 1px solid #2b3a52; border-radius: 10px;
    background: #0b1424; color: #f8fbff; selection-background-color: #0284c7; }
QSpinBox { padding: 5px 10px; }
QLineEdit:focus, QSpinBox:focus { border-color: #7dd3fc; }
QLineEdit[problem="error"] { border-color: #f43f5e; }
QLineEdit[problem="warning"] { border-color: #f59e0b; }
QLineEdit[findBar="true"] { padding: 4px 10px; border-radius: 8px; }
QLineEdit[findBar="true"][problem="error"] { background: #3a1722; }

QPushButton[variant] { padding: 7px 10px; border-radius: 11px; border: 1px solid #2b3a52;
    background: #1a2538; color: #d8e4f5; }
QPushButton[variant]:hover { background: #27354b; border-color: #475a76; }
QPushButton[variant]:pressed { background: #202d42; }
QPushButton[variant]:disabled { background: #141d2d; border-color: #1f2b3f; color: #64748b; }
QPushButton[variant]:focus { border-color: #7dd3fc; }
QPushButton[variant="primary"] { padding: 9px 18px; border: 1px solid #1e8fe0; color: white; font-weight: 600;
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #0284c7, stop:1 #2563eb); }
QPushButton[variant="primary"]:hover { background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #0369a1, stop:1 #1d4ed8); }
QPushButton[variant="primary"]:disabled { background: #1b3047; border-color: #1f3a57; color: #7f94ad; }
QPushButton[variant="primary"]:focus { border-color: white; }
QPushButton[variant="secondary"], QPushButton[variant="compact"] { background: #0d2a40; border-color: #1f5273; color: #c7ecff; }
QPushButton[variant="secondary"]:hover, QPushButton[variant="compact"]:hover { background: #123a57; border-color: #3b7ea6; }
QPushButton[variant="compact"] { padding: 5px 10px; border-radius: 9px; }
QPushButton[variant="message"] { padding: 0px 8px; border-radius: 9px; }
QPushButton[variant="zoom"] { padding: 0; border-radius: 8px; color: #f8fbff; }
QPushButton[variant="zoom"]:disabled { color: #9fb1ca; }
QPushButton[variant="secondary"]:disabled, QPushButton[variant="compact"]:disabled { background: #101c2c; border-color: #1c2c40; color: #64748b; }
QPushButton[variant="danger"] { background: #2b1524; border-color: #6b2338; color: #fecdd3; }
QPushButton[variant="danger"]:hover { background: #3d1a2c; border-color: #a52f4c; }
QPushButton[variant="link"] { padding: 6px 4px; border: 1px solid transparent; background: transparent; color: #7dd3fc;
    text-decoration: underline; }
QPushButton[variant="link"]:hover { color: #bae6fd; }
QPushButton[variant="secondary"]:focus, QPushButton[variant="compact"]:focus, QPushButton[variant="danger"]:focus,
QPushButton[variant="link"]:focus { border-color: #7dd3fc; }

QComboBox QAbstractItemView { background: #0f1a2d; color: #e5eefc; border: 1px solid #2b3a52; padding: 4px;
    selection-background-color: #1c3a57; selection-color: #f8fbff; outline: 0; }

QScrollArea, QScrollArea > QWidget#qt_scrollarea_viewport { background: transparent; border: 0; }
QScrollBar:vertical { width: 10px; margin: 0; background: transparent; }
QScrollBar::handle:vertical { min-height: 32px; margin: 2px; border-radius: 3px; background: #2b3a52; }
QScrollBar::handle:vertical:hover { background: #475a76; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QScrollBar[thin="true"]:vertical { width: 6px; }
QScrollBar[thin="true"]::handle:vertical { margin: 1px; border-radius: 2px; }
)");
}

} // namespace

void applyTheme()
{
    // One style everywhere: native Windows and GTK styles do not follow a dark palette consistently.
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QApplication::setPalette(hubPalette());
    QFont base = QApplication::font();
#ifdef Q_OS_WIN
    base.setFamilies({ QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI") });
#endif
    QApplication::setFont(base);
    QApplication::setFont(theme::font());
    qApp->setStyleSheet(hubStyleSheet());
}

} // namespace hub
