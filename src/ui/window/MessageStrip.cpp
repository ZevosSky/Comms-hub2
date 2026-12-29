/**
 * @file MessageStrip.cpp
 * @brief See MessageStrip.h.
 */
#include "ui/window/MessageStrip.h"

#include "ui/ClickRow.h"
#include "ui/Format.h"
#include "ui/controls/TextBlock.h"

#include <QHelpEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>
#include <cmath>

namespace hub
{

namespace
{
constexpr int Lines = 2;
constexpr int LeastText = 260;                              // One that would be whole in two shorter lines still gets so much.
}

MessageStrip::MessageStrip(QWidget* parent)
    : QWidget(parent), m_action(new TextButton({}, ButtonLook::Command, this)),
      m_dismiss(new SignButton(Glyph::Close, QStringLiteral("Dismiss message"), QStringLiteral("Dismiss"), this, { 28, 28 }, 14)),
      m_shown(new Fade(this, theme::current().motion().come))
{
    for (ShellButton* button : { static_cast<ShellButton*>(m_action), static_cast<ShellButton*>(m_dismiss) })
    {
        button->setRingAround();
        button->hide();
    }
    connect(m_action, &QPushButton::clicked, this, &MessageStrip::accepted);
    connect(m_dismiss, &QPushButton::clicked, this, &MessageStrip::dismissed);
}

void MessageStrip::setMessage(const std::optional<Message>& message)
{
    if (m_message == message) { return; }
    const Motion& motion = theme::current().motion();
    if (!message && isVisible() && !size().isEmpty()) { m_last = grab(); }
    m_message = message;
    setAccessibleName(message ? message->text : QString()); // It is painted, and this is all that a screen reader can find of it.
    for (const QWidget* button : { static_cast<QWidget*>(m_action), static_cast<QWidget*>(m_dismiss) }) { ClickRow::renewed(*button); } // The second click of a double click must not answer the next one.
    const bool offers = message && !message->action.isEmpty();
    if (offers) { m_action->setWord(message->action); }
    m_action->setVisible(offers);
    m_dismiss->setVisible(message && (offers || message->tone == Tone::Error));
    if (message)
    {
        m_last = {};
        const int least = textblock::leastWidth(message->text, face(), Lines);
        const int line = int(textblock::width(message->text, face())) + 1;
        m_whole = markWidth() + least + buttonsWidth();
        m_least = markWidth() + std::max(least, std::min(line, theme::current().measure(LeastText))) + buttonsWidth();
        place();
        m_shown->jump(0);
        m_shown->go(1, motion.move, QEasingCurve::Linear);
    }
    else
    {
        m_shown->go(0, motion.quick, QEasingCurve::Linear, [this]
        {
            m_last = {};
            m_least = 0;
            m_whole = 0;
            emit emptied();
        });
    }
    update();
}

bool MessageStrip::isButtonAt(QPoint position) const
{
    return qobject_cast<QAbstractButton*>(childAt(position)) != nullptr;
}

bool MessageStrip::isFailure() const
{
    return m_message && m_message->tone == Tone::Error;
}

int MessageStrip::markWidth() const
{
    return isFailure() && theme::current().marksFailures() ? theme::current().measure(18) + 8 : 0;
}

QFont MessageStrip::face() const
{
    return theme::current().font(Text::Body, isFailure() && !theme::current().marksFailures());
}

int MessageStrip::buttonsWidth() const
{
    return (m_action->isHidden() ? 0 : m_action->sizeHint().width() + 8) + (m_dismiss->isHidden() ? 0 : m_dismiss->sizeHint().width() + 8);
}

QRect MessageStrip::textRect() const
{
    const QRect all = contentsRect().adjusted(markWidth(), 0, -buttonsWidth(), 0);
    return { all.topLeft(), QSize(std::max(0, all.width()), all.height()) };
}

void MessageStrip::place()
{
    if (!m_message) { return; }
    const QRect text = textRect();
    const textblock::Extent extent = textblock::measure(m_message->text, face(), text.width(), Lines);
    // Two lines take all the room, so that the buttons don't stand wherever a line happens to break.
    int x = text.left() + (extent.lines > 1 ? text.width() : int(std::ceil(extent.width))) + 8;
    for (QPushButton* button : { static_cast<QPushButton*>(m_action), static_cast<QPushButton*>(m_dismiss) })
    {
        if (button->isHidden()) { continue; }
        const QSize size = button->sizeHint();
        button->setGeometry(x, (height() - size.height()) / 2, size.width(), size.height());
        x += size.width() + 8;
    }
}

void MessageStrip::resizeEvent(QResizeEvent*)
{
    place();
}

bool MessageStrip::event(QEvent* event)
{
    if (event->type() == QEvent::ToolTip && m_message)
    {
        auto* help = static_cast<QHelpEvent*>(event);
        QToolTip::showText(help->globalPos(), format::toolTip(m_message->text), this);
        return true;
    }
    return QWidget::event(event);
}

void MessageStrip::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    if (!m_message)
    {
        if (!m_last.isNull()) { painter.drawPixmap(0, 0, m_last); }
        return;
    }
    const Theme& theme = theme::current();
    const QRect text = textRect();
    if (markWidth() > 0)
    {
        const double side = theme.measure(18);
        theme.paintCount(painter, QRectF(contentsRect().left(), qRound((height() - side) / 2), side, side), QStringLiteral("!"), {});
    }
    const int line = theme.measure(17);
    const int lines = textblock::measure(m_message->text, face(), text.width(), Lines).lines;
    painter.setPen(isFailure() && !theme.marksFailures() ? theme.colours().bad : theme.colours().ink);
    textblock::paint(painter, QRectF(text.left(), qRound((height() - lines * line) / 2.0), text.width(), lines * line), m_message->text, face(), line, Qt::AlignLeft, Lines);
    m_action->paintRing(painter);
    m_dismiss->paintRing(painter);
}

} // namespace hub
