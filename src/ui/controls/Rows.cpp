/**
 * @file Rows.cpp
 * @brief See Rows.h.
 */
#include "ui/controls/Rows.h"

#include "ui/Format.h"
#include "ui/controls/TextBlock.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace hub
{

namespace
{

using rows::gap;

int lineHeight() { return theme::current().line(Text::Body); }
int rowPadding() { return (theme::current().measure(theme::measures().row) - lineHeight()) / 2; }
QSize toggleSize()
{
    const Theme& theme = theme::current();
    return { theme.measure(theme.measures().toggle.width()), theme.measure(theme.measures().toggle.height()) };
}
int wide(const QString& text, bool strong = false) { return int(textblock::width(text, theme::current().font(Text::Body, strong))); }

} // namespace

int rows::gap() { return theme::current().measure(10); }

int rows::textHeight(const QString& text, int width)
{
    return theme::current().measure(theme::measures().row) + (textblock::measure(text, theme::current().font(Text::Body), width).lines - 1) * lineHeight();
}

void rows::paintLabel(QPainter& painter, const QRect& row, int width, const QString& text, const QColor& colour, bool strong)
{
    painter.setPen(colour);
    textblock::paint(painter, QRectF(row.left() + Padding, row.top() + rowPadding(), width, row.height()), text,
                     theme::current().font(Text::Body, strong), lineHeight());
}

void rows::paintHover(QPainter& painter, const QRect& rect, const ControlState& state)
{
    const Colours& colours = theme::colours();
    if (state.enabled) { theme::fillRounded(painter, rect, theme::measures().rowRadius, theme::warmed(state, theme::withAlpha(colours.over, 0), colours.over, colours.key)); }
    if (state.focus) { theme::current().paintFocus(painter, rect, theme::measures().rowRadius); }
}

// ------------------------------------------------------------------------------------------------------------- switch

SwitchRow::SwitchRow(const QString& text, bool follows, QWidget* parent)
    : QCheckBox(parent), m_follows(follows), m_knob(new Tween(this, [this](double) { update(); }))
{
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    setLabel(text, {});
    connect(this, &QCheckBox::toggled, this, [this](bool on) { m_knob->go(on ? 1 : 0, theme::current().motion().move, theme::current().motion().out); });
}

void SwitchRow::setLabel(const QString& text, const QString& toolTip, const QString& accessibleName)
{
    if (m_label != text)
    {
        m_label = text;
        setText(format::menuText(text));
        updateGeometry();
        update();
    }
    if (this->accessibleName() != accessibleName) { setAccessibleName(accessibleName); }
    const QString tip = format::toolTip(toolTip);
    if (this->toolTip() != tip) { setToolTip(tip); }
}

void SwitchRow::setOn(bool on)
{
    if (isChecked() != on) { setChecked(on); }
}

void SwitchRow::nextCheckState()
{
    if (!m_follows) { QCheckBox::nextCheckState(); }
}

int SwitchRow::heightForWidth(int width) const
{
    return rows::textHeight(m_label, width - 2 * rows::Padding - gap() - toggleSize().width());
}

QSize SwitchRow::sizeHint() const
{
    return { wide(m_label) + 2 * rows::Padding + gap() + toggleSize().width(), theme::current().measure(theme::measures().row) };
}

void SwitchRow::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const ControlState state { .enabled = isEnabled(), .over = isEnabled() && underMouse(), .down = isDown(), .focus = hasFocus(), .warmth = m_warmth.value() };
    rows::paintHover(painter, rect(), state);
    const QSize toggle = toggleSize();
    rows::paintLabel(painter, rect(), width() - 2 * rows::Padding - gap() - toggle.width(), m_label, isEnabled() ? theme::colours().ink : theme::colours().quiet);
    theme::current().paintSwitch(painter, QRectF(QPointF(width() - rows::Padding - toggle.width(), rowPadding()), toggle), m_knob->value(), state);
}

// ------------------------------------------------------------------------------------------------------------- choice

OptionButton::OptionButton(const QString& text, QWidget* parent) : QRadioButton(parent), m_label(text)
{
    setText(format::menuText(text));
    setAutoExclusive(false);                            // Arrows move the focus; only Enter, Space or a click choose.
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);
}

QSize OptionButton::sizeHint() const
{
    return { wide(m_label, true) + 2 * rows::Padding + theme::current().measure(30), theme::current().measure(30) };
}

void OptionButton::mouseDoubleClickEvent(QMouseEvent* event)
{
    event->accept();
}

void OptionButton::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    rows::paintHover(painter, rect(), { .over = underMouse(), .down = isDown(), .focus = hasFocus(), .warmth = m_warmth.value() });
    const Colours& colours = theme::colours();
    const int column = theme::current().measure(20);    // Of the tick; as wide as an app's icon in the rows above.
    if (isChecked()) { drawGlyph(painter, Glyph::Check, QRectF(rows::Padding + (column - 16) / 2.0, (height() - 16) / 2.0, 16, 16), colours.ink); }
    painter.setFont(theme::current().font(Text::Body, isChecked()));
    painter.setPen(colours.ink);
    painter.drawText(rect().adjusted(rows::Padding + theme::current().measure(30), 0, 0, 0), Qt::AlignVCenter | Qt::TextSingleLine, m_label);
}

/** The row itself: label, present value, arrow. */
class ChoiceRow::Head : public ShellButton
{
public:
    Head(const QString& text, ChoiceRow* choice) : ShellButton(choice), m_choice(choice), m_label(text)
    {
        setCursor(Qt::PointingHandCursor);
        setOnce(true);                                  // A double click must not close at once what it has opened.
    }

    void setValue(const QString& value)
    {
        if (m_value == value) { return; }
        m_value = value;
        setAccessibleName(m_label);
        setAccessibleDescription(value);
        setText(format::menuText(m_label + QStringLiteral(": ") + value));
        update();
    }
    const QString& label() const { return m_label; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        rows::paintHover(painter, rect(), controlState());
        const Colours& colours = theme::colours();
        const Theme& theme = theme::current();
        const QFont font = theme.font(Text::Body);
        const int valueWidth = wide(m_value);
        const double arrow = width() - rows::Padding + theme.measure(3) - Arrow; // Its own margin is optical.
        // Switched off, there is nothing to open: only what is set stays, on the edge of the other values.
        const double right = isEnabled() ? arrow - theme.measure(6) : width() - rows::Padding;
        rows::paintLabel(painter, rect(), int(right - valueWidth - gap() - rows::Padding), m_label, isEnabled() ? colours.ink : colours.quiet);
        painter.setPen(colours.quiet);
        textblock::paint(painter, QRectF(right - valueWidth, rowPadding(), valueWidth, lineHeight()), m_value, font, lineHeight(), Qt::AlignRight);
        if (!isEnabled()) { return; }
        painter.translate(arrow + Arrow / 2.0, rowPadding() + lineHeight() / 2.0);
        painter.rotate(180.0 * m_choice->m_spread->value());
        drawGlyph(painter, Glyph::Down, QRectF(-Arrow / 2.0, -Arrow / 2.0, Arrow, Arrow), colours.quiet);
    }

private:
    static constexpr int Arrow = 14;
    ChoiceRow* m_choice;                                // The parent.
    QString m_label;
    QString m_value;
};

ChoiceRow::ChoiceRow(const QString& text, QWidget* parent)
    : QWidget(parent), m_head(new Head(text, this)), m_list(new QWidget(this)), m_spread(new Tween(this, [this](double) { place(); emit heightChanged(); }))
{
    m_list->hide();
    m_head->installEventFilter(this);
    connect(m_head, &QPushButton::clicked, this, [this] { setOpen(!m_open); });
}

void ChoiceRow::setOptions(const QStringList& options, int chosen)
{
    bool same = m_options.size() == options.size();
    for (qsizetype i = 0; same && i < options.size(); ++i) { same = m_options.at(i)->text() == format::menuText(options.at(i)); }
    if (!same)
    {
        setOpen(false);
        qDeleteAll(m_options);
        m_options.clear();
        for (const QString& option : options)
        {
            auto* button = new OptionButton(option, m_list);
            const int index = int(m_options.size());
            button->installEventFilter(this);
            connect(button, &QRadioButton::clicked, this, [this, index]
            {
                if (m_options.at(index)->hasFocus()) { m_head->setFocus(Qt::TabFocusReason); }
                setOpen(false);
                if (index != m_chosen) { emit this->chosen(index); }
            });
            m_options.append(button);
        }
        m_chosen = -1;
    }
    if (m_chosen == chosen) { return; }
    m_chosen = chosen;
    for (qsizetype i = 0; i < m_options.size(); ++i) { m_options.at(i)->setChecked(i == chosen); }
    m_head->setValue(options.value(chosen));
    place();
}

void ChoiceRow::setAvailable(bool available)
{
    if (m_head->isEnabled() == available) { return; }
    if (!available) { setOpen(false); }
    m_head->setEnabled(available);
}

void ChoiceRow::setOpen(bool open)
{
    if (m_open == open) { return; }
    m_open = open;
    if (open)
    {
        m_list->show();
        if (m_head->hasFocus() && m_chosen >= 0) { m_options.at(m_chosen)->setFocus(Qt::TabFocusReason); }
    }
    emit openChanged(open);                                 // Before it grows, so whoever places it knows why.
    m_spread->go(open ? 1 : 0, theme::current().motion().move, theme::current().motion().out, [this] { if (!m_open) { m_list->hide(); } });
}

int ChoiceRow::listHeight() const
{
    return m_options.isEmpty() ? 0 : int(m_options.size()) * m_options.front()->sizeHint().height() + 6;
}

int ChoiceRow::heightForWidth(int) const
{
    return theme::current().measure(theme::measures().row) + int(std::lround(listHeight() * m_spread->value()));
}

QSize ChoiceRow::sizeHint() const
{
    return { 200, heightForWidth(200) };
}

void ChoiceRow::resizeEvent(QResizeEvent*)
{
    place();
}

void ChoiceRow::place()
{
    const int head = theme::current().measure(theme::measures().row);
    m_head->setGeometry(0, 0, width(), head);
    m_head->update();
    m_list->setGeometry(0, head, width(), std::max(0, height() - head));
    int y = 0;
    for (OptionButton* option : std::as_const(m_options))
    {
        option->setGeometry(0, y, width(), option->sizeHint().height());
        y += option->height();
    }
}

bool ChoiceRow::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride) { return QWidget::eventFilter(watched, event); }
    const auto* key = static_cast<QKeyEvent*>(event);
    const bool escape = key->key() == Qt::Key_Escape;
    // Escape closes the list and nothing beyond it, so no shortcut of the window may take it first.
    if (event->type() == QEvent::ShortcutOverride)
    {
        if (escape && m_open) { event->accept(); }
        return false;
    }
    const bool down = key->key() == Qt::Key_Down;
    const bool up = key->key() == Qt::Key_Up;
    if (watched == m_head)
    {
        if (escape && m_open) { setOpen(false); return true; }
        if ((down || up) && key->modifiers() == Qt::NoModifier && !m_open) { setOpen(true); return true; }
        return false;
    }
    const qsizetype at = m_options.indexOf(watched);
    if (at < 0) { return false; }
    if (escape)
    {
        m_head->setFocus(Qt::TabFocusReason);
        setOpen(false);
        return true;
    }
    const qsizetype last = m_options.size() - 1;
    const qsizetype to = down ? std::min(at + 1, last) : up ? std::max<qsizetype>(at - 1, 0) : key->key() == Qt::Key_Home ? 0 : key->key() == Qt::Key_End ? last : -1;
    if (to >= 0) { m_options.at(to)->setFocus(Qt::TabFocusReason); return true; }
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
    {
        if (!key->isAutoRepeat()) { m_options.at(at)->click(); }
        return true;
    }
    if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab)
    {
        m_head->setFocus(Qt::TabFocusReason);           // Tab goes on from the row, not through the values.
        setOpen(false);
        return false;
    }
    return false;
}

// ------------------------------------------------------------------------------------------------------------ stepper

class StepperRow::Step : public SignButton
{
public:
    Step(Glyph glyph, bool first, QWidget* parent) : SignButton(glyph, {}, {}, parent, { 27, 26 }, Sign), m_sign(glyph), m_first(first)
    {
        setAutoRepeat(true);
        setAutoRepeatDelay(420);
        setAutoRepeatInterval(90);
        setRingAround();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        // Two halves of one shape: the outer corners are those of a command, the inner ones nearly square.
        const Theme& theme = theme::current();
        const ControlState state = controlState();
        const Colours& c = theme.colours();
        QPainter painter(this);
        const double radius = theme.measures().commandRadius;
        QPainterPath path;
        path.addRoundedRect(QRectF(rect()), radius, radius);
        QPainterPath inner;
        inner.addRoundedRect(QRectF(rect()).adjusted(m_first ? radius : 0, 0, m_first ? 0 : -radius, 0), 3, 3);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillPath(path.united(inner), !state.enabled ? c.over : theme::warmed(state, c.key, c.keyOver, c.keyDown));
        QRectF place(0, 0, Sign, Sign);
        place.moveCenter(QRectF(rect()).center());
        drawGlyph(painter, m_sign, place, state.enabled ? c.ink : theme::withAlpha(c.quiet, .5));
    }

private:
    static constexpr int Sign = 16;
    Glyph m_sign;
    bool m_first;
};

/** The present value. It has the ground of a command while a press sets it back. */
class StepperRow::Value : public ShellButton
{
public:
    explicit Value(QWidget* parent) : ShellButton(parent) { setRingAround(); }
    void setValue(const QString& value)
    {
        if (m_value == value) { return; }
        m_value = value;
        setText(format::menuText(value));
        update();
    }
    const QString& value() const { return m_value; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const Theme& theme = theme::current();
        if (isEnabled()) { theme.paintButton(painter, rect(), ButtonLook::Command, controlState()); }
        painter.setFont(theme.font(Text::Body));
        painter.setPen(isEnabled() ? theme.colours().ink : theme.colours().quiet);
        painter.drawText(rect().adjusted(0, 0, -theme.measure(6), 0), Qt::AlignVCenter | Qt::AlignRight | Qt::TextSingleLine, m_value);
    }

private:
    QString m_value;
};

StepperRow::StepperRow(const QString& text, bool vertical, QWidget* parent)
    : QWidget(parent), m_label(text), m_value(new Value(this)),
      m_less(new Step(vertical ? Glyph::Up : Glyph::Minus, true, this)), m_more(new Step(vertical ? Glyph::Down : Glyph::Plus, false, this))
{
    m_value->setEnabled(false);
    connect(m_less, &QPushButton::clicked, this, [this] { emit stepped(-1); });
    connect(m_more, &QPushButton::clicked, this, [this] { emit stepped(1); });
    connect(m_value, &QPushButton::clicked, this, &StepperRow::resetRequested);
}

void StepperRow::setValue(const QString& value, const QString& toolTip)
{
    const QString tip = format::toolTip(toolTip);
    if (this->toolTip() != tip) { setToolTip(tip); }
    if (m_value->value() == value) { return; }
    m_value->setValue(value);
    place();
    updateGeometry();
}

void StepperRow::setSteps(const QString& lessName, const QString& lessTip, bool canLess, const QString& moreName, const QString& moreTip, bool canMore)
{
    m_less->setTexts(lessName, lessTip);
    m_more->setTexts(moreName, moreTip);
    // At the end of the range the keyboard goes on with the other step.
    if (canLess && !m_less->isEnabled()) { m_less->setEnabled(true); }
    if (canMore && !m_more->isEnabled()) { m_more->setEnabled(true); }
    if (!canLess && m_less->hasFocus() && canMore) { m_more->setFocus(Qt::TabFocusReason); }
    if (!canMore && m_more->hasFocus() && canLess) { m_less->setFocus(Qt::TabFocusReason); }
    if (m_less->isEnabled() != canLess) { m_less->setEnabled(canLess); }
    if (m_more->isEnabled() != canMore) { m_more->setEnabled(canMore); }
}

void StepperRow::setReset(const QString& name, bool canReset)
{
    m_value->setTexts(m_value->value() + (name.isEmpty() ? QString() : QStringLiteral(", ") + name), canReset ? name : QString());
    if (m_value->isEnabled() == canReset) { return; }
    m_value->setEnabled(canReset);
    m_value->update();
}

int StepperRow::neededColumn() const
{
    return theme::current().measure(56);
}

int StepperRow::valueWidth() const
{
    return wide(m_value->value()) + 2 * theme::current().measure(6);
}

int StepperRow::labelWidth(int width) const
{
    return width - 2 * rows::Padding - std::max(m_column, neededColumn()) - 2 * gap() - wide(m_value->value());
}

void StepperRow::setColumn(int width)
{
    if (m_column == width) { return; }
    m_column = width;
    place();
}

int StepperRow::heightForWidth(int width) const
{
    return rows::textHeight(m_label, labelWidth(width));
}

QSize StepperRow::sizeHint() const
{
    return { 260, theme::current().measure(theme::measures().row) };
}

void StepperRow::resizeEvent(QResizeEvent*)
{
    place();
}

void StepperRow::place()
{
    const Theme& theme = theme::current();
    const int high = theme.measure(theme.measures().command);
    const int column = std::max(m_column, neededColumn());
    const int top = (theme.measure(theme.measures().row) - high) / 2;
    const int right = width() - rows::Padding;
    const int half = (column - 2) / 2;
    m_less->setGeometry(right - column, top, half, high);
    m_more->setGeometry(right - half, top, half, high);
    const int value = valueWidth();
    m_value->setGeometry(right - column - gap() + theme.measure(6) - value, top, value, high);
    update();
}

void StepperRow::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    rows::paintLabel(painter, rect(), labelWidth(width()), m_label, theme::colours().ink);
    for (const ShellButton* button : { static_cast<ShellButton*>(m_value), static_cast<ShellButton*>(m_less), static_cast<ShellButton*>(m_more) }) { button->paintRing(painter); }
}

} // namespace hub
