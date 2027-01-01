/**
 * @file WordChoice.cpp
 * @brief See WordChoice.h.
 */
#include "ui/controls/WordChoice.h"

#include "ui/Format.h"
#include "ui/controls/Drop.h"
#include "ui/controls/Rows.h"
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

constexpr int Across = 7;                               // A word can be pressed this far around it: half of the gap to the next one.
constexpr int Along = 4;
constexpr int RingGap = 6;                              // From the word to the outside of the ring.
constexpr int LineGap = 2;
constexpr int LabelGap = 7;                             // Below the label, when the words stand there: the drop keeps off it.
constexpr int DropAcross = 7;                           // From the word to the edge of its drop.
constexpr int DropAlong = 3;

int lineHeight() { return theme::current().line(Text::Body); }
double dropRadius() { return lineHeight() / 2.0 + DropAlong; }

} // namespace

class WordChoice::Word : public QRadioButton
{
public:
    Word(const QString& word, const QString& name, WordChoice* choice) : QRadioButton(choice), m_choice(*choice), m_word(word)
    {
        setText(format::menuText(word));
        setAccessibleName(name);
        setAccessibleDescription(choice->m_label);
        setAutoExclusive(false);                        // The choice decides, not the click.
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover);
        setCursor(Qt::PointingHandCursor);
    }

    const QString& word() const { return m_word; }
    /** That of the strong word, so that no other moves when this one is chosen. */
    int wide() const { return std::max(theme::current().measure(14), int(std::ceil(textblock::width(m_word, theme::current().font(Text::Body, true))))); }
    void paintWord(QPainter& painter, const QRectF& rect) const
    {
        const Colours& c = theme::colours();
        QColor ink = isChecked() ? isEnabled() ? c.ink : c.quiet : theme::mix(c.quiet, c.ink, std::min(m_warmth.value(), 1.0));
        if (!isEnabled() && !isChecked()) { ink = theme::withAlpha(ink, .65); }
        painter.setPen(ink);
        textblock::paint(painter, rect.adjusted(Across, Along, -Across, -Along), m_word, theme::current().font(Text::Body, isChecked()), lineHeight(), Qt::AlignHCenter, 1);
    }

    void setOn(bool on)
    {
        setChecked(on);
        setCursor(on ? Qt::ArrowCursor : Qt::PointingHandCursor);
        setFocusPolicy(on ? Qt::TabFocus : Qt::NoFocus);
    }

protected:
    bool hitButton(const QPoint& position) const override { return rect().contains(position); }
    void nextCheckState() override {}
    void focusInEvent(QFocusEvent* event) override { QRadioButton::focusInEvent(event); m_choice.update(); }
    void focusOutEvent(QFocusEvent* event) override { QRadioButton::focusOutEvent(event); m_choice.update(); }

    void keyPressEvent(QKeyEvent* event) override
    {
        const int at = int(m_choice.m_words.indexOf(this));
        const int last = int(m_choice.m_words.size()) - 1;
        switch (event->key())
        {
        case Qt::Key_Left:
        case Qt::Key_Up: m_choice.step(std::max(at - 1, 0)); break;
        case Qt::Key_Right:
        case Qt::Key_Down: m_choice.step(std::min(at + 1, last)); break;
        case Qt::Key_Home: m_choice.step(0); break;
        case Qt::Key_End: m_choice.step(last); break;
        default: QRadioButton::keyPressEvent(event); break;
        }
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        paintWord(painter, rect());
    }

private:
    WordChoice& m_choice;                               ///< The parent.
    QString m_word;
    Warmth m_warmth { this };
};

WordChoice::WordChoice(const QString& text, QWidget* parent) : QWidget(parent), m_label(text)
{
    setAccessibleName(text);
    if (!theme::current().hasDrops()) { return; }
    m_drop = new Drop(this, dropRadius(), [this](QPainter& painter)
    {
        for (const Word* word : std::as_const(m_words)) { word->paintWord(painter, word->geometry()); }
    });
}

void WordChoice::setWords(const QStringList& words, const QStringList& names, const QString& unit)
{
    bool same = m_words.size() == words.size() && m_unit == unit;
    for (qsizetype i = 0; same && i < words.size(); ++i) { same = m_words.at(i)->word() == words.at(i) && m_words.at(i)->accessibleName() == names.at(i); }
    if (same) { return; }
    if (m_drop) { m_drop->stop(); }
    qDeleteAll(m_words);
    m_words.clear();
    m_unit = unit;
    m_chosen = -1;
    for (qsizetype i = 0; i < words.size(); ++i)
    {
        auto* word = new Word(words.at(i), names.at(i), this);
        word->setEnabled(m_available);
        connect(word, &QRadioButton::clicked, this, [this, option = int(i)] { if (option != m_chosen) { emit this->chosen(option); } });
        m_words.append(word);
    }
    if (!m_words.isEmpty()) { m_words.front()->setFocusPolicy(Qt::TabFocus); }
    place(width(), true);
    updateGeometry();
}

void WordChoice::setChosen(int option, const QString& meaning)
{
    // Before the focus goes there, or the old one is read out.
    for (qsizetype i = 0; i < m_words.size(); ++i)
    {
        m_words.at(i)->setAccessibleDescription(i != option || meaning.isEmpty() ? m_label : m_label + QStringLiteral(". ") + meaning);
    }
    if (m_chosen == option || option < 0 || option >= m_words.size()) { return; }
    Word* before = m_chosen >= 0 ? m_words.at(m_chosen) : m_words.front();
    Word* now = m_words.at(option);
    const int from = std::exchange(m_chosen, option);
    const bool hadFocus = std::ranges::any_of(m_words, [](const Word* word) { return word->hasFocus(); });
    now->setOn(true);
    if (m_drop && from >= 0) { m_drop->go(dropOf(from), dropOf(option)); }
    update();
    if (now == before) { return; }
    if (hadFocus) { now->setFocus(Qt::TabFocusReason); }
    before->setOn(false);
}

void WordChoice::step(int option)
{
    // The focus follows when the choice has changed; a refused one leaves both where they are.
    if (option != m_chosen) { emit chosen(option); }
}

void WordChoice::setAvailable(bool available)
{
    if (m_available == available) { return; }
    m_available = available;
    for (Word* word : std::as_const(m_words)) { word->setEnabled(available); }
    update();
}

int WordChoice::place(int width, bool apply) const
{
    const Theme& theme = theme::current();
    const int gap = theme.measure(14);
    const int line = lineHeight();
    const int free = rows::height() - line;
    const int text = width - 2 * rows::Padding;
    const int unit = m_unit.isEmpty() ? 0 : theme.measure(5) + int(std::ceil(textblock::width(m_unit, theme.font(Text::Small))));
    int all = unit - gap;
    for (const Word* word : m_words) { all += word->wide() + gap; }
    const double label = textblock::width(m_label, theme.font(Text::Body));
    const bool beside = label + 16 + all <= text;
    int x = beside ? rows::Padding + text - all : rows::Padding;
    int y = free / 2 + (beside ? 0 : textblock::measure(m_label, theme.font(Text::Body), text).lines * line + LabelGap);
    for (Word* word : m_words)
    {
        const int wide = word->wide();
        const int end = x + wide + (word == m_words.back() ? unit : 0);
        if (x > rows::Padding && end > width - rows::Padding) { x = rows::Padding; y += line + LineGap; }
        if (apply) { word->setGeometry(QRect(x, y, wide, line).adjusted(-Across, -Along, Across, Along)); }
        x += wide + gap;
    }
    if (apply) { m_unitPlace = QPointF(x - gap + theme.measure(5), y + textblock::baseline(theme.font(Text::Body), line) - textblock::baseline(theme.font(Text::Small), theme.line(Text::Small))); }
    return y + line + free - free / 2;
}

QRectF WordChoice::dropOf(int option) const
{
    return QRectF(m_words.at(option)->geometry()).adjusted(Across - DropAcross, Along - DropAlong, DropAcross - Across, DropAlong - Along);
}

QSize WordChoice::sizeHint() const
{
    return { 260, rows::height() };
}

void WordChoice::resizeEvent(QResizeEvent*)
{
    place(width(), true);
}

void WordChoice::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const Theme& theme = theme::current();
    rows::paintLabel(painter, rect(), width() - 2 * rows::Padding, m_label, m_available ? theme.colours().ink : theme.colours().quiet);
    if (!m_unit.isEmpty())
    {
        painter.setPen(theme.colours().quiet);
        textblock::paint(painter, QRectF(m_unitPlace, QSizeF(width(), theme.line(Text::Small))), m_unit, theme.font(Text::Small), theme.line(Text::Small));
    }
    if (m_drop && m_chosen >= 0 && !m_drop->isMoving())
    {
        painter.setOpacity(m_available ? 1.0 : .5);
        theme.paintDrop(painter, dropOf(m_chosen), dropRadius());
        painter.setOpacity(1.0);
    }
    for (const Word* word : m_words)
    {
        if (!word->hasFocus()) { continue; }
        if (m_drop)
        {
            theme.paintFocus(painter, dropOf(int(m_words.indexOf(word))), dropRadius());
            continue;
        }
        const QRect text = word->geometry().adjusted(Across, Along, -Across, -Along);
        theme.paintFocus(painter, text.adjusted(-RingGap, -RingGap, RingGap, RingGap), theme.measures().commandRadius + 2);
    }
}

} // namespace hub
