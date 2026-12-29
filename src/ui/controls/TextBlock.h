/**
 * @file TextBlock.h
 * @brief Measures and paints plain text in whole lines of a given height, which QPainter::drawText() can't.
 */
#pragma once

#include <QFont>
#include <QRectF>
#include <QString>

class QPainter;

namespace hub::textblock
{

struct Extent
{
    int lines = 1;
    double lastWidth = 0.0;     ///< Of the last line, for what follows the text.
    double width = 0.0;         ///< Of the widest line.
};

/** Of the whole text on one line, as a whole number of pixels. */
double width(const QString& text, const QFont& font);
/** Of the first line, from the top of a line of this height. Always a whole pixel, so letters stay sharp. */
int baseline(const QFont& font, int lineHeight);
/** Breaks at words, and inside one that is wider than `width`. Not more than `maximum` lines: the rest is cut. */
Extent measure(const QString& text, const QFont& font, double width, int maximum = 100);
/** The least width in which it takes no more than so many lines, none of them broken inside a word. */
int leastWidth(const QString& text, const QFont& font, int lines);
/** Paints with the painter's pen. `align` is horizontal. */
void paint(QPainter& painter, const QRectF& rect, const QString& text, const QFont& font, int lineHeight,
           Qt::Alignment align = Qt::AlignLeft, int maximum = 100);

} // namespace hub::textblock
