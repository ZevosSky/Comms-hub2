/**
 * @file TypePanel.cpp
 * @brief See TypePanel.h.
 */
#include "ui/panel/TypePanel.h"

#include "ui/Format.h"
#include "ui/controls/Rows.h"
#include "ui/panel/PanelRows.h"

#include <QPainter>

#include <algorithm>

namespace hub
{

using panel::Item;
using panel::Kind;

namespace
{

constexpr RowLook Look { .app = 32, .resting = 32, .icon = 0, .picture = 0, .space = 8, .factSpace = 8,
                         .openGround = false, .wholeRow = false, .evenCommands = false, .countIsWord = true, .wordChoice = true, .hiddenQuiet = true, .own = &Colours::ink };
constexpr int Bead = 7;                                    // Before the open app.
constexpr int BesideBar = 12;                               // The scroll bar lies in the right margin.
constexpr int LineSlide = 20;                               // The lines of a section come from so far left, each this much of the whole time.
constexpr double LineShare = .7;
constexpr int CountMs = 600;

bool isName(const Item& item) { return standsInColumns(item); }
int natural(const PanelRow* row) { return row->sizeHint().width() - 2 * rows::Padding; }

} // namespace

TypePanel::TypePanel(QWidget* parent)
    : RowPanel(0, parent), m_lines(new Tween(this, [this](double) { place(); })),
      m_total(new Tween(this, [this](double value) { if (m_totalText) { m_totalText->setPlain(format::count(qRound(value))); } }))
{
    m_lines->jump(1);
    holdOpened();
}

PanelRow* TypePanel::makeRow(const Item& item, QWidget* parent) const
{
    return makePanelRow(item, Look, parent);
}

void TypePanel::render(const panel::Content& content)
{
    const auto apps = std::ranges::find(content.sections, QStringLiteral("apps"), &panel::Section::id);
    const int total = apps == content.sections.end() ? -1 : apps->megabytes;
    if (total <= 0 || m_total->value() <= 0) { m_total->jump(total); }
    else { m_total->go(total, CountMs, QEasingCurve::OutCubic); }
    RowPanel::render(content);
}

void TypePanel::paintShape(QPainter& painter, const Shape&, const QRectF& now, double opacity) const
{
    theme::fillRounded(painter, now, now.width() / 2, theme::withAlpha(m_mark, opacity));
}

// ------------------------------------------------------------------------------------------------------------- coming

void TypePanel::enter()
{
    m_order.clear();
    QVector<QVector<const QWidget*>> lines(m_sections.size() + 1);
    for (const auto& [widget, place] : inSight())
    {
        const auto after = std::ranges::upper_bound(m_sections, place.top() + 4); // The room for a ring reaches above a line.
        lines[after - m_sections.begin()].append(widget);
    }
    for (const QVector<const QWidget*>& section : std::as_const(lines))
    {
        for (qsizetype i = 0; i < section.size(); ++i) { m_order.insert(section.at(i), double(i) / double(std::max<qsizetype>(1, section.size() - 1))); }
    }
    m_lines->jump(0);
    m_lines->go(1, theme::current().motion().slide, QEasingCurve::Linear);
}

QPoint TypePanel::onTheWay(const QWidget* widget) const
{
    if (!m_lines->isMoving()) { return {}; }
    const auto order = m_order.constFind(widget);
    if (order == m_order.cend()) { return {}; }
    const double share = std::clamp((m_lines->value() - *order * (1 - LineShare)) / LineShare, 0.0, 1.0);
    return { -qRound(LineSlide * (1 - theme::current().motion().out.valueForProgress(share))), 0 };
}

// ------------------------------------------------------------------------------------------------------------- places

int TypePanel::firstColumn() const
{
    const int most = (bodyWidth() - theme::measures().margin - BesideBar) * 52 / 100;
    int widest = 0;
    for (const panel::Section& section : content().sections)
    {
        for (const panel::Group& group : section.groups)
        {
            for (qsizetype i = 0; i < group.items.size(); i += 2) { if (isName(group.items.at(i))) { widest = std::max(widest, natural(rowOf(group.items.at(i).id))); } }
        }
    }
    return std::min(widest, most);
}

int TypePanel::layOutWords(const panel::Group& group, int y, int first)
{
    constexpr int Between = 28;
    constexpr int Least = 44;
    const int left = theme::measures().margin;
    const int second = bodyWidth() - BesideBar - left - first - Between;
    int height = 0;
    for (qsizetype i = 0; i < group.items.size(); ++i)
    {
        const bool atLeft = i % 2 == 0;
        if (atLeft) { y += height; height = 0; }
        PanelRow* row = rowOf(group.items.at(i).id);
        const int wide = std::clamp(natural(row), Least - 2 * rows::Padding, std::max(Least, atLeft ? first : second)) + 2 * rows::Padding;
        const int high = row->heightForWidth(wide);
        put(row, { left + (atLeft ? 0 : first + Between) - rows::Padding, y, wide, high }, group.id);
        height = std::max(height, high);
    }
    return y + height;
}

int TypePanel::layOut()
{
    const Theme& theme = theme::current();
    const int left = theme.measures().margin;
    const int right = bodyWidth() - BesideBar;              // Of the text.
    const int width = right - left;
    const int column = widestCommand(theme.measure(59));
    const int figures = right - column - rows::gap();       // Where they end.
    m_names = std::max(m_names, firstColumn());             // Names come and go; the second column may move out for a longer one, but not back.
    m_sections.clear();

    int y = rise() + 6;
    for (const panel::Section& section : content().sections)
    {
        if (!m_sections.isEmpty()) { y += 44; }
        m_sections.append(y);
        const bool titled = section.id != QLatin1String("app"); // That one begins with the app itself.
        if (titled)
        {
            Label* title = label(section.id + QStringLiteral(".title"), Text::Title, &Colours::ink, false, section.title);
            put(title, { left, y, title->sizeHint().width(), theme.line(Text::Title) }, section.id);
            if (!section.total.isEmpty())
            {
                m_totalText = label(section.id + QStringLiteral(".total"), Text::Body, &Colours::ink, true, format::count(qRound(m_total->value())));
                Label* unit = label(section.id + QStringLiteral(".unit"), Text::Small, &Colours::quiet, false, section.unit);
                const int middle = (left + figures) / 2;    // Its left edge must not move with the number of digits.
                m_totalText->setAlignment(Qt::AlignRight);
                m_totalText->setAccessibleName(section.total); // While the figures run, a screen reader knows the end already.
                put(m_totalText, { middle, y + title->baseline() - m_totalText->baseline(), figures - middle, theme.line(Text::Body) }, section.id);
                put(unit, { figures + theme.measure(5), y + title->baseline() - unit->baseline(), unit->sizeHint().width(), theme.line(Text::Small) }, section.id);
            }
            y += theme.line(Text::Title);
        }
        for (const panel::Group& group : section.groups)
        {
            const bool first = &group == &section.groups.front();
            const bool commands = !group.items.isEmpty() && group.items.front().kind == Kind::Command;
            y += commands || (first && section.id == QLatin1String("apps")) ? 10 : !group.title.isEmpty() ? 24 : first ? 0 : 20;
            if (!group.title.isEmpty())
            {
                y += 4;
                Label* title = label(group.id + QStringLiteral(".title"), Text::Body, &Colours::ink, true, group.title);
                const int wide = std::min(title->sizeHint().width(), width);
                const int high = title->heightForWidth(wide);
                put(title, { left, y, wide, high }, group.id);
                if (!group.aside.isEmpty())
                {
                    Label* aside = label(group.id + QStringLiteral(".aside"), Text::Small, &Colours::quiet, false, group.aside);
                    const int top = y + high - theme.line(Text::Body) + title->baseline() - aside->baseline();
                    put(aside, { left + wide + theme.measure(7), top, aside->sizeHint().width(), theme.line(Text::Small) }, group.id);
                }
                y += high + 4;
            }
            if (!group.items.isEmpty() && std::ranges::all_of(group.items, isName)) { y = layOutWords(group, y, m_names); }
            else
            {
                for (qsizetype i = 0; i < group.items.size(); ++i)
                {
                    const Item& item = group.items.at(i);
                    if (item.kind == Kind::Command)
                    {
                        // Their words stand on the edge, with one pixel less between two grounds than the words keep.
                        const int reach = theme.measure(theme.measures().commandReach);
                        y += putCommands(group, i, { left - reach, y }, right + reach, { -1, 0 });
                        continue;
                    }
                    PanelRow* row = rowOf(item.id);
                    const bool plain = item.kind == Kind::AppHeader || item.kind == Kind::Note; // The others have a ground when pointed at.
                    const int out = plain ? 0 : rows::Padding;
                    const int high = row->heightForWidth(width + 2 * out);
                    put(row, { left - out, y, width + 2 * out, high }, group.id);
                    if (item.open && item.service)
                    {
                        m_mark = theme.appColour(*item.service);
                        const int bead = theme.measure(Bead);
                        put({ .key = QStringLiteral("open"), .to = { left - 8 - bead, y + (theme.measure(Look.app) - bead) / 2, bead, bead }, .alone = true }); // At the first line of a long name.
                    }
                    y += high;
                }
            }
            if (!group.note.isEmpty())
            {
                Label* note = label(group.id + QStringLiteral(".note"), Text::Small, &Colours::quiet, false, group.note);
                const int high = note->heightForWidth(width);
                put(note, { left, y + 4, width, high }, group.id);
                y += high + 8;
            }
        }
    }
    return y + 32;
}

} // namespace hub
