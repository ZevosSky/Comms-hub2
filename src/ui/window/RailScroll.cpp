/**
 * @file RailScroll.cpp
 * @brief See RailScroll.h.
 */
#include "ui/window/RailScroll.h"

#include "core/Badges.h"
#include "ui/controls/Fade.h"

#include <QPainter>

#include <algorithm>
#include <cmath>
#include <utility>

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
        connect(this, &QPushButton::clicked, this, [this] { m_clicked = true; });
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

    /** Clicked up to the end of the list it stays, dimmed, until the pointer has left it: one more click would open the app below. */
    void setNeeded(bool needed)
    {
        if (m_needed == needed) { return; }
        m_needed = needed;
        if (needed)
        {
            if (isHidden()) { show(); Fade::appear(this, theme::current().motion().quick); }
        }
        else if (!m_clicked || !isVisible() || !underMouse()) { hide(); }
        else { setUnread(0); }
        update();
    }

protected:
    void leaveEvent(QEvent*) override
    {
        m_clicked = false;
        if (!m_needed) { hide(); }
    }
    void paintEvent(QPaintEvent*) override
    {
        const Theme& theme = theme::current();
        QPainter painter(this);
        const QRect ground = rect().adjusted(1, 0, -1, 0);  // The dock's line may run there.
        if (theme.hasShelves()) { Veil::paint(painter, ground, theme.colours().frame, m_up, height() - Fades); } // As the panel beside it.
        else { painter.fillRect(ground, theme.colours().frame); }
        const QSizeF count = m_text.isEmpty() ? QSizeF() : theme.countSize(m_text);
        const int side = theme.measure(14);
        double x = (width() - side - (m_text.isEmpty() ? 0 : count.width() + 2)) / 2;
        const QColor colour = !m_needed ? theme::withAlpha(theme.colours().quiet, .38) : underMouse() ? theme.colours().ink : theme.colours().quiet;
        drawGlyph(painter, m_up ? Glyph::Up : Glyph::Down, QRectF(x, (height() - side) / 2.0, side, side), colour);
        x += side + 2;
        if (!m_text.isEmpty()) { theme.paintCount(painter, QRectF({ x, (height() - count.height()) / 2 }, count), m_text, {}); }
    }

private:
    static constexpr int Fades = 9;                         ///< In so many pixels a tile goes away, in a theme where nothing is cut off.

    bool m_up;
    bool m_needed = false;
    bool m_clicked = false;                                 ///< Since the pointer came.
    QString m_text;
};

RailScroll::RailScroll(HubActions& actions, QWidget* parent)
    : QWidget(parent), m_list(new ServiceList(actions, nullptr)), m_scroll(new QuietScroll(m_list, false, this)), m_up(new More(true, this)), m_down(new More(false, this)),
      m_glide(new Tween(this, [this](double position) { m_scroll->verticalScrollBar()->setValue(qRound(position)); }))
{
    QScrollBar* bar = m_scroll->verticalScrollBar();
    bar->setSingleStep(ServiceList::pitch() / 3);
    connect(bar, &QScrollBar::valueChanged, this, [this](int position)
    {
        if (m_glide->isMoving() && position != qRound(m_glide->value())) { m_glide->jump(position); } // The wheel or a key took over.
        showArrows();
    });
    connect(bar, &QScrollBar::rangeChanged, this, &RailScroll::showArrows);
    connect(m_list, &ServiceList::contentChanged, this, [this] { showArrows(); emit contentChanged(); });
    connect(m_list, &ServiceList::revealRequested, this, &RailScroll::reveal);
    connect(m_up, &QPushButton::clicked, this, [this] { turn(-1); });
    connect(m_down, &QPushButton::clicked, this, [this] { turn(1); });
}

void RailScroll::turn(int direction)
{
    const QScrollBar* bar = m_scroll->verticalScrollBar();
    const int pitch = ServiceList::pitch();
    const int rows = std::max(1, height() / pitch - 1);
    const int target = (int(std::floor(double(bar->value()) / pitch + .25)) + direction * rows) * pitch;
    m_glide->jump(bar->value());
    m_glide->go(std::clamp(target, bar->minimum(), bar->maximum()), theme::current().motion().slide, theme::current().motion().out);
}

void RailScroll::reveal(const QRect& area)
{
    if (!isVisible()) { m_wanted = area; return; }          // How much of the list there is room for is known once it is shown.
    fit();                                                  // An app that has just been added is part of the list already.
    // Clear of the arrows: the upper one may take a whole row, the lower one takes half of one.
    m_scroll->reveal(area.adjusted(0, -ServiceList::pitch(), 0, ServiceList::pitch() / 2));
}

void RailScroll::setScrollPosition(int position)
{
    m_wanted = {};
    fit();
    m_scroll->verticalScrollBar()->setValue(position);
}

void RailScroll::fit()
{
    m_list->resize(m_scroll->viewport()->width(), std::max(m_scroll->viewport()->height(), m_list->sizeHint().height()));
}

void RailScroll::showEvent(QShowEvent*)
{
    if (const QRect wanted = std::exchange(m_wanted, {}); wanted.isValid()) { reveal(wanted); }
}

int RailScroll::heightWithin(int room) const
{
    const int pitch = ServiceList::pitch();
    const int whole = m_list->count() * pitch;
    if (whole <= room) { return std::clamp(m_list->lowest(), whole, room); } // What stands below follows the last tile up.
    const int rows = std::max(1, (room - pitch / 2) / pitch);
    return std::min(room, rows * pitch + pitch / 2);
}

void RailScroll::resizeEvent(QResizeEvent*)
{
    m_scroll->setGeometry(rect());
    showArrows();
}

void RailScroll::showArrows()
{
    const QScrollBar* bar = m_scroll->verticalScrollBar();
    const Theme& theme = theme::current();
    const int top = bar->value();
    const int pitch = ServiceList::pitch();
    const int strip = pitch / 2 + 2;
    const int under = theme.measure(12);                    // A tile whose middle is nearer to the edge than this is under the arrow.
    const bool above = top > bar->minimum();
    const bool below = top < bar->maximum();
    m_down->setGeometry(0, height() - strip, width(), strip);
    if (above)
    {
        m_up->setGeometry(0, 0, width(), below ? pitch : strip);
        m_up->setUnread(m_list->unreadBetween(0, top + (below ? pitch : under)));
    }
    if (below) { m_down->setUnread(m_list->unreadBetween(top + height() - under, m_list->count() * pitch)); }
    m_up->setNeeded(above);
    m_down->setNeeded(below);
}

} // namespace hub
