/**
 * @file ListPanel.cpp
 * @brief See ListPanel.h.
 */
#include "ui/panel/ListPanel.h"

#include "ui/panel/PanelRows.h"

#include <QPainter>

#include <algorithm>
#include <utility>

namespace hub
{

using panel::Item;
using panel::Kind;

namespace
{

constexpr int GroundLeft = 8;                               // Where a group's ground begins, then its rows, then the text.
constexpr int RowLeft = 12;
constexpr int GroundPadding = 4;
constexpr int Slip = 16;

bool needsGround(const panel::Group& group)
{
    return std::ranges::any_of(group.items, [](const Item& item)
    {
        return item.kind == Kind::Switch || item.kind == Kind::Choice || item.kind == Kind::Stepper || item.kind == Kind::App;
    });
}

} // namespace

ListPanel::ListPanel(QWidget* parent) : RowPanel(Slip, parent) {}

void ListPanel::render(const panel::Content& content)
{
    const QString key = QStringLiteral("apps.total");
    const QString before = labelOf(key) ? labelOf(key)->text() : QString();
    RowPanel::render(content);
    if (Label* now = labelOf(key); now && !before.isEmpty() && now->text() != before) { renew(now, theme::current().motion().slide); }
}

PanelRow* ListPanel::makeRow(const Item& item, QWidget* parent) const
{
    return makePanelRow(item, {}, parent);
}

void ListPanel::paintShape(QPainter& painter, const Shape&, const QRectF& now, double opacity) const
{
    theme::fillRounded(painter, now, theme::measures().groundRadius, theme::withAlpha(theme::colours().group, opacity));
}

int ListPanel::layOut()
{
    const Theme& theme = theme::current();
    const int width = bodyWidth();
    const int textLeft = theme.measures().margin;
    const int textWidth = width - textLeft - RowLeft;       // Up to the text's right edge.
    const int rowWidth = width - RowLeft - 4;
    const int column = widestCommand(theme.measure(56));

    QString inGroup;                                        // The one that is being laid out.
    const auto stand = [&](QWidget* widget, const QRect& to, QColor Colours::* ground = nullptr) { put(widget, to, inGroup, ground); };

    int y = 6;
    bool firstSection = true;
    for (const panel::Section& section : content().sections)
    {
        inGroup = section.id;
        if (!std::exchange(firstSection, false)) { y += 36; }
        int gap = 0;
        if (section.id != QLatin1String("app"))             // That one begins with the app itself.
        {
            Label* title = label(section.id + QStringLiteral(".title"), Text::Title, &Colours::ink, true, section.title);
            stand(title, { textLeft, y, title->sizeHint().width(), theme.line(Text::Title) });
            if (!section.total.isEmpty())
            {
                // The total stands over the figures, its unit over the commands.
                Label* total = label(section.id + QStringLiteral(".total"), Text::Title, &Colours::ink, true, section.total);
                Label* unit = label(section.id + QStringLiteral(".unit"), Text::Small, &Colours::quiet, false, section.unit);
                const int right = textLeft + textWidth - column - theme.measure(10);
                const int middle = (textLeft + right) / 2;  // Its left edge must not move with the number of digits.
                total->setAlignment(Qt::AlignRight);
                stand(total, { middle, y, right - middle, theme.line(Text::Title) });
                stand(unit, { right + theme.measure(4), y + total->baseline() - unit->baseline(), unit->sizeHint().width(), theme.line(Text::Small) });
            }
            y += theme.line(Text::Title);
            gap = 12;
        }
        bool afterNote = false;
        for (const panel::Group& group : section.groups)
        {
            inGroup = group.id;
            const bool firstGroup = &group == &section.groups.front();
            y += firstGroup ? gap : afterNote ? 20 : group.title.isEmpty() ? 12 : 20;
            const bool ground = needsGround(group);
            QColor Colours::* under = ground ? &Colours::group : &Colours::frame;
            if (!group.title.isEmpty())
            {
                Label* title = label(group.id + QStringLiteral(".title"), Text::Body, &Colours::ink, true, group.title);
                const int wide = std::min(title->sizeHint().width(), textWidth);
                stand(title, { textLeft, y, wide, title->heightForWidth(wide) });
                y += title->heightForWidth(wide);
                if (!group.aside.isEmpty())
                {
                    Label* aside = label(group.id + QStringLiteral(".aside"), Text::Small, &Colours::quiet, false, group.aside);
                    const int top = y - theme.line(Text::Body) + title->baseline() - aside->baseline();
                    stand(aside, { textLeft + wide + theme.measure(7), top, aside->sizeHint().width(), theme.line(Text::Small) });
                    y += 1;                                 // The two baselines make such a line a little higher.
                }
                y += ground ? 6 : 4;
            }
            const int top = y;
            if (ground) { y += GroundPadding; }
            for (qsizetype i = 0; i < group.items.size(); ++i)
            {
                const Item& item = group.items.at(i);
                PanelRow* row = rowOf(item.id);
                if (item.kind == Kind::AppHeader || item.kind == Kind::Note)
                {
                    const int height = row->heightForWidth(textWidth);
                    stand(row, { textLeft, y, textWidth, height });
                    y += height;
                }
                else if (item.kind == Kind::Command)
                {
                    y += putCommands(group, i, { textLeft, y }, textLeft + textWidth + 8, { 4, 6 });
                }
                else if (standsInColumns(item))
                {
                    const int half = (textWidth - 16) / 2 + 16;
                    PanelRow* next = i + 1 < group.items.size() && standsInColumns(group.items.at(i + 1)) ? rowOf(group.items.at(i + 1).id) : nullptr;
                    const int height = std::max(row->heightForWidth(half), next ? next->heightForWidth(half) : 0);
                    stand(row, { RowLeft, y, half, height }, under);
                    if (next) { stand(next, { RowLeft + half, y, half, height }, under); ++i; }
                    y += height;
                }
                else
                {
                    const int height = row->heightForWidth(rowWidth);
                    stand(row, { RowLeft, y, rowWidth, height }, item.open ? &Colours::chosen : under);
                    y += height;
                }
            }
            if (ground)
            {
                y += GroundPadding;
                put({ .key = group.id, .to = { GroundLeft, top, width - GroundLeft, y - top } });
            }
            else if (!group.items.isEmpty() && group.items.back().kind != Kind::Command && group.items.back().kind != Kind::AppHeader) { y -= 6; }
            afterNote = !group.note.isEmpty();
            if (afterNote)
            {
                y += 8;
                Label* note = label(group.id + QStringLiteral(".note"), Text::Small, &Colours::quiet, false, group.note);
                const int height = note->heightForWidth(textWidth + 8);
                stand(note, { textLeft, y, textWidth + 8, height });
                y += height;
            }
        }
    }
    return y + 28;
}

} // namespace hub
