/**
 * @file Button.cpp
 * @brief See Button.h.
 */
#include "ui/controls/Button.h"

#include "ui/Format.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

namespace hub
{

ShellButton::ShellButton(QWidget* parent) : QPushButton(parent)
{
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
    setAutoDefault(true);                               // Enter presses it, not only Space.
    setDefault(false);
}

void ShellButton::setTexts(const QString& accessibleName, const QString& toolTip)
{
    if (this->accessibleName() != accessibleName) { setAccessibleName(accessibleName); }
    const QString tip = format::toolTip(toolTip);
    if (this->toolTip() != tip) { setToolTip(tip); }
}

ControlState ShellButton::controlState() const
{
    return { .enabled = isEnabled(), .over = isEnabled() && underMouse(), .down = isDown(), .focus = hasFocus(), .chosen = false };
}

void ShellButton::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (m_once) { event->accept(); }
    else { QPushButton::mouseDoubleClickEvent(event); }
}

void ShellButton::keyPressEvent(QKeyEvent* event)
{
    const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
    if (enter && event->isAutoRepeat() && (m_once || !autoRepeat())) { event->accept(); }
    else { QPushButton::keyPressEvent(event); }
}

TextButton::TextButton(const QString& text, ButtonLook look, QWidget* parent) : ShellButton(parent), m_look(look)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setWord(text);
}

void TextButton::setWord(const QString& text)
{
    if (m_word == text) { return; }
    m_word = text;
    setText(format::menuText(text));                    // For screen readers and tests; painted from m_word.
    updateGeometry();
    update();
}

void TextButton::setLook(ButtonLook look)
{
    if (m_look == look) { return; }
    m_look = look;
    updateGeometry();
    update();
}

QSize TextButton::sizeHint() const
{
    const Theme& theme = theme::current();
    const bool small = m_look == ButtonLook::Command;
    const QFontMetricsF metrics(theme.font(Text::Body, m_look == ButtonLook::Main));
    return { int(std::ceil(metrics.horizontalAdvance(m_word))) + 2 * theme.measure(small ? 8 : m_look == ButtonLook::Main ? 16 : 14),
             theme.measure(small ? theme.measures().command : theme.measures().button) };
}

void TextButton::paintEvent(QPaintEvent*)
{
    const Theme& theme = theme::current();
    const ControlState state = controlState();
    QPainter painter(this);
    theme.paintButton(painter, rect(), m_look, state);
    painter.setFont(theme.font(Text::Body, m_look == ButtonLook::Main));
    painter.setPen(theme.buttonText(m_look, state));
    painter.drawText(rect(), Qt::AlignCenter | Qt::TextSingleLine, m_word);
}

SignButton::SignButton(Glyph glyph, const QString& accessibleName, const QString& toolTip, QWidget* parent, QSize size, int glyphSide)
    : ShellButton(parent), m_glyph(glyph), m_size(size), m_glyphSide(glyphSide)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setTexts(accessibleName, toolTip);
}

void SignButton::setChosen(bool chosen)
{
    if (m_chosen == chosen) { return; }
    m_chosen = chosen;
    update();
}

void SignButton::setGlyph(Glyph glyph)
{
    if (m_glyph == glyph) { return; }
    m_glyph = glyph;
    update();
}

void SignButton::paintEvent(QPaintEvent*)
{
    const Theme& theme = theme::current();
    ControlState state = controlState();
    state.chosen = m_chosen;
    QPainter painter(this);
    theme.paintButton(painter, rect(), m_look, state);
    QRectF place(0, 0, m_glyphSide, m_glyphSide);
    place.moveCenter(QRectF(rect()).center());
    drawGlyph(painter, m_glyph, place, theme.buttonText(m_look, state));
}

} // namespace hub
