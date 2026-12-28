/**
 * @file Scroll.cpp
 * @brief See Scroll.h.
 */
#include "ui/controls/Scroll.h"

#include <QPainter>
#include <QStyleOptionSlider>

namespace hub
{

namespace
{

class ThinBar : public QScrollBar
{
public:
    explicit ThinBar(QuietScroll* area) : QScrollBar(Qt::Vertical, area), m_area(area) { setAttribute(Qt::WA_Hover); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (minimum() == maximum() || !(m_area->underMouse() || isSliderDown())) { return; }
        QStyleOptionSlider option;
        initStyleOption(&option);
        const QRect thumb = style()->subControlRect(QStyle::CC_ScrollBar, &option, QStyle::SC_ScrollBarSlider, this);
        QPainter painter(this);
        const QColor colour = theme::colours().thumb;
        theme::fillRounded(painter, QRectF(thumb).adjusted(2, 2, -2, -2), 2, isSliderDown() ? theme::withAlpha(colour, colour.alphaF() * 1.42) : colour);
    }

private:
    QuietScroll* m_area;                                // The parent.
};

} // namespace

QuietScroll::QuietScroll(QWidget* content, bool bar, QWidget* parent) : QScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::NoFocus);
    setWidgetResizable(true);
    setAttribute(Qt::WA_Hover);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(bar ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
    if (bar) { setVerticalScrollBar(new ThinBar(this)); }
    viewport()->setAutoFillBackground(false);
    setWidget(content);
    content->setAutoFillBackground(false);              // setWidget() turns it on.
}

void QuietScroll::reveal(const QRect& area, int margin)
{
    const QRect wanted = area.adjusted(0, -margin, 0, margin);
    QScrollBar* bar = verticalScrollBar();
    if (wanted.bottom() > bar->value() + viewport()->height()) { bar->setValue(wanted.bottom() - viewport()->height()); }
    if (wanted.top() < bar->value()) { bar->setValue(wanted.top()); }
}

Veil::Veil(QColor Colours::* ground, bool above, QWidget* parent) : QWidget(parent), m_ground(ground), m_above(above)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

void Veil::paintEvent(QPaintEvent*)
{
    const QColor ground = theme::colours().*m_ground;
    QLinearGradient out(0, m_above ? height() : 0, 0, m_above ? 0 : height());
    for (const auto& [at, share] : { std::pair(0.0, 0.0), std::pair(.4, .3), std::pair(1.0, 1.0) }) { out.setColorAt(at, theme::withAlpha(ground, share)); }
    QPainter(this).fillRect(rect(), out);
}

} // namespace hub
