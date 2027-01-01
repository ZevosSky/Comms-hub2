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

#include <algorithm>
#include <cmath>
#include <utility>

namespace hub
{

namespace
{

using rows::gap;

int lineHeight() { return theme::current().line(Text::Body); }
int rowPadding() { return (rows::height() - lineHeight()) / 2; }
QSize toggleSize()
{
    const Theme& theme = theme::current();
    return { theme.measure(theme.measures().toggle.width()), theme.measure(theme.measures().toggle.height()) };
}
int wide(const QString& text, bool strong = false) { return int(textblock::width(text, theme::current().font(Text::Body, strong))); }

} // namespace

int rows::gap() { return theme::current().measure(10); }
int rows::height() { return theme::current().measure(theme::measures().row); }

int rows::textHeight(const QString& text, int width)
{
    return height() + (textblock::measure(text, theme::current().font(Text::Body), width).lines - 1) * lineHeight();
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

void SwitchRow::setLabel(const QString& text, const QString& toolTip)
{
    if (m_label != text)
    {
        m_label = text;
        setText(format::menuText(text));
        updateGeometry();
        update();
    }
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
    return { wide(m_label) + 2 * rows::Padding + gap() + toggleSize().width(), rows::height() };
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
    const double sign = theme::current().measure(16);
    if (isChecked()) { drawGlyph(painter, Glyph::Check, QRectF(rows::Padding + (column - sign) / 2.0, (height() - sign) / 2.0, sign, sign), colours.ink); }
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

    void setValue(const QString& value, const QString& meaning)
    {
        setAccessibleDescription(meaning.isEmpty() ? value : value + QStringLiteral(". ") + meaning);
        if (m_value == value) { return; }
        m_value = value;
        setAccessibleName(m_label);
        setText(format::menuText(m_label + QStringLiteral(": ") + value));
        update();
    }
    const QString& label() const { return m_label; }
    accessible::Painted painted() const override { return { .isOpen = m_choice->isOpen() }; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        rows::paintHover(painter, rect(), controlState());
        const Colours& colours = theme::colours();
        const Theme& theme = theme::current();
        const QFont font = theme.font(Text::Body);
        const int valueWidth = wide(m_value);
        const double side = theme.measure(14);
        const double arrow = width() - rows::Padding + theme.measure(3) - side; // Its own margin is optical.
        // Switched off, there is nothing to open: only what is set stays, on the edge of the other values.
        const double right = isEnabled() ? arrow - theme.measure(6) : width() - rows::Padding;
        rows::paintLabel(painter, rect(), int(right - valueWidth - gap() - rows::Padding), m_label, isEnabled() ? colours.ink : colours.quiet);
        painter.setPen(isEnabled() ? colours.value : colours.quiet);
        textblock::paint(painter, QRectF(right - valueWidth, rowPadding(), valueWidth, lineHeight()), m_value, font, lineHeight(), Qt::AlignRight);
        if (!isEnabled()) { return; }
        painter.translate(arrow + side / 2.0, rowPadding() + lineHeight() / 2.0);
        painter.rotate(180.0 * m_choice->m_spread->value());
        drawGlyph(painter, Glyph::Down, QRectF(-side / 2.0, -side / 2.0, side, side), colours.quiet);
    }

private:
    ChoiceRow* m_choice;                                // The parent.
    QString m_label;
    QString m_value;
};

ChoiceRow::ChoiceRow(const QString& text, QWidget* parent)
    : QWidget(parent), m_head(new Head(text, this)), m_list(new QWidget(this)), m_spread(new Tween(this, [this](double) { place(); emit heightChanged(); }))
{
    m_list->hide();
    m_list->setAccessibleName(text);
    m_head->installEventFilter(this);
    connect(m_head, &QPushButton::clicked, this, [this] { setOpen(!m_open); });
}

void ChoiceRow::setOptions(const QStringList& options, int chosen, const QString& meaning)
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
    m_head->setValue(options.value(chosen), meaning);
    if (m_chosen == chosen) { return; }
    m_chosen = chosen;
    for (qsizetype i = 0; i < m_options.size(); ++i) { m_options.at(i)->setChecked(i == chosen); }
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
    emit openChanged(open);                                 // Before it grows, so whoever places it knows why, or closes it again.
    if (m_open != open) { return; }
    accessible::tell(*m_head, accessible::Change::Open);
    if (open)
    {
        m_list->show();
        if (m_head->hasFocus() && m_chosen >= 0) { m_options.at(m_chosen)->setFocus(Qt::TabFocusReason); }
    }
    m_spread->go(open ? 1 : 0, theme::current().motion().move, theme::current().motion().out, [this] { if (!m_open) { m_list->hide(); } });
}

int ChoiceRow::listHeight() const
{
    return m_options.isEmpty() ? 0 : int(m_options.size()) * m_options.front()->sizeHint().height() + 6;
}

int ChoiceRow::heightForWidth(int) const
{
    return rows::height() + int(std::lround(listHeight() * m_spread->value()));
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
    const int head = rows::height();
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
    Step(Glyph glyph, bool first, QWidget* parent)
        : SignButton(glyph, {}, {}, parent, { theme::measures().step > 0 ? theme::measures().step : 27, theme::measures().command }, 16)
    {
        setLook(first ? ButtonLook::Less : ButtonLook::More);
        setAutoRepeat(true);
        setAutoRepeatDelay(420);
        setAutoRepeatInterval(90);
        setRingAround();
        setPaired();
    }
};

/** The present value. It looks like a command while a press sets it back. */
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
    void setButton(bool isButton) { m_isButton = isButton; }
    accessible::Painted painted() const override { return { .isText = !m_isButton }; }
    QSize sizeHint() const override { return { widthOf(m_value, isEnabled()), theme::current().buttonHeight(ButtonLook::Command) }; }
    static int widthOf(const QString& value, bool canReset)
    {
        const int sign = canReset ? theme::current().measure(theme::measures().commandGlyph) : 0;
        return wide(value) + 2 * theme::current().measure(6) + (sign > 0 ? sign + SignGap : 0);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const Theme& theme = theme::current();
        const int padding = theme.measure(6);
        if (isEnabled())
        {
            theme.paintButton(painter, rect(), ButtonLook::Command, controlState());
            if (const int sign = theme.measure(theme.measures().commandGlyph); sign > 0) { drawGlyph(painter, Glyph::Undo, QRectF(padding, (height() - sign) / 2.0, sign, sign), theme.colours().ink); }
        }
        painter.setFont(theme.font(Text::Body));
        painter.setPen(isEnabled() ? theme.colours().ink : theme.colours().value);
        painter.drawText(rect().adjusted(0, 0, -padding, 0), Qt::AlignVCenter | Qt::AlignRight | Qt::TextSingleLine, m_value);
    }

private:
    static constexpr int SignGap = 6;
    QString m_value;
    bool m_isButton = false;                            ///< A press can set it back, if not always.
};

StepperRow::StepperRow(const QString& text, bool vertical, QWidget* parent)
    : QWidget(parent), m_label(text), m_value(new Value(this)),
      m_less(new Step(vertical ? Glyph::Previous : Glyph::Minus, true, this)), m_more(new Step(vertical ? Glyph::Next : Glyph::Plus, false, this))
{
    m_value->setEnabled(false);
    setAccessibleName(text);
    m_value->setAccessibleDescription(text);
    connect(m_less, &QPushButton::clicked, this, [this] { m_isAsked = true; emit stepped(-1); });
    connect(m_more, &QPushButton::clicked, this, [this] { m_isAsked = true; emit stepped(1); });
    connect(m_value, &QPushButton::clicked, this, [this] { m_isAsked = true; emit resetRequested(); });
}

void StepperRow::setValue(const QString& value, const QString& toolTip)
{
    const QString tip = format::toolTip(toolTip);
    if (this->toolTip() != tip) { setToolTip(tip); }
    if (m_value->value() == value) { return; }
    m_value->setValue(value);
    if (std::exchange(m_isAsked, false)) { theme::announce(this, value, false); } // Whoever pressed is on the sign, and that says nothing new.
    place();
    updateGeometry();
}

void StepperRow::setSteps(const QString& lessName, const QString& lessTip, bool canLess, const QString& moreName, const QString& moreTip, bool canMore)
{
    m_less->setTexts(lessName, lessTip);
    m_more->setTexts(moreName, moreTip);
    // "Lower" alone could be anything. A tip that says more than the name is what they are to hear.
    m_less->setAccessibleDescription(lessTip == lessName ? m_label : QString());
    m_more->setAccessibleDescription(moreTip == moreName ? m_label : QString());
    m_less->setUseful(canLess);                         // At the end of the range the keyboard stays. The other step would lead back.
    m_more->setUseful(canMore);
}

void StepperRow::setReset(const QString& name, bool canReset)
{
    m_value->setTexts(m_value->value() + (name.isEmpty() ? QString() : QStringLiteral(", ") + name), canReset ? name : QString());
    m_value->setButton(!name.isEmpty());
    if (m_value->isEnabled() == canReset) { return; }
    m_value->setEnabled(canReset);
    place();
}

int StepperRow::neededColumn() const
{
    // Two buttons side by side as wide as the column, or signs of a fixed size at the row's edge.
    const Theme& theme = theme::current();
    const Measures& measures = theme.measures();
    return measures.step > 0 ? 2 * theme.measure(measures.step) + 2 - std::min(theme.measure(measures.stepReach), rows::Padding) : theme.measure(56);
}

int StepperRow::leastWidth(const QString& value) const
{
    return Value::widthOf(value, true) - theme::current().measure(6) + gap() + std::max(m_column, neededColumn()) + rows::Padding;
}

int StepperRow::labelWidth(int width) const
{
    return width - 2 * rows::Padding - std::max(m_column, neededColumn()) - 2 * gap() - (m_value->sizeHint().width() - 2 * theme::current().measure(6));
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
    return { 260, rows::height() };
}

void StepperRow::resizeEvent(QResizeEvent*)
{
    place();
}

void StepperRow::place()
{
    const Theme& theme = theme::current();
    const Measures& measures = theme.measures();
    const int high = theme.buttonHeight(ButtonLook::Command);
    const int column = std::max(m_column, neededColumn());
    const int top = (rows::height() - high) / 2;
    const int right = width() - rows::Padding;
    const int half = measures.step > 0 ? theme.measure(measures.step) : (column - 2) / 2;
    const int edge = measures.step > 0 ? right + std::min(theme.measure(measures.stepReach), rows::Padding) : right;
    m_less->setGeometry(measures.step > 0 ? edge - 2 * half - 2 : right - column, top, half, high);
    m_more->setGeometry(edge - half, top, half, high);
    const int value = m_value->sizeHint().width();
    m_value->setGeometry(right - column - gap() + theme.measure(6) - value, top, value, high);
    update();
}

void StepperRow::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    rows::paintLabel(painter, rect(), labelWidth(width()), m_label, theme::colours().ink);
    if (theme::current().hasShelves()) { theme::current().paintShelf(painter, theme::current().shelfOf(m_less->geometry(), m_more->geometry(), true)); }
    for (const ShellButton* button : { static_cast<ShellButton*>(m_value), static_cast<ShellButton*>(m_less), static_cast<ShellButton*>(m_more) }) { button->paintRing(painter); }
}

} // namespace hub
