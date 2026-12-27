/**
 * @file Controls.cpp
 * @brief Small reusable widgets, painted only when something changed.
 */
#include "ui/Controls.h"

#include "ui/Format.h"

#include <QBoxLayout>
#include <QEvent>
#include <QHelpEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <utility>

namespace hub
{

QLabel* makeLabel(const QString& text, double scale, const QColor& color, QWidget* parent, QFont::Weight weight)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setFont(theme::font(scale, weight));
    label->setText(text);
    setColor(label, color);
    return label;
}

QLabel* makeEyebrow(const QString& text, const QColor& color, QWidget* parent)
{
    QLabel* label = makeLabel(text.toUpper(), 0.76, color, parent, QFont::DemiBold);
    QFont font = label->font();
    font.setLetterSpacing(QFont::AbsoluteSpacing, 1.8);
    label->setFont(font);
    return label;
}

QPushButton* makeButton(const QString& text, const char* variant, QWidget* parent)
{
    auto* button = new QPushButton(format::menuText(text), parent);
    button->setProperty("variant", QString::fromLatin1(variant));
    button->setFocusPolicy(Qt::TabFocus);
    button->setCursor(Qt::PointingHandCursor);
    button->setAutoDefault(true); // Enter presses it, not only Space.
    button->setFont(theme::font(0.93));
    return button;
}

void setStyleProperty(QWidget* widget, const char* name, const QString& value)
{
    if (widget->property(name).toString() == value) { return; }
    widget->setProperty(name, value);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

void setColor(QLabel* label, const QColor& color)
{
    QPalette palette = label->palette();
    if (palette.color(QPalette::Active, QPalette::WindowText) == color) { return; }
    palette.setColor(QPalette::WindowText, color);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, theme::withAlpha(color, 140));
    label->setPalette(palette);
}

QSizeF badgeSize(const QString& text)
{
    const double width = QFontMetricsF(theme::font(0.79, QFont::Bold)).horizontalAdvance(text) + 11.0;
    return { std::max(20.0, std::ceil(width)), 20.0 };
}

void paintBadge(QPainter& painter, const QRectF& rect, const QString& text, bool alerts, const QColor& outline)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(outline.isValid() ? QPen(outline, 2.0) : QPen(Qt::NoPen));
    painter.setBrush(alerts ? theme::Accent : theme::Danger);
    const QRectF body = outline.isValid() ? rect.adjusted(1.0, 1.0, -1.0, -1.0) : rect;
    painter.drawRoundedRect(body, body.height() / 2.0, body.height() / 2.0);
    painter.setPen(alerts ? theme::TitleRow : QColor(Qt::white));
    painter.setFont(theme::font(0.79, QFont::Bold));
    painter.drawText(rect, Qt::AlignCenter, text);
    painter.restore();
}

IconButton::IconButton(Glyph glyph, const QString& accessibleName, const QString& toolTip, QSize size, QWidget* parent, Look look)
    : QPushButton(parent), m_glyph(glyph), m_look(look), m_size(size)
{
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
    setAutoDefault(true); // Enter presses it, not only Space.
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setAttribute(Qt::WA_Hover);
    setTexts(accessibleName, toolTip);
}

void IconButton::setHighlighted(bool highlighted)
{
    if (m_highlighted == highlighted) { return; }
    m_highlighted = highlighted;
    update();
}

void IconButton::setTexts(const QString& accessibleName, const QString& toolTip)
{
    if (this->accessibleName() != accessibleName) { setAccessibleName(accessibleName); }
    const QString safe = format::toolTip(toolTip);
    if (this->toolTip() != safe) { setToolTip(safe); }
}

void IconButton::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const bool hovered = isEnabled() && (underMouse() || isDown());
    const QRectF area(rect());
    double radius = 8.0;
    double glyphSize = 16.0;
    QColor ink = hovered || m_highlighted ? theme::Bright : QColor(0xcb, 0xd5, 0xe1);
    switch (m_look)
    {
    case Look::Flat:
        if (hovered || m_highlighted) { theme::paintPanel(painter, area, radius, theme::withAlpha(theme::Line, 44), QColor()); }
        break;
    case Look::Outlined:
        radius = 9.0;
        glyphSize = 15.0;
        theme::paintPanel(painter, area, radius, hovered ? QColor(0x12, 0x3a, 0x57) : theme::RaisedHover,
                          hovered ? theme::withAlpha(theme::Accent, 140) : theme::withAlpha(theme::Line, 56));
        break;
    case Look::Tile:
        radius = 18.0;
        glyphSize = 22.0;
        if (m_highlighted)
        {
            theme::paintPanel(painter, area, radius, QColor(0x10, 0x33, 0x4e), theme::withAlpha(theme::Accent, 115));
        }
        else
        {
            theme::paintPanel(painter, area, radius, hovered ? theme::RaisedHover : theme::Raised, theme::withAlpha(theme::Line, 42));
        }
        break;
    case Look::TileAdd:
    {
        radius = 18.0;
        glyphSize = 22.0;
        ink = Qt::white;
        QLinearGradient green(area.topLeft(), area.bottomRight());
        green.setColorAt(0.0, hovered ? QColor(0x2a, 0xd6, 0x6b) : QColor(0x22, 0xc5, 0x5e));
        green.setColorAt(1.0, hovered ? QColor(0x19, 0xb3, 0x51) : QColor(0x16, 0xa3, 0x4a));
        theme::paintPanel(painter, area, radius, green, QColor());
        break;
    }
    }
    if (!isEnabled()) { ink = theme::withAlpha(ink, 84); }
    QRectF glyphRect(0, 0, glyphSize, glyphSize);
    glyphRect.moveCenter(area.center());
    drawGlyph(painter, m_glyph, glyphRect.translated(0.0, isDown() ? 0.5 : 0.0), ink);
    if (hasFocus()) { theme::paintFocusRing(painter, area, radius); }
}

Switch::Switch(const QString& accessibleName, QWidget* parent) : QCheckBox(parent)
{
    setAccessibleName(accessibleName);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void Switch::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) { painter.setOpacity(0.45); }
    const QRectF track(1.0, 1.0, 36.0, 20.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(isChecked() ? theme::AccentStrong : QColor(0x47, 0x55, 0x69));
    painter.drawRoundedRect(track, 10.0, 10.0);
    painter.setBrush(isChecked() ? QColor(Qt::white) : QColor(0xe2, 0xe8, 0xf0));
    painter.drawEllipse(QRectF(isChecked() ? 19.0 : 3.0, 3.0, 16.0, 16.0));
    if (hasFocus()) { theme::paintFocusRing(painter, QRectF(rect()), 11.0); }
}

CheckBox::CheckBox(const QString& text, QWidget* parent) : QCheckBox(text, parent)
{
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

QSize CheckBox::sizeHint() const
{
    return { 28 + fontMetrics().horizontalAdvance(text()) + 4, std::max(24, fontMetrics().height() + 6) };
}

void CheckBox::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const QRectF box(3.0, (height() - 18.0) / 2.0, 18.0, 18.0);
    theme::paintPanel(painter, box, 5.0, isChecked() ? theme::AccentDeep : QColor(0x0b, 0x14, 0x24),
                      isChecked() ? theme::Accent : QColor(0x64, 0x74, 0x8b));
    if (isChecked()) { drawGlyph(painter, Glyph::Check, box.adjusted(2.0, 2.0, -2.0, -2.0), Qt::white); }
    if (hasFocus()) { theme::paintFocusRing(painter, box.adjusted(-3.0, -3.0, 3.0, 3.0), 7.0); }
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(rect().adjusted(28, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text());
}

IconScroller::IconScroller(QWidget* content, QWidget* parent) : QScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::NoFocus);
    setWidget(content);
    content->setAutoFillBackground(false); // setWidget() switches it on; the panel behind must show through.
    QScrollBar* bar = verticalScrollBar();
    setStyleProperty(bar, "thin", QStringLiteral("true"));
    bar->setSingleStep(32);
    // Queued: the range changes in the middle of a layout pass, which would put the old width back afterwards.
    connect(bar, &QScrollBar::rangeChanged, this, [this, bar]
    {
        setViewportMargins(bar->maximum() > 0 ? bar->sizeHint().width() : 0, 0, 0, 0);
    }, Qt::QueuedConnection);
}

void IconScroller::reveal(const QRect& area)
{
    ensureVisible(0, area.center().y(), 0, area.height() / 2);
}

Select::Select(QWidget* parent) : QComboBox(parent)
{
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
    setFont(theme::font(0.93));
}

QSize Select::sizeHint() const
{
    int widest = 0;
    for (int index = 0; index < count(); ++index)
    {
        widest = std::max(widest, fontMetrics().horizontalAdvance(itemText(index)));
    }
    return { widest + 40, std::max(32, fontMetrics().height() + 14) };
}

void Select::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    if (!isEnabled()) { painter.setOpacity(0.5); }
    theme::paintPanel(painter, QRectF(rect()), 10.0, QColor(0x0b, 0x14, 0x24),
                      hasFocus() ? theme::Accent : theme::withAlpha(theme::Line, underMouse() ? 110 : 64));
    painter.setPen(theme::Bright);
    painter.drawText(rect().adjusted(11, 0, -26, 0), Qt::AlignVCenter | Qt::AlignLeft, currentText());
    drawGlyph(painter, Glyph::Down, QRectF(width() - 23.0, (height() - 14.0) / 2.0, 14.0, 14.0), theme::TextMuted);
}

void Select::wheelEvent(QWheelEvent* event)
{
    event->ignore();
}

ElidedLabel::ElidedLabel(double scale, const QColor& color, QWidget* parent, QFont::Weight weight)
    : QWidget(parent), m_color(color)
{
    setFont(theme::font(scale, weight));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void ElidedLabel::setText(const QString& text)
{
    const QString line = format::singleLine(text);
    if (m_text == line) { return; }
    m_text = line;
    setAccessibleName(line);
    updateGeometry();
    update();
}

void ElidedLabel::setColor(const QColor& color)
{
    if (m_color == color) { return; }
    m_color = color;
    update();
}

QSize ElidedLabel::sizeHint() const
{
    return { fontMetrics().horizontalAdvance(m_text) + 2, fontMetrics().height() + 2 };
}

QSize ElidedLabel::minimumSizeHint() const
{
    return { std::min(sizeHint().width(), 24), sizeHint().height() };
}

bool ElidedLabel::event(QEvent* event)
{
    if (event->type() == QEvent::ToolTip)
    {
        const bool cut = fontMetrics().horizontalAdvance(m_text) > width();
        if (cut) { QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(), format::toolTip(m_text), this); }
        else { event->ignore(); }
        return true;
    }
    return QWidget::event(event);
}

void ElidedLabel::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setPen(m_color);
    painter.drawText(rect(), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                     fontMetrics().elidedText(m_text, Qt::ElideRight, width()));
}

ServicePicture::ServicePicture(int side, QWidget* parent) : QWidget(parent)
{
    setFixedSize(side, side);
}

void ServicePicture::setService(const Service& service, bool dimmed)
{
    if (m_dimmed == dimmed && m_service.icon == service.icon && m_service.name == service.name) { return; }
    m_service = service;
    m_dimmed = dimmed;
    update();
}

void ServicePicture::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.drawPixmap(QPointF(0.0, 0.0), servicePixmap(m_service, iconsFolder(), width(), devicePixelRatioF(), m_dimmed));
}

ZoomControl::ZoomControl(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    const auto add = [this, layout](const QString& text, int width)
    {
        QPushButton* button = makeButton(text, "zoom", this);
        button->setFixedSize(width, 26);
        button->setFont(theme::font(0.86));
        layout->addWidget(button);
        return button;
    };
    m_out = add(QStringLiteral("−"), 26);
    m_reset = add(QStringLiteral("100%"), 50);
    m_in = add(QStringLiteral("+"), 26);
    m_out->setAccessibleName(QStringLiteral("Zoom out"));
    m_out->setToolTip(QStringLiteral("Zoom out (Ctrl+−)"));
    m_in->setAccessibleName(QStringLiteral("Zoom in"));
    m_in->setToolTip(QStringLiteral("Zoom in (Ctrl++)"));
    m_reset->setToolTip(QStringLiteral("Reset to 100% (Ctrl+0)"));
    connect(m_out, &QPushButton::clicked, this, [this] { emit zoomRequested(format::stepZoom(m_factor, -1)); });
    connect(m_in, &QPushButton::clicked, this, [this] { emit zoomRequested(format::stepZoom(m_factor, 1)); });
    connect(m_reset, &QPushButton::clicked, this, [this] { emit zoomRequested(1.0); });
    refresh();
}

void ZoomControl::setZoom(double factor)
{
    if (qFuzzyCompare(m_factor, factor)) { return; }
    m_factor = factor;
    refresh();
}

void ZoomControl::refresh()
{
    const int percent = qRound(m_factor * 100.0);
    m_reset->setText(QStringLiteral("%1%").arg(percent));
    m_reset->setAccessibleName(QStringLiteral("Zoom %1%. Reset to 100%").arg(percent));
    m_out->setEnabled(m_factor > format::ZoomMinimum + 0.001);
    m_in->setEnabled(m_factor < format::ZoomMaximum - 0.001);
    m_reset->setEnabled(percent != 100);
}

Card::Card(QBrush fill, const QColor& outline, double radius, QWidget* parent)
    : QWidget(parent), m_fill(std::move(fill)), m_outline(outline), m_radius(radius)
{
}

void Card::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    theme::paintPanel(painter, QRectF(rect()), m_radius, m_fill, m_outline);
}

SettingRow::SettingRow(const QString& label, const QString& hint, QWidget* parent) : QWidget(parent)
{
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 9, 0, 9);
    row->setSpacing(12);
    auto* copy = new QVBoxLayout;
    copy->setSpacing(2);
    m_label = makeLabel(label, 0.98, theme::TextSoft, this);
    m_label->setWordWrap(true);
    m_hint = makeLabel(hint, 0.85, QColor(0x8e, 0xa2, 0xbd), this);
    m_hint->setWordWrap(true);
    m_hint->setVisible(!hint.isEmpty());
    copy->addWidget(m_label);
    copy->addWidget(m_hint);
    row->addLayout(copy, 1);
}

void SettingRow::setControl(QWidget* control)
{
    layout()->addWidget(control);
    static_cast<QHBoxLayout*>(layout())->setAlignment(control, Qt::AlignVCenter | Qt::AlignRight);
    if (control->accessibleName().isEmpty()) { control->setAccessibleName(m_label->text()); }
    if (control->accessibleDescription().isEmpty()) { control->setAccessibleDescription(m_hint->text()); }
}

void SettingRow::setHint(const QString& hint)
{
    if (m_hint->text() == hint) { return; }
    m_hint->setText(hint);
    m_hint->setVisible(!hint.isEmpty());
}

} // namespace hub
