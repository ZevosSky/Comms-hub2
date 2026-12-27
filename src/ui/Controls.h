/**
 * @file Controls.h
 * @brief Small reusable widgets: icon buttons, switches, zoom, elided text, cards and setting rows.
 *
 * Buttons take keyboard focus with Tab but not with the mouse, so clicking the shell never steals focus from the page
 * and a focus ring always means "keyboard". Every setter compares first: calling it with the same value costs nothing.
 */
#pragma once

#include "ui/Icons.h"
#include "ui/Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QWidget>

namespace hub
{

/** A plain-text label. Never interprets markup, whatever the text holds. */
QLabel* makeLabel(const QString& text, double scale, const QColor& color, QWidget* parent, QFont::Weight weight = QFont::Normal);
/** The small, spaced capitals above a section. */
QLabel* makeEyebrow(const QString& text, const QColor& color, QWidget* parent);
/** A push button styled by the application style sheet: primary, secondary, ghost, danger, compact or link. */
QPushButton* makeButton(const QString& text, const char* variant, QWidget* parent);
/** Sets a dynamic property used by the style sheet, repolishing only when it changed. */
void setStyleProperty(QWidget* widget, const char* name, const QString& value);
void setColor(QLabel* label, const QColor& color);
void paintBadge(QPainter& painter, const QRectF& rect, const QString& text, bool alerts, const QColor& outline);
QSizeF badgeSize(const QString& text);

/** A square, flat button that shows one glyph. */
class IconButton : public QPushButton
{
    Q_OBJECT

public:
    enum class Look { Flat, Outlined, Tile, TileAdd };

    IconButton(Glyph glyph, const QString& accessibleName, const QString& toolTip, QSize size, QWidget* parent, Look look = Look::Flat);

    void setHighlighted(bool highlighted);
    void setTexts(const QString& accessibleName, const QString& toolTip);

    QSize sizeHint() const override { return m_size; }
    QSize minimumSizeHint() const override { return m_size; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Glyph m_glyph;
    Look m_look;
    QSize m_size;
    bool m_highlighted = false;
};

/** An on/off switch. A check box underneath, so screen readers announce it as one. */
class Switch : public QCheckBox
{
    Q_OBJECT

public:
    explicit Switch(const QString& accessibleName, QWidget* parent);
    QSize sizeHint() const override { return { 38, 22 }; }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent* event) override;
    bool hitButton(const QPoint& position) const override { return rect().contains(position); }
};

/** A check box with its text; Qt's own box is nearly invisible on a dark window. */
class CheckBox : public QCheckBox
{
    Q_OBJECT

public:
    CheckBox(const QString& text, QWidget* parent);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent* event) override;
    bool hitButton(const QPoint& position) const override { return rect().contains(position); }
};

/** Scrolls a column of icons, which stays centred while the thin scroll bar shows. */
class IconScroller : public QScrollArea
{
    Q_OBJECT

public:
    /** Takes ownership of `content`, as QScrollArea::setWidget does. */
    IconScroller(QWidget* content, QWidget* parent);
    void reveal(const QRect& area); ///< In the content's coordinates.
};

/** A drop-down that matches the dark theme and never changes by accident while the panel around it scrolls. */
class Select : public QComboBox
{
    Q_OBJECT

public:
    explicit Select(QWidget* parent);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
};

/** One line of plain text, cut with an ellipsis when it does not fit. The full text is the tooltip only when cut. */
class ElidedLabel : public QWidget
{
    Q_OBJECT

public:
    ElidedLabel(double scale, const QColor& color, QWidget* parent, QFont::Weight weight = QFont::Normal);

    void setText(const QString& text);
    void setColor(const QColor& color);
    QString text() const { return m_text; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_text;
    QColor m_color;
};

/** An app's icon at a fixed size. Draws from the shared pixmap cache and keeps no picture itself. */
class ServicePicture : public QWidget
{
    Q_OBJECT

public:
    ServicePicture(int side, QWidget* parent);
    void setService(const Service& service, bool dimmed);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Service m_service;
    bool m_dimmed = false;
};

/** Zoom out, percentage (resets), zoom in. */
class ZoomControl : public QWidget
{
    Q_OBJECT

public:
    explicit ZoomControl(QWidget* parent);
    void setZoom(double factor);
    double zoom() const { return m_factor; }

signals:
    void zoomRequested(double factor);

private:
    void refresh();

    double m_factor = 1.0;
    QPushButton* m_out;   // Children, owned by Qt's parent link.
    QPushButton* m_reset;
    QPushButton* m_in;
};

/** A rounded, tinted box. */
class Card : public QWidget
{
    Q_OBJECT

public:
    Card(QBrush fill, const QColor& outline, double radius, QWidget* parent);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QBrush m_fill;
    QColor m_outline;
    double m_radius;
};

/** A setting: label and hint on the left, a control on the right. */
class SettingRow : public QWidget
{
    Q_OBJECT

public:
    SettingRow(const QString& label, const QString& hint, QWidget* parent);
    void setControl(QWidget* control);       ///< Takes it into this row's layout and links it to the label.
    void setHint(const QString& hint);

private:
    QLabel* m_label; // Children, owned by Qt's parent link.
    QLabel* m_hint;
};

} // namespace hub
