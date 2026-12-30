/**
 * @file Button.cpp
 * @brief See Button.h.
 */
#include "ui/controls/Button.h"

#include "ui/Format.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace hub
{

namespace
{
constexpr int SignGap = 5;                              // Between the sign and the word of a command.
}

Warmth::Warmth(QAbstractButton* button) : m_button(button)
{
    button->installEventFilter(this);
    connect(button, &QAbstractButton::pressed, this, &Warmth::follow);
    connect(button, &QAbstractButton::released, this, &Warmth::follow);
}

bool Warmth::eventFilter(QObject* watched, QEvent* event)
{
    if (!qobject_cast<QAbstractButton*>(watched)) { return false; } // It is being destroyed: the pointer leaves what is left of it.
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

void ShellButton::setUseful(bool useful)
{
    if (isUseful() == useful) { return; }
    m_isSpent = !useful && window()->focusWidget() == this; // Also behind a question, from where the keyboard comes back.
    if (m_isSpent) { setDown(false); }                  // It may be held, and repeat itself.
    const bool staysEnabled = isEnabled() == (useful || m_isSpent);
    setEnabled(useful || m_isSpent);
    if (staysEnabled) { accessible::tell(*this, accessible::Change::Useful); } // Else Qt has.
    update();
}

ControlState ShellButton::controlState() const
{
    return { .enabled = isUseful(), .over = isUseful() && underMouse(), .down = isDown(), .focus = hasFocus() && !m_ringAround, .warmth = m_warmth.value() };
}

int ShellButton::ringRoom() const
{
    const QRect place = geometry();
    return std::clamp(std::min({ place.left(), place.top(), parentWidget()->width() - place.right() - 1, parentWidget()->height() - place.bottom() - 1 }), 0, RingRoom);
}

void ShellButton::paintRing(QPainter& painter) const
{
    if (!hasFocus() || !isVisible()) { return; }
    theme::current().paintFocus(painter, ring(), theme::current().buttonRadius(look()) + ringRoom());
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
    const bool comesBack = event->reason() == Qt::ActiveWindowFocusReason || event->reason() == Qt::PopupFocusReason;
    if (m_isSpent && !comesBack)
    {
        m_isSpent = false;
        setEnabled(false);
    }
}

void ShellButton::mousePressEvent(QMouseEvent* event)
{
    if (m_isSpent) { event->accept(); }
    else { QPushButton::mousePressEvent(event); }
}

void ShellButton::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (m_once) { event->accept(); }
    else { QPushButton::mouseDoubleClickEvent(event); }
}

void ShellButton::keyPressEvent(QKeyEvent* event)
{
    const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
    const bool presses = enter || event->key() == Qt::Key_Space || event->key() == Qt::Key_Select;
    if ((m_isSpent && presses) || (enter && event->isAutoRepeat() && (m_once || !autoRepeat()))) { event->accept(); }
    else { QPushButton::keyPressEvent(event); }
}

TextButton::TextButton(const QString& text, ButtonLook look, QWidget* parent, Glyph glyph) : ShellButton(parent), m_look(look), m_glyph(glyph)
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

void TextButton::setGlyph(Glyph glyph)
{
    if (m_glyph == glyph) { return; }
    m_glyph = glyph;
    updateGeometry();
    update();
}

void TextButton::setSignOnly(bool signOnly, int side)
{
    if (m_signOnly == signOnly && m_loneSide == side) { return; }
    m_signOnly = signOnly;
    m_loneSide = side;
    updateGeometry();
    update();
}

int TextButton::signSide(bool withWord) const
{
    if (m_glyph == Glyph::None || m_look == ButtonLook::Main) { return 0; }
    const int usual = theme::current().measure(theme::measures().commandGlyph);
    return usual > 0 || withWord ? usual : m_loneSide;
}

int TextButton::widthOf(bool withWord) const
{
    const Theme& theme = theme::current();
    const int sign = signSide(withWord);
    const int rest = 2 * theme.buttonPadding(m_look) + sign;
    if (!withWord && sign > 0) { return rest; }
    return rest + int(std::lround(QFontMetricsF(theme.buttonFont(m_look)).horizontalAdvance(m_word))) + (sign > 0 ? SignGap : 0);
}

QSize TextButton::sizeHint() const
{
    return { widthOf(!m_signOnly), theme::current().buttonHeight(m_look) };
}

void TextButton::paintEvent(QPaintEvent*)
{
    const Theme& theme = theme::current();
    const ControlState state = controlState();
    const QColor ink = theme.buttonText(m_look, state);
    QPainter painter(this);
    theme.paintButton(painter, rect(), m_look, state);
    QRectF area = rect();
    const int sign = signSide(!m_signOnly);
    if (sign > 0)
    {
        const double left = (width() - sizeHint().width()) / 2.0 + theme.buttonPadding(m_look);
        drawGlyph(painter, m_glyph, QRectF(left, (height() - sign) / 2.0, sign, sign), ink);
        if (m_signOnly) { return; }
        area.setLeft(left + sign + SignGap);
    }
    painter.setFont(theme.buttonFont(m_look));
    painter.setPen(ink);
    painter.drawText(area, (sign > 0 ? Qt::AlignVCenter | Qt::AlignLeft : Qt::AlignCenter) | Qt::TextSingleLine, m_word);
}

SignButton::SignButton(Glyph glyph, const QString& accessibleName, const QString& toolTip, QWidget* parent, QSize size, int glyphSide)
    : ShellButton(parent), m_glyph(glyph), m_glyphSide(theme::current().measure(glyphSide > 0 ? glyphSide : theme::measures().signGlyph))
{
    const Theme& theme = theme::current();
    const QSize usual = size.isEmpty() ? theme.measures().sign : size;
    m_size = { theme.measure(usual.width()), theme.measure(usual.height()) };
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setTexts(accessibleName, toolTip);
}

void SignButton::setChosen(bool chosen)
{
    if (m_chosen == chosen) { return; }
    m_chosen = chosen;
    accessible::tell(*this, accessible::Change::On);
    update();
}

void SignButton::paintEvent(QPaintEvent*)
{
    const Theme& theme = theme::current();
    ControlState state = controlState();
    state.chosen = m_chosen.value_or(false);
    state.paired = m_paired;
    QPainter painter(this);
    theme.paintButton(painter, rect(), m_look, state);
    QRectF place(0, 0, m_glyphSide, m_glyphSide);
    place.moveCenter(QRectF(rect()).center());
    drawGlyph(painter, m_glyph, place, theme.buttonText(m_look, state));
}

} // namespace hub
