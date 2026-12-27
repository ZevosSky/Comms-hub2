/**
 * @file Text.cpp
 * @brief See Text.h.
 */
#include "ui/controls/Text.h"

#include "ui/Format.h"
#include "ui/Icons.h"
#include "ui/controls/TextBlock.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace hub
{

Label::Label(Text size, QColor Colours::* colour, QWidget* parent, bool strong, Fit fit) : QLabel(parent), m_size(size), m_colour(nullptr), m_fit(fit)
{
    setTextFormat(Qt::PlainText);
    setWordWrap(fit == Fit::Wrap);
    setFont(theme::current().font(size, strong));
    setColour(colour);
    if (fit == Fit::Cut) { setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed); }
}

void Label::setPlain(const QString& text)
{
    if (this->text() == text) { return; }
    setText(text);
    showCut();
}

void Label::setColour(QColor Colours::* colour)
{
    if (m_colour == colour) { return; }
    m_colour = colour;
    update();
}

void Label::setStrong(bool strong)
{
    const QFont wanted = theme::current().font(m_size, strong);
    if (font() != wanted) { setFont(wanted); }
}

int Label::baseline() const
{
    const QFontMetrics metrics = fontMetrics();
    return contentsMargins().top() + (theme::current().line(m_size) - metrics.height()) / 2 + metrics.ascent();
}

int Label::heightForWidth(int width) const
{
    const QMargins margins = contentsMargins();
    const int lines = m_fit == Fit::Wrap ? textblock::measure(text(), font(), width - margins.left() - margins.right()).lines : 1;
    return lines * theme::current().line(m_size) + margins.top() + margins.bottom();
}

QSize Label::sizeHint() const
{
    const QMargins margins = contentsMargins();
    int width = int(std::ceil(QFontMetricsF(font()).horizontalAdvance(text()))) + 1 + margins.left() + margins.right();
    if (m_fit == Fit::Wrap) { width = std::min(width, theme::current().measure(480)); }
    return { width, heightForWidth(width) };
}

QSize Label::minimumSizeHint() const
{
    return { std::min(sizeHint().width(), fontMetrics().averageCharWidth() * 4), heightForWidth(QWIDGETSIZE_MAX) };
}

void Label::resizeEvent(QResizeEvent* event)
{
    QLabel::resizeEvent(event);
    showCut();
}

void Label::showCut()
{
    if (m_fit != Fit::Cut) { return; }
    const QString tip = QFontMetricsF(font()).horizontalAdvance(text()) > contentsRect().width() + 1 ? format::toolTip(text()) : QString();
    if (toolTip() != tip) { setToolTip(tip); }
}

void Label::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setPen(theme::colours().*m_colour);
    QRectF area = contentsRect();
    const int line = theme::current().line(m_size);
    if (m_fit == Fit::Cut) { area = QRectF(area.left(), area.top() + (area.height() - line) / 2, area.width(), line); }
    textblock::paint(painter, area, text(), font(), line, alignment() & Qt::AlignHorizontal_Mask, m_fit == Fit::Cut ? 1 : 100);
}

AppPicture::AppPicture(int side, QWidget* parent) : QWidget(parent), m_side(side)
{
    setFixedSize(side, side);
    setAttribute(Qt::WA_TransparentForMouseEvents);
}

void AppPicture::setService(const Service& service, bool resting)
{
    if (m_service == service && m_resting == resting) { return; }
    m_service = service;
    m_resting = resting;
    update();
}

void AppPicture::paintEvent(QPaintEvent*)
{
    if (m_service.id.isEmpty() && m_service.icon.isEmpty()) { return; }
    QPainter painter(this);
    paintServiceIcon(painter, rect(), m_service, theme::current().iconLook(m_resting));
}

} // namespace hub
