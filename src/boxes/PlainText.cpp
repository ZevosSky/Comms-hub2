/**
 * @file PlainText.cpp
 * @brief See PlainText.h.
 */
#include "boxes/PlainText.h"

#include <QPainter>
#include <QTextLayout>

#include <algorithm>
#include <cmath>

namespace hub
{

namespace
{

/** QLabel can do all of this but give its lines a height. */
void breakLines(QTextLayout& layout, const QLabel& label, int width)
{
    QString text = label.text();
    text.remove(u'\r').replace(u'\n', QChar::LineSeparator);
    layout.setText(text);
    layout.setFont(label.font());
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    layout.beginLayout();
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) { line.setLineWidth(std::max(1, width)); }
    layout.endLayout();
}

} // namespace

PlainText::PlainText(const QString& text, QPalette::ColorRole role, QWidget* parent) : QLabel(parent)
{
    setTextFormat(Qt::PlainText);
    setTextInteractionFlags(Qt::NoTextInteraction);
    setWordWrap(true);                                      // So that a layout asks for heightForWidth().
    setForegroundRole(role);
    setText(text);
}

int PlainText::lineHeight() const
{
    return m_lineHeight > 0 ? m_lineHeight : fontMetrics().height();
}

void PlainText::setLineHeight(int pixels)
{
    if (m_lineHeight == pixels) { return; }
    m_lineHeight = pixels;
    updateGeometry();
    update();
}

int PlainText::heightForWidth(int width) const
{
    ensurePolished();                                       // The style sheet decides about the font.
    QTextLayout layout;
    const QMargins margins = contentsMargins();
    breakLines(layout, *this, width - margins.left() - margins.right());
    return std::max(1, layout.lineCount()) * lineHeight() + margins.top() + margins.bottom();
}

QSize PlainText::sizeHint() const
{
    ensurePolished();
    return QSize(fontMetrics().averageCharWidth() * 4, lineHeight()).grownBy(contentsMargins());
}

void PlainText::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setPen(palette().color(foregroundRole()));
    QTextLayout layout;
    const QRect area = contentsRect();
    breakLines(layout, *this, area.width());
    // On whole pixels, or the letters are blurred.
    const QFontMetricsF metrics(font());
    const int ascent = int(std::lround(metrics.ascent()));
    const int baseline = area.top() + int(std::floor((lineHeight() - ascent - std::lround(metrics.descent())) / 2.0)) + ascent;
    for (int index = 0; index < layout.lineCount(); ++index)
    {
        const QTextLine line = layout.lineAt(index);
        line.draw(&painter, { double(area.left()), baseline + index * lineHeight() - line.ascent() - line.y() });
    }
}

} // namespace hub
