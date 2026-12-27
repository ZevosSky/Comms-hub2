/**
 * @file RailScroll.cpp
 * @brief See RailScroll.h.
 */
#include "ui/window/RailScroll.h"

#include "core/Badges.h"

#include <QPainter>

#include <algorithm>

namespace hub
{

/** The arrow at an end of a list that goes on. For the mouse only: the arrow keys scroll by themselves. */
class RailScroll::More : public ShellButton
{
public:
    More(bool up, QWidget* parent) : ShellButton(parent), m_up(up)
    {
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::PointingHandCursor);
        hide();
    }

    void setUnread(int unread)
    {
        const QString words = rail::moreApps(unread);
        setTexts(words, words);
        const QString text = unread > 0 ? badges::format(unread) : QString();
        if (m_text == text) { return; }
        m_text = text;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme& theme = theme::current();
        QPainter painter(this);
        painter.fillRect(rect(), theme.colours().frame);
        const QSizeF count = m_text.isEmpty() ? QSizeF() : theme.countSize(m_text);
        double x = (width() - 14 - (m_text.isEmpty() ? 0 : count.width() + 2)) / 2;
        drawGlyph(painter, m_up ? Glyph::Up : Glyph::Down, QRectF(x, (height() - 14) / 2.0, 14, 14), underMouse() ? theme.colours().ink : theme.colours().quiet);
        x += 16;
        if (!m_text.isEmpty()) { theme.paintCount(painter, QRectF({ x, (height() - count.height()) / 2 }, count), m_text, {}); }
    }

private:
    bool m_up;
    QString m_text;
};

RailScroll::RailScroll(HubActions& actions, QWidget* parent)
    : QWidget(parent), m_list(new ServiceList(actions, nullptr)), m_scroll(new QuietScroll(m_list, false, this)), m_up(new More(true, this)), m_down(new More(false, this))
{
    QScrollBar* bar = m_scroll->verticalScrollBar();
    bar->setSingleStep(ServiceList::pitch() / 3);
    connect(bar, &QScrollBar::valueChanged, this, &RailScroll::showArrows);
    connect(bar, &QScrollBar::rangeChanged, this, &RailScroll::showArrows);
    connect(m_list, &ServiceList::contentChanged, this, [this] { showArrows(); emit contentChanged(); });
    connect(m_list, &ServiceList::revealRequested, this, [this](const QRect& area) { m_scroll->reveal(area, ServiceList::pitch() / 2 + 2); });
    const auto page = [this, bar](int direction) { bar->setValue(bar->value() + direction * std::max(ServiceList::pitch(), height() - 2 * ServiceList::pitch())); };
    connect(m_up, &QPushButton::clicked, this, [page] { page(-1); });
    connect(m_down, &QPushButton::clicked, this, [page] { page(1); });
}

void RailScroll::setScrollPosition(int position)
{
    m_scroll->widget()->resize(m_scroll->viewport()->width(), m_list->sizeHint().height());
    m_scroll->verticalScrollBar()->setValue(position);
}

int RailScroll::heightWithin(int room) const
{
    const int pitch = ServiceList::pitch();
    const int whole = m_list->count() * pitch;
    if (whole <= room) { return whole; }
    const int rows = std::max(1, (room - pitch / 2) / pitch);
    return std::min(room, rows * pitch + pitch / 2);
}

void RailScroll::resizeEvent(QResizeEvent*)
{
    m_scroll->setGeometry(rect());
    const int strip = ServiceList::pitch() / 2 + 2;
    m_up->setGeometry(0, 0, width(), strip);
    m_down->setGeometry(0, height() - strip, width(), strip);
    showArrows();
}

void RailScroll::showArrows()
{
    const QScrollBar* bar = m_scroll->verticalScrollBar();
    const int top = bar->value();
    const int strip = ServiceList::pitch() / 2 + 2;
    const bool above = top > bar->minimum();
    const bool below = top < bar->maximum();
    if (above) { m_up->setUnread(m_list->unreadBetween(0, top + strip)); }
    if (below) { m_down->setUnread(m_list->unreadBetween(top + height() - strip, m_list->height())); }
    m_up->setVisible(above);
    m_down->setVisible(below);
}

} // namespace hub
