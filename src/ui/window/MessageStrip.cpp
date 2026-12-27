/**
 * @file MessageStrip.cpp
 * @brief See MessageStrip.h.
 */
#include "ui/window/MessageStrip.h"

#include "ui/Format.h"
#include "ui/controls/TextBlock.h"

#include <QHelpEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>

namespace hub
{

MessageStrip::MessageStrip(QWidget* parent)
    : QWidget(parent), m_action(new TextButton({}, ButtonLook::Command, this)),
      m_dismiss(new SignButton(Glyph::Close, QStringLiteral("Dismiss message"), QStringLiteral("Dismiss"), this, { 28, 28 }, 14)),
      m_shown(new Tween(this, [this](double) { update(); }))
{
    m_action->hide();
    m_dismiss->hide();
    connect(m_action, &QPushButton::clicked, this, &MessageStrip::accepted);
    connect(m_dismiss, &QPushButton::clicked, this, &MessageStrip::dismissed);
}

void MessageStrip::setMessage(const std::optional<Message>& message)
{
    if (m_message == message) { return; }
    m_message = message;
    const bool offers = message && !message->action.isEmpty();
    if (offers) { m_action->setWord(message->action); }
    m_action->setVisible(offers);
    m_dismiss->setVisible(message && (offers || message->tone == Tone::Error));
    place();
    m_shown->jump(0);
    if (message) { m_shown->go(1, theme::current().motion().move, QEasingCurve::Linear); }
    update();
}

bool MessageStrip::isButtonAt(QPoint position) const
{
    return qobject_cast<QAbstractButton*>(childAt(position)) != nullptr;
}

int MessageStrip::textWidth() const
{
    const int buttons = (m_action->isHidden() ? 0 : m_action->width() + 8) + (m_dismiss->isHidden() ? 0 : m_dismiss->width() + 8);
    return std::max(0, contentsRect().width() - buttons);
}

void MessageStrip::place()
{
    if (!m_message) { return; }
    m_action->resize(m_action->sizeHint());
    m_dismiss->resize(m_dismiss->sizeHint());
    const int text = int(std::ceil(textblock::measure(m_message->text, theme::current().font(Text::Body), textWidth(), 2).width));
    int x = contentsRect().left() + text + 8;
    if (!m_action->isHidden())
    {
        m_action->move(x, (height() - m_action->height()) / 2);
        x += m_action->width() + 8;
    }
    m_dismiss->move(x, (height() - m_dismiss->height()) / 2);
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
    if (!m_message) { return; }
    const Theme& theme = theme::current();
    const int line = theme.measure(17);
    const int lines = textblock::measure(m_message->text, theme.font(Text::Body), textWidth(), 2).lines;
    QPainter painter(this);
    painter.setOpacity(m_shown->value());
    painter.setPen(m_message->tone == Tone::Error ? theme.colours().bad : theme.colours().ink);
    textblock::paint(painter, QRectF(contentsRect().left(), (height() - lines * line) / 2.0, textWidth(), lines * line), m_message->text, theme.font(Text::Body), line, Qt::AlignLeft, 2);
}

} // namespace hub
