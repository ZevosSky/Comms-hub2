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

Warmth::Warmth(QAbstractButton* button) : m_button(button)
{
    button->installEventFilter(this);
    connect(button, &QAbstractButton::pressed, this, &Warmth::follow);
    connect(button, &QAbstractButton::released, this, &Warmth::follow);
}

bool Warmth::eventFilter(QObject*, QEvent* event)
{
    const QEvent::Type type = event->type();
    if (type == QEvent::Enter || type == QEvent::Leave || type == QEvent::EnabledChange || type == QEvent::Hide) { follow(); }
    return false;
}

void Warmth::follow()
{
    const double target = !m_button->isEnabled() ? 0.0 : m_button->isDown() ? 2.0 : m_button->underMouse() ? 1.0 : 0.0;
    if (!m_way)
    {
        if (target == 0.0) { return; }
        m_way = new Tween(m_button, [button = m_button](double) { button->update(); });
    }
    m_way->go(target, theme::current().motion().quick, QEasingCurve::Linear);
}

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
    return { .enabled = isEnabled(), .over = isEnabled() && underMouse(), .down = isDown(), .focus = hasFocus() && !m_ringAround, .warmth = m_warmth.value() };
}

void ShellButton::paintRing(QPainter& painter) const
{
    if (!hasFocus() || !isVisible()) { return; }
    const Measures& measures = theme::measures();
    theme::current().paintFocus(painter, ring(), (look() == ButtonLook::Command ? measures.commandRadius : measures.buttonRadius) + RingRoom);
}

void ShellButton::focusInEvent(QFocusEvent* event)
{
    QPushButton::focusInEvent(event);
    if (m_ringAround) { parentWidget()->update(ring()); }
}

void ShellButton::focusOutEvent(QFocusEvent* event)
{
    QPushButton::focusOutEvent(event);
    if (m_ringAround) { parentWidget()->update(ring()); }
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
    return { int(std::lround(metrics.horizontalAdvance(m_word))) + 2 * theme.measure(small ? 8 : m_look == ButtonLook::Main ? 16 : 14),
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
    theme.paintButton(painter, rect(), ButtonLook::Sign, state);
    QRectF place(0, 0, m_glyphSide, m_glyphSide);
    place.moveCenter(QRectF(rect()).center());
    drawGlyph(painter, m_glyph, place, theme.buttonText(ButtonLook::Sign, state));
}

} // namespace hub
