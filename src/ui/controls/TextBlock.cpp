/**
 * @file TextBlock.cpp
 * @brief See TextBlock.h.
 */
#include "ui/controls/TextBlock.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QTextLayout>

#include <algorithm>
#include <cmath>

namespace hub::textblock
{

namespace
{

/** Calls line(text, width, index) for each line. */
template <typename Line>
void breakLines(const QString& text, const QFont& font, double width, int maximum, Line line)
{
    const QFontMetricsF metrics(font);
    // By far the usual case, and the only one that needs no layout.
    if (metrics.horizontalAdvance(text) <= width || maximum <= 1)
    {
        const QString whole = metrics.elidedText(text, Qt::ElideRight, width);
        line(whole, metrics.horizontalAdvance(whole), 0);
        return;
    }
    QTextLayout layout(text, font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    layout.beginLayout();
    for (int index = 0; index < maximum; ++index)
    {
        QTextLine next = layout.createLine();
        if (!next.isValid()) { break; }
        next.setLineWidth(std::max(1.0, width));
        const bool cut = index + 1 == maximum && next.textStart() + next.textLength() < text.size();
        const QString part = cut ? metrics.elidedText(text.mid(next.textStart()), Qt::ElideRight, width)
                                 : text.mid(next.textStart(), next.textLength()).trimmed();
        line(part, metrics.horizontalAdvance(part), index);
    }
    layout.endLayout();
}

} // namespace

double width(const QString& text, const QFont& font) { return std::ceil(QFontMetricsF(font).horizontalAdvance(text)); }

int baseline(const QFont& font, int lineHeight)
{
    const QFontMetricsF metrics(font);
    const int ascent = int(std::lround(metrics.ascent()));
    return int(std::floor((lineHeight - ascent - std::lround(metrics.descent())) / 2.0)) + ascent;
}

Extent measure(const QString& text, const QFont& font, double width, int maximum)
{
    Extent extent;
    breakLines(text, font, width, maximum, [&extent](const QString&, double wide, int index)
    {
        extent.lines = index + 1;
        extent.lastWidth = wide;
        extent.width = std::max(extent.width, wide);
    });
    return extent;
}

int leastWidth(const QString& text, const QFont& font, int lines)
{
    int least = 0;
    for (const QString& word : text.split(u' ', Qt::SkipEmptyParts)) { least = std::max(least, int(width(word, font))); }
    int enough = std::max(least, int(width(text, font)));
    while (least < enough)
    {
        const int middle = (least + enough) / 2;
        if (measure(text, font, middle).lines <= lines) { enough = middle; }
        else { least = middle + 1; }
    }
    return enough;
}

void paint(QPainter& painter, const QRectF& rect, const QString& text, const QFont& font, int lineHeight, Qt::Alignment align, int maximum)
{
    painter.setFont(font);
    const double first = rect.top() + baseline(font, lineHeight);
    breakLines(text, font, rect.width(), maximum, [&](const QString& part, double wide, int index)
    {
        const double free = align & Qt::AlignRight ? rect.width() - wide : align & Qt::AlignHCenter ? (rect.width() - wide) / 2 : 0.0;
        painter.drawText(QPointF(rect.left() + free, first + index * lineHeight), part);
    });
}

} // namespace hub::textblock
