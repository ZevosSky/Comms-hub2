/**
 * @file PanelRows.cpp
 * @brief See PanelRows.h. The controls themselves are in controls/Rows.h.
 */
#include "ui/panel/PanelRows.h"

#include "ui/Format.h"
#include "ui/Motion.h"
#include "ui/controls/Rows.h"
#include "ui/controls/Text.h"
#include "ui/controls/TextBlock.h"
#include "ui/controls/WordChoice.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace hub
{

using panel::Item;
using panel::Kind;

void PanelRow::render(const Item& item)
{
    if (m_item == item) { return; }
    m_item = item;
    fill(item);
    updateGeometry();
}

namespace
{

using rows::gap;

int reach() { return theme::current().measure(theme::measures().commandReach); }

/** The sign of a command, where the theme shows one. */
Glyph glyphOf(panel::Verb verb)
{
    using panel::Verb;
    switch (verb)
    {
    case Verb::Reload: return Glyph::Reload;
    case Verb::Edit: return Glyph::Edit;
    case Verb::OpenInBrowser:
    case Verb::OpenUpdate: return Glyph::External;
    case Verb::Hide: return Glyph::Hide;
    case Verb::Show: return Glyph::Show;
    case Verb::Remove: return Glyph::Trash;
    case Verb::ResetPermissions: return Glyph::Undo;
    case Verb::Sleep: return Glyph::Moon;
    case Verb::TestAlert: return Glyph::Send;
    case Verb::CheckForUpdates: return Glyph::Sync;
    default: return Glyph::None;
    }
}

bool isApp(Kind kind) { return kind == Kind::App || kind == Kind::RestingApp; }

/** Text, count, small text and figure of one row, placed. The small text goes below as a whole when it does not fit. */
class RowText
{
public:
    /** `before`: room for an icon. `after`: room for the command column. */
    RowText(const Item& item, const RowLook& look, int width, int before, int after)
        : m_item(item), m_look(look), m_name(isApp(item.kind) ? look.name : Text::Body), m_answer(item.megabytes < 0 ? look.answer : m_name), m_strong(!item.badge.isEmpty())
    {
        const Theme& theme = theme::current();
        const int line = theme.line(m_name);
        const int free = theme.measure(standsInColumns(item) ? look.resting : isApp(item.kind) ? look.app : theme.measures().row) - line;
        m_pad = free / 2;
        m_left = rows::Padding + before;
        m_right = width - rows::Padding - after;
        const double value = item.value.isEmpty() ? 0 : textblock::width(item.value, answerFont());
        double end = m_right;
        const textblock::Extent alone = textblock::measure(item.text, theme.font(m_name, m_strong), std::max(20.0, end - m_left));
        // A figure keeps its place beside the name; a longer answer goes below it.
        m_valueBelow = value > 0 && item.megabytes < 0 && alone.width + gap() + value > end - m_left;
        if (value > 0 && !m_valueBelow) { end -= value + gap(); }
        m_width = std::max(20.0, end - m_left);

        const textblock::Extent name = textblock::measure(item.text, theme.font(m_name, m_strong), m_width);
        m_nameLines = name.lines;
        int y = m_pad + (name.lines - 1) * line;
        const int space = theme.measure(isApp(item.kind) ? look.space : look.factSpace);
        double x = name.lastWidth + space;
        m_natural = name.width;
        if (!item.badge.isEmpty())
        {
            const QSizeF count = look.countIsWord ? QSizeF(textblock::width(item.badge, theme.font(m_name, true)), line) : theme.countSize(item.badge);
            if (x + count.width() > m_width) { x = 0; y += line; }
            // Its digits stand on the line of the name.
            m_count = QRectF(QPointF(m_left + x, y + std::floor((line - count.height()) / 2)), count);
            x += count.width() + space;
            m_natural = std::max(m_natural, x - space);
        }
        y += line;
        if (!item.detail.isEmpty())
        {
            const double detail = textblock::width(item.detail, theme.font(Text::Small));
            // Beside the name it stands on the name's baseline, and below it there as well.
            const int down = drop(theme.font(Text::Small), Text::Small);
            if (x + detail <= m_width)
            {
                m_detail = QRectF(m_left + x, y - line + down, detail + 1, theme.line(Text::Small));
                m_natural = std::max(m_natural, x + detail);
            }
            else
            {
                const int lines = textblock::measure(item.detail, theme.font(Text::Small), m_width).lines;
                m_detail = QRectF(m_left, y + down, m_width, lines * theme.line(Text::Small));
                y += down + lines * theme.line(Text::Small);
            }
        }
        if (m_valueBelow)
        {
            const int lines = textblock::measure(item.value, theme.font(Text::Small), m_right - m_left).lines;
            m_value = QRectF(m_left, y, m_right - m_left, lines * theme.line(Text::Small));
            y += lines * theme.line(Text::Small);
        }
        m_height = y + free - m_pad;
    }

    int height() const { return m_height; }
    int top() const { return m_pad; }                       ///< Of the first line, and of the icon beside it.
    int baseline() const { return m_pad + textblock::baseline(theme::current().font(m_name), theme::current().line(m_name)); }
    double natural() const { return m_natural; }            ///< Width of what it says, as it is placed.

    void paint(QPainter& painter) const
    {
        const Theme& theme = theme::current();
        const Colours& c = theme.colours();
        const int line = theme.line(m_name);
        const bool app = isApp(m_item.kind);
        const bool itself = app && !m_item.service;
        const bool hidden = m_item.kind == Kind::RestingApp && !m_item.command.text.isEmpty();
        painter.setPen(itself || (hidden && m_look.hiddenQuiet) ? c.quiet : c.ink);
        textblock::paint(painter, QRectF(m_left, m_pad, m_width, m_nameLines * line), m_item.text, theme.font(m_name, m_strong), line);
        if (!m_item.badge.isEmpty() && !m_look.countIsWord) { theme.paintCount(painter, m_count, m_item.badge, {}); }
        else if (!m_item.badge.isEmpty())
        {
            painter.setPen(c.bad);
            textblock::paint(painter, m_count, m_item.badge, theme.font(m_name, true), line);
        }
        painter.setPen(m_item.trouble ? c.bad : c.quiet);
        if (!m_item.detail.isEmpty()) { textblock::paint(painter, m_detail, m_item.detail, theme.font(Text::Small), theme.line(Text::Small)); }
        if (m_item.value.isEmpty()) { return; }
        painter.setPen(m_item.megabytes < 0 ? c.quiet : itself ? c.*m_look.own : c.ink);
        if (m_valueBelow) { textblock::paint(painter, m_value, m_item.value, theme.font(Text::Small), theme.line(Text::Small)); }
        else
        {
            const QRectF place(m_left, m_pad + drop(answerFont(), m_answer), m_right - m_left, theme.line(m_answer));
            textblock::paint(painter, place, m_item.value, answerFont(), theme.line(m_answer), Qt::AlignRight);
        }
    }

private:
    QFont answerFont() const { return m_item.megabytes < 0 ? theme::current().font(m_answer) : theme::current().figureFont(m_answer); }

    /** How much lower a line of this font begins than the name's, for both to stand on one baseline. */
    int drop(const QFont& font, Text text) const
    {
        const Theme& theme = theme::current();
        return textblock::baseline(theme.font(m_name), theme.line(m_name)) - textblock::baseline(font, theme.line(text));
    }

    const Item& m_item;
    const RowLook& m_look;
    Text m_name;
    Text m_answer;
    bool m_strong;
    int m_pad, m_left, m_right, m_nameLines, m_height;
    double m_width, m_natural;
    bool m_valueBelow;
    QRectF m_count, m_detail, m_value;
};

/** The whole row in words, for screen readers. */
QString spoken(const Item& item)
{
    QStringList parts { item.text };
    if (!item.badgeText.isEmpty()) { parts.append(item.badgeText); }
    if (!item.detail.isEmpty()) { parts.append(item.detail); }
    if (!item.value.isEmpty()) { parts.append(item.megabytes >= 0 ? item.value + QStringLiteral(" MB") : item.value); }
    return parts.join(QStringLiteral(", "));
}

// ------------------------------------------------------------------------------------------------- text and a command

/** An app, or a fact about the program: its text, a figure or answer, and perhaps a command. */
class TextRow : public PanelRow
{
public:
    TextRow(const Item& item, const RowLook& look, QWidget* parent)
        : PanelRow(item, parent), m_look(look), m_isApp(isApp(item.kind)), m_command(new TextButton({}, ButtonLook::Command, this)),
          m_rest(new Tween(this, [this](double) { update(); }))
    {
        m_command->setRingAround();
        m_rest->jump(item.kind == Kind::RestingApp ? 1 : 0);
        connect(m_command, &QPushButton::clicked, this, [this] { if (this->item().command.enabled) { emit triggered(this->item().command.action); } });
        fill(item);
    }

    int neededColumn() const override { return m_isApp && !item().command.text.isEmpty() ? m_command->sizeHint().width() - 2 * reach() : 0; }
    void setColumn(int width) override
    {
        if (m_column == width) { return; }
        m_column = width;
        place();
        update();
    }
    QWidget* command() const override { return m_isApp && !item().command.text.isEmpty() ? m_command : nullptr; }
    int heightForWidth(int width) const override { return text(width).height(); }
    QSize sizeHint() const override
    {
        const RowText all = text(QWIDGETSIZE_MAX);
        return { int(std::ceil(all.natural())) + before() + 2 * rows::Padding, all.height() };
    }
    void setGround(const QColor& colour) override
    {
        if (m_ground == colour) { return; }
        m_ground = colour;
        update();
    }

protected:
    void fill(const Item& item) override
    {
        m_rest->go(item.kind == Kind::RestingApp ? 1 : 0, theme::current().motion().slide, theme::current().motion().out);
        // Something to press is a button, and only that: a screen reader should not offer what does nothing.
        const bool opens = item.action.verb != panel::Verb::None;
        if (opens && !m_open)
        {
            m_open = new Whole(this);
            m_open->lower();
            connect(m_open, &QPushButton::clicked, this, [this] { emit triggered(this->item().action); });
        }
        if (!opens && !m_text)
        {
            m_text = new Still(this);
            m_text->lower();                                // Below the command, or it takes the clicks meant for that.
        }
        if (m_open) { m_open->setVisible(opens); m_open->setTexts(spoken(item), item.tip); m_open->update(); }
        if (m_text)
        {
            m_text->setVisible(!opens);
            m_text->setText(spoken(item));
            m_text->setToolTip(format::toolTip(item.tip));
            m_text->update();
        }
        const panel::Command& command = item.command;
        if (!command.text.isEmpty())
        {
            m_command->setWord(command.text);
            m_command->setGlyph(glyphOf(command.action.verb));
            m_command->setTexts(command.accessibleName.isEmpty() ? command.text : command.accessibleName, command.tip);
            m_command->setOnce(m_isApp);
            // Where the keyboard is it stays: from a button that goes off Qt hands the focus on, perhaps to a switch.
            m_command->setEnabled(command.enabled || window()->focusWidget() == m_command);
        }
        m_command->setVisible(!command.text.isEmpty());
        place();
    }

    void resizeEvent(QResizeEvent*) override { place(); }
    void paintEvent(QPaintEvent*) override
    {
        if (groundWidth() == width()) { return; }           // Then the ground, which is above, does it.
        QPainter painter(this);
        m_command->paintRing(painter);
    }

private:
    class Whole : public ShellButton
    {
    public:
        explicit Whole(TextRow* row) : ShellButton(row), m_row(*row) { setCursor(Qt::PointingHandCursor); }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter painter(this);
            m_row.paint(painter, controlState());
        }

    private:
        TextRow& m_row;                                     ///< The parent.
    };

    class Still : public QLabel
    {
    public:
        explicit Still(TextRow* row) : QLabel(row), m_row(*row) { setTextFormat(Qt::PlainText); }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter painter(this);
            m_row.paint(painter, {});
        }

    private:
        TextRow& m_row;                                     ///< The parent.
    };

    void paint(QPainter& painter, ControlState state)
    {
        const Theme& theme = theme::current();
        const QRect ground(0, 0, groundWidth(), height());
        if (m_ground.isValid() || (item().open && m_look.openGround)) { theme::fillRounded(painter, ground, theme.measures().rowRadius, m_ground.isValid() ? m_ground : theme.colours().chosen); }
        if (item().open && !m_look.openGround) { state.warmth = 0; }
        rows::paintHover(painter, ground, state);
        const RowText text = this->text(width());
        if (item().service && m_look.icon > 0)
        {
            const QRectF place(rows::Padding, text.top(), side(), side());
            // Between awake and asleep both pictures lie over each other.
            const double rest = m_rest->value();
            for (const bool resting : { false, true })
            {
                painter.setOpacity(resting ? rest : 1 - rest);
                if (painter.opacity() > 0) { paintServiceIcon(painter, place, *item().service, theme.iconLook(resting)); }
            }
            painter.setOpacity(1);
        }
        text.paint(painter);
        if (ground.width() == width()) { m_command->paintRing(painter); }
    }

    RowText text(int width) const { return RowText(item(), m_look, width, before(), after()); }
    int side() const { return theme::current().measure(m_look.icon); }
    int before() const { return m_isApp && m_look.icon > 0 ? side() + gap() : 0; }
    int commandWidth() const { return item().command.text.isEmpty() ? 0 : std::max(m_column, m_command->sizeHint().width() - 2 * reach()); }
    int after() const
    {
        if (item().kind == Kind::App) { return m_column + gap(); } // Also without a command, for the column of figures.
        return commandWidth() == 0 ? 0 : commandWidth() + gap();
    }

    /** Up to where the row is one thing to press. */
    int groundWidth() const { return m_look.wholeRow || !m_isApp || after() == 0 ? width() : width() - rows::Padding - after() + reach(); }

    void place()
    {
        const QRect ground(0, 0, groundWidth(), height());
        for (QWidget* whole : { static_cast<QWidget*>(m_open), static_cast<QWidget*>(m_text) }) { if (whole) { whole->setGeometry(ground); } }
        // The word of the command stands on the line of the name.
        const QSize size(m_look.evenCommands ? commandWidth() + 2 * reach() : m_command->sizeHint().width(), m_command->sizeHint().height());
        const int top = text(width()).baseline() - textblock::baseline(theme::current().buttonFont(ButtonLook::Command), size.height());
        m_command->setGeometry(QRect({ width() - rows::Padding + reach() - size.width(), top }, size));
    }

    const RowLook m_look;
    bool m_isApp;
    int m_column = 0;
    Whole* m_open = nullptr;                                // Children, owned by Qt's parent link.
    Still* m_text = nullptr;
    TextButton* m_command;
    Tween* m_rest;                                          ///< From awake (0) to asleep (1): the strength of the icon.
    QColor m_ground;
};

// --------------------------------------------------------------------------------------------------- the open app

class HeaderRow : public PanelRow
{
public:
    HeaderRow(const Item& item, const RowLook& look, QWidget* parent)
        : PanelRow(item, parent), m_picture(look.picture > 0 ? new AppPicture(theme::current().measure(look.picture), this) : nullptr), m_name(new Label(Text::Title, &Colours::ink, this, true)),
          m_detail(new Label(Text::Small, &Colours::quiet, this)), m_value(new Label(Text::Small, &Colours::quiet, this))
    {
        fill(item);
    }

    int heightForWidth(int width) const override { return place(width, false); }

protected:
    void fill(const Item& item) override
    {
        if (m_picture && item.service) { m_picture->setService(*item.service); }
        m_name->setPlain(item.text);
        m_detail->setPlain(item.detail);
        m_detail->setToolTip(format::toolTip(item.tip));
        m_value->setPlain(item.value);
        m_value->setColour(item.trouble ? &Colours::bad : &Colours::quiet);
        place(width(), true);
    }
    void resizeEvent(QResizeEvent*) override { place(width(), true); }

private:
    int place(int width, bool apply) const
    {
        const int left = m_picture ? m_picture->width() + 12 : 0;
        const int above = theme::current().measure(6);
        int y = 0;
        for (Label* label : { m_name, m_detail, m_value })
        {
            const int height = label->heightForWidth(std::max(20, width - left));
            if (apply) { label->setGeometry(left, y, width - left, height); }
            y += height;
        }
        if (!m_picture) { return y; }
        if (apply) { m_picture->move(0, above); }
        return std::max(y, above + m_picture->height());
    }

    AppPicture* m_picture;                                  // Children, owned by Qt's parent link. Null: the theme shows none.
    Label* m_name;
    Label* m_detail;
    Label* m_value;
};

class CommandRow : public PanelRow
{
public:
    CommandRow(const Item& item, QWidget* parent) : PanelRow(item, parent), m_button(new TextButton({}, ButtonLook::Command, this))
    {
        m_button->setRingAround();
        connect(m_button, &QPushButton::clicked, this, [this] { emit triggered(this->item().command.action); });
        fill(item);
    }

    /** With room for the ring of the keyboard's focus on every side, so commands beside each other overlap a little. */
    static constexpr int Room = ShellButton::RingRoom;
    QSize sizeHint() const override { return m_button->sizeHint() + QSize(2 * Room, 2 * Room); }
    int heightForWidth(int) const override { return sizeHint().height(); }

protected:
    void fill(const Item& item) override
    {
        const panel::Command& command = item.command;
        m_button->setWord(command.text);
        m_button->setGlyph(glyphOf(command.action.verb));
        m_button->setTexts(command.accessibleName.isEmpty() ? command.text : command.accessibleName, command.tip);
        // The second click of a double click would hide the app that takes its place.
        m_button->setOnce(command.action.verb == panel::Verb::Hide);
        m_button->setEnabled(command.enabled);
    }
    void resizeEvent(QResizeEvent*) override { m_button->setGeometry(rect().adjusted(Room, Room, -Room, -Room)); }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        m_button->paintRing(painter);
    }

private:
    TextButton* m_button;                                   // A child.
};

// ------------------------------------------------------------------------------------------------------- settings

/** One control over the whole row. */
template <typename Control>
class ControlRow : public PanelRow
{
public:
    ControlRow(const Item& item, Control* control, QWidget* parent) : PanelRow(item, parent), m_control(control) { control->setParent(this); }
    int heightForWidth(int width) const override { return m_control->heightForWidth(width); }

protected:
    void resizeEvent(QResizeEvent*) override { m_control->setGeometry(rect()); }
    Control* m_control;                                     // A child.
};

class SwitchItem : public ControlRow<SwitchRow>
{
public:
    SwitchItem(const Item& item, QWidget* parent) : ControlRow(item, new SwitchRow(item.text, true, nullptr), parent)
    {
        connect(m_control, &QCheckBox::clicked, this, [this] { emit triggered(this->item().action); });
        fill(item);
    }

protected:
    void fill(const Item& item) override
    {
        m_control->setLabel(item.text, item.tip);
        m_control->setOn(item.on);
        m_control->setEnabled(item.enabled);
    }
};

class ChoiceItem : public ControlRow<ChoiceRow>
{
public:
    ChoiceItem(const Item& item, QWidget* parent) : ControlRow(item, new ChoiceRow(item.text, nullptr), parent)
    {
        connect(m_control, &ChoiceRow::chosen, this, [this](int option) { emit triggered(this->item().choose(option)); });
        connect(m_control, &ChoiceRow::heightChanged, this, &PanelRow::heightChanged);
        connect(m_control, &ChoiceRow::openChanged, this, &PanelRow::listToggled);
        fill(item);
    }
    void closeList() override { m_control->setOpen(false); }

protected:
    void fill(const Item& item) override
    {
        QStringList options;
        for (const panel::Option& option : item.options) { options.append(option.text); }
        m_control->setOptions(options, item.chosen);
        m_control->setAvailable(item.enabled);
    }
};

/** The same choice with all its values in sight. */
class WordItem : public ControlRow<WordChoice>
{
public:
    WordItem(const Item& item, QWidget* parent) : ControlRow(item, new WordChoice(item.text, nullptr), parent)
    {
        connect(m_control, &WordChoice::chosen, this, [this](int option) { emit triggered(this->item().choose(option)); });
        fill(item);
    }

protected:
    void fill(const Item& item) override
    {
        QStringList words, names;
        for (const panel::Option& option : item.options)
        {
            words.append(option.brief.isEmpty() ? option.text : option.brief);
            names.append(option.text);
        }
        m_control->setWords(words, names, item.unit);
        m_control->setChosen(item.chosen);
        m_control->setAvailable(item.enabled);
    }
};

class StepperItem : public ControlRow<StepperRow>
{
public:
    StepperItem(const Item& item, QWidget* parent)
        : ControlRow(item, new StepperRow(item.text, item.less.action.verb == panel::Verb::Move, nullptr), parent)
    {
        connect(m_control, &StepperRow::stepped, this, [this](int direction) { emit triggered(direction < 0 ? this->item().less.action : this->item().more.action); });
        connect(m_control, &StepperRow::resetRequested, this, [this] { emit triggered(this->item().reset.action); });
        fill(item);
    }
    int neededColumn() const override { return m_control->neededColumn(); }
    void setColumn(int width) override { m_control->setColumn(width); }

protected:
    void fill(const Item& item) override
    {
        const auto tip = [](const panel::Command& command) { return command.tip.isEmpty() ? command.text : command.tip; };
        m_control->setValue(item.value, item.tip);
        m_control->setSteps(item.less.text, tip(item.less), item.less.enabled, item.more.text, tip(item.more), item.more.enabled);
        m_control->setReset(item.reset.text, item.reset.enabled && !item.reset.text.isEmpty());
    }
};

class NoteRow : public ControlRow<Label>
{
public:
    NoteRow(const Item& item, QWidget* parent) : ControlRow(item, new Label(Text::Body, &Colours::quiet, nullptr), parent) { fill(item); }

protected:
    void fill(const Item& item) override { m_control->setPlain(item.text); }
};

} // namespace

bool standsInColumns(const Item& item) { return item.kind == Kind::RestingApp && item.command.text.isEmpty(); }

bool canShow(const PanelRow& row, const Item& item)
{
    return row.item().kind == item.kind || (isApp(row.item().kind) && isApp(item.kind));
}

PanelRow* makePanelRow(const Item& item, const RowLook& look, QWidget* parent)
{
    switch (item.kind)
    {
    case Kind::AppHeader: return new HeaderRow(item, look, parent);
    case Kind::Command: return new CommandRow(item, parent);
    case Kind::Switch: return new SwitchItem(item, parent);
    case Kind::Choice: return look.wordChoice ? static_cast<PanelRow*>(new WordItem(item, parent)) : new ChoiceItem(item, parent);
    case Kind::Stepper: return new StepperItem(item, parent);
    case Kind::Fact:
    case Kind::App:
    case Kind::RestingApp: return new TextRow(item, look, parent);
    case Kind::Note: break;
    }
    return new NoteRow(item, parent);
}

} // namespace hub
