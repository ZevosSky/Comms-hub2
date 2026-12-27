/**
 * @file ListPanel.cpp
 * @brief See ListPanel.h.
 */
#include "ui/panel/ListPanel.h"

#include "ui/Motion.h"
#include "ui/panel/PanelRows.h"

#include <QApplication>
#include <QPainter>
#include <QResizeEvent>

#include <algorithm>
#include <utility>

namespace hub
{

using panel::Item;
using panel::Kind;
using panel::Verb;

namespace
{

constexpr int GroundLeft = 8;                               // Where a group's ground begins, then its rows, then the text.
constexpr int RowLeft = 12;
constexpr int GroundPadding = 4;
constexpr int RestMs = 500;

bool needsGround(const panel::Group& group)
{
    return std::ranges::any_of(group.items, [](const Item& item)
    {
        return item.kind == Kind::Switch || item.kind == Kind::Choice || item.kind == Kind::Stepper || item.kind == Kind::App;
    });
}

bool standsInColumns(const Item& item)
{
    return item.kind == Kind::RestingApp && item.command.text.isEmpty();
}

QList<QWidget*> stopsOf(const QWidget* row)
{
    QList<QWidget*> stops;
    for (QWidget* child : row->findChildren<QWidget*>()) { if (child->focusPolicy() & Qt::TabFocus) { stops.append(child); } }
    return stops;
}

} // namespace

/** Holds the rows and paints the grounds below them. */
class ListPanel::Body : public QWidget
{
public:
    explicit Body(ListPanel& panel) : m_panel(panel) {}

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme& theme = theme::current();
        QPainter painter(this);
        const double share = m_panel.m_slide->value();
        for (qsizetype i = 0; i < m_panel.m_grounds.size(); ++i)
        {
            QRectF ground = m_panel.m_grounds.at(i);
            if (i < m_panel.m_groundsFrom.size())
            {
                const QRectF from = m_panel.m_groundsFrom.at(i);
                ground = QRectF(ground.left(), from.top() + (ground.top() - from.top()) * share, ground.width(), from.height() + (ground.height() - from.height()) * share);
            }
            theme::fillRounded(painter, ground, theme.measures().groundRadius, theme.colours().group);
        }
    }
    void resizeEvent(QResizeEvent* event) override
    {
        if (event->size().width() != event->oldSize().width()) { m_panel.arrange(false); }
    }

private:
    ListPanel& m_panel;                                     ///< Its parent's parent.
};

ListPanel::ListPanel(QWidget* parent)
    : PanelView(parent), m_body(new Body(*this)), m_scroll(new QuietScroll(m_body, true, this)), m_slide(new Tween(this, [this](double) { place(); m_body->update(); }))
{
    setAccessibleName(QStringLiteral("Settings"));
    m_scroll->verticalScrollBar()->setSingleStep(theme::current().measure(theme::measures().row));
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, &ListPanel::watchName);
    // Into the panel with Tab from outside: the scroll area only follows the focus inside it.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now)
    {
        if (PanelRow* row = rowOf(now)) { m_scroll->reveal(m_to.value(row, row->geometry()), 16); }
    });
}

ListPanel::~ListPanel()
{
    // A row that has the focus tells the whole application when it goes. By then this must not listen any more.
    disconnect(qApp, nullptr, this, nullptr);
    delete m_scroll;                                        // While what the rows and the body refer to still exists.
}

PanelRow* ListPanel::rowOf(const QWidget* widget) const
{
    if (!widget || !m_body->isAncestorOf(widget)) { return nullptr; }
    while (widget->parentWidget() != m_body) { widget = widget->parentWidget(); }
    return qobject_cast<PanelRow*>(const_cast<QWidget*>(widget));
}

Label* ListPanel::label(const QString& key, Text size, QColor Colours::* colour, bool strong, const QString& text)
{
    Label*& label = m_labels[key];
    if (!label)
    {
        label = new Label(size, colour, m_body, strong);
        label->show();
    }
    label->setPlain(text);
    return label;
}

void ListPanel::render(const panel::Content& content)
{
    const bool first = m_rows.isEmpty();
    m_content = content;

    const QWidget* focus = window()->focusWidget();
    PanelRow* focused = rowOf(focus);
    const bool wasCommand = focused && focused->command() == focus && focus;
    QStringList commands;                                   // Rows with a command, from top to bottom, as they were.
    if (wasCommand)
    {
        QVector<PanelRow*> all(m_rows.cbegin(), m_rows.cend());
        std::ranges::sort(all, {}, [this](PanelRow* row) { return m_to.value(row).top(); });
        for (const PanelRow* row : std::as_const(all)) { if (row->command()) { commands.append(row->item().id); } }
    }

    QHash<QString, PanelRow*> kept;
    QString order;
    bool isNew = false;
    for (const panel::Section& section : content.sections)
    {
        for (const panel::Group& group : section.groups)
        {
            order += group.id + u':';
            for (const Item& item : group.items)
            {
                PanelRow* row = m_rows.value(item.id);
                if (row && row->item().kind == item.kind) { row->render(item); }
                else
                {
                    row = makePanelRow(item, m_body);
                    connect(row, &PanelRow::triggered, this, [this, row](const panel::Action& action) { act(row, action); });
                    connect(row, &PanelRow::heightChanged, this, [this] { arrange(false); });
                    connect(row, &PanelRow::listOpened, this, [this, row]
                    {
                        for (PanelRow* other : std::as_const(m_rows)) { if (other != row) { other->closeList(); } }
                    });
                    row->QWidget::show();
                    isNew = true;
                }
                kept.insert(item.id, row);
                if (item.kind == Kind::App || item.kind == Kind::RestingApp) { order += item.id + u' '; }
            }
        }
    }
    const QHash<QString, PanelRow*> before = std::exchange(m_rows, kept);
    PanelRow* gone = nullptr;
    for (PanelRow* row : before)
    {
        if (m_rows.value(row->item().id) == row) { continue; }
        if (row == focused) { gone = row; }
        m_from.remove(row);
        m_to.remove(row);
        row->hide();
        row->deleteLater();                                 // Its own command may have asked for this.
    }

    const bool moved = !first && order != m_order;
    m_order = order;
    if (moved) { m_rest.setRemainingTime(RestMs); }
    arrange(moved);
    if (isNew || moved) { setTabOrder(); }
    if (focused) { keepFocus(gone ? nullptr : focused, wasCommand, commands); }
    watchName();
}

void ListPanel::keepFocus(PanelRow* row, bool wasCommand, const QStringList& commands)
{
    QWidget* now = window()->focusWidget();
    if (row && now && row->isAncestorOf(now) && now->isEnabled() && now->isVisibleTo(row)) { return; }
    if (wasCommand)
    {
        // The next row that still has one, else the one before.
        const QString id = row ? row->item().id : QString();
        qsizetype at = -1;
        for (qsizetype i = 0; i < commands.size(); ++i)
        {
            const PanelRow* there = m_rows.value(commands.at(i));
            if (commands.at(i) == id || !there || !there->command()) { at = i; break; }
        }
        QStringList next = commands.mid(at + 1);
        for (qsizetype i = at - 1; i >= 0; --i) { next.append(commands.at(i)); }
        for (const QString& candidate : std::as_const(next))
        {
            PanelRow* other = m_rows.value(candidate);
            if (QWidget* command = other ? other->command() : nullptr) { command->setFocus(Qt::TabFocusReason); return; }
        }
    }
    if (row)
    {
        for (QWidget* stop : stopsOf(row)) { if (stop->isEnabled() && stop->isVisibleTo(row)) { stop->setFocus(Qt::TabFocusReason); return; } }
    }
    focusItem(QStringLiteral("settings.popups"));
}

void ListPanel::setTabOrder()
{
    QWidget* previous = nullptr;
    for (const panel::Section& section : std::as_const(m_content.sections))
    {
        for (const panel::Group& group : section.groups)
        {
            for (const Item& item : group.items)
            {
                for (QWidget* stop : stopsOf(m_rows.value(item.id)))
                {
                    if (previous) { QWidget::setTabOrder(previous, stop); }
                    previous = stop;
                }
            }
        }
    }
}

void ListPanel::act(PanelRow* row, const panel::Action& action)
{
    // After a row went away another one is below the pointer. The keyboard always means the row it is on.
    const QWidget* focus = window()->focusWidget();
    const bool byKeyboard = focus && row->isAncestorOf(focus);
    if (!byKeyboard && !m_rest.hasExpired()) { return; }
    if (action.verb == Verb::Sleep || action.verb == Verb::Show || action.verb == Verb::Hide) { m_rest.setRemainingTime(RestMs); }
    emit triggered(action);
}

// -------------------------------------------------------------------------------------------------------------- places

void ListPanel::put(QWidget* widget, const QRect& to)
{
    m_to.insert(widget, to);
}

void ListPanel::arrange(bool slides)
{
    const Theme& theme = theme::current();
    const int width = m_body->width();
    const int textLeft = theme.measures().margin;
    const int textWidth = width - textLeft - RowLeft;       // Up to the text's right edge.
    const int rowWidth = width - RowLeft - 4;
    int column = theme.measure(56);
    for (const PanelRow* row : std::as_const(m_rows)) { column = std::max(column, row->neededColumn()); }
    for (PanelRow* row : std::as_const(m_rows)) { row->setColumn(column); }

    // From where they are now, which may be in the middle of a movement.
    const bool wasSliding = !std::exchange(m_groundsFrom, {}).isEmpty();
    const QVector<QRect> before = std::exchange(m_grounds, {});
    m_from.clear();
    if (slides)
    {
        for (auto place = m_to.cbegin(); place != m_to.cend(); ++place) { m_from.insert(place.key(), place.key()->geometry()); }
        m_groundsFrom = before;
    }
    m_to.clear();
    QSet<QString> used;
    const auto text = [&](const QString& key, Text size, QColor Colours::* colour, bool strong, const QString& words)
    {
        used.insert(key);
        return label(key, size, colour, strong, words);
    };

    int y = 6;
    bool firstSection = true;
    for (const panel::Section& section : std::as_const(m_content.sections))
    {
        if (!std::exchange(firstSection, false)) { y += 36; }
        int gap = 0;
        if (section.id != QLatin1String("app"))             // That one begins with the app itself.
        {
            Label* title = text(section.id + QStringLiteral(".title"), Text::Title, &Colours::ink, true, section.title);
            put(title, { textLeft, y, title->sizeHint().width(), theme.line(Text::Title) });
            if (!section.total.isEmpty())
            {
                // The total stands over the figures, its unit over the commands.
                Label* total = text(section.id + QStringLiteral(".total"), Text::Title, &Colours::ink, true, section.total);
                Label* unit = text(section.id + QStringLiteral(".unit"), Text::Small, &Colours::quiet, false, section.unit);
                const int right = textLeft + textWidth - column - 10;
                put(total, { right - total->sizeHint().width() + 1, y, total->sizeHint().width(), theme.line(Text::Title) });
                put(unit, { right + 4, y + total->baseline() - unit->baseline(), unit->sizeHint().width(), theme.line(Text::Small) });
            }
            y += theme.line(Text::Title);
            gap = 12;
        }
        bool afterNote = false;
        for (const panel::Group& group : section.groups)
        {
            const bool firstGroup = &group == &section.groups.front();
            y += firstGroup ? gap : afterNote ? 20 : group.title.isEmpty() ? 12 : 20;
            const bool ground = needsGround(group);
            if (!group.title.isEmpty())
            {
                Label* title = text(group.id + QStringLiteral(".title"), Text::Body, &Colours::ink, true, group.title);
                const int wide = std::min(title->sizeHint().width(), textWidth);
                put(title, { textLeft, y, wide, title->heightForWidth(wide) });
                if (!group.aside.isEmpty())
                {
                    Label* aside = text(group.id + QStringLiteral(".aside"), Text::Small, &Colours::quiet, false, group.aside);
                    put(aside, { textLeft + wide + 7, y + title->baseline() - aside->baseline(), aside->sizeHint().width(), theme.line(Text::Small) });
                }
                y += title->heightForWidth(wide) + (ground ? 6 : 4);
            }
            const int top = y;
            if (ground) { y += GroundPadding; }
            for (qsizetype i = 0; i < group.items.size(); ++i)
            {
                const Item& item = group.items.at(i);
                PanelRow* row = m_rows.value(item.id);
                if (item.kind == Kind::AppHeader || item.kind == Kind::Note)
                {
                    const int height = row->heightForWidth(textWidth);
                    put(row, { textLeft, y, textWidth, height });
                    y += height;
                }
                else if (item.kind == Kind::Command)
                {
                    // Words beside each other, as many as fit.
                    int x = textLeft;
                    const int right = textLeft + textWidth + 8;
                    const QSize size = row->sizeHint();
                    for (; i < group.items.size() && group.items.at(i).kind == Kind::Command; ++i)
                    {
                        PanelRow* next = m_rows.value(group.items.at(i).id);
                        const int wide = next->sizeHint().width();
                        if (x > textLeft && x + wide > right) { x = textLeft; y += size.height() + 6; }
                        put(next, { x, y, wide, size.height() });
                        x += wide + 4;
                    }
                    --i;
                    y += size.height();
                }
                else if (standsInColumns(item))
                {
                    const int half = (textWidth - 16) / 2 + 16;
                    PanelRow* next = i + 1 < group.items.size() && standsInColumns(group.items.at(i + 1)) ? m_rows.value(group.items.at(i + 1).id) : nullptr;
                    const int height = std::max(row->heightForWidth(half), next ? next->heightForWidth(half) : 0);
                    put(row, { RowLeft, y, half, height });
                    if (next) { put(next, { RowLeft + half, y, half, height }); ++i; }
                    y += height;
                }
                else
                {
                    const int height = row->heightForWidth(rowWidth);
                    put(row, { RowLeft, y, rowWidth, height });
                    y += height;
                }
            }
            if (ground)
            {
                y += GroundPadding;
                m_grounds.append({ GroundLeft, top, width - GroundLeft, y - top });
            }
            else if (!group.items.isEmpty() && group.items.back().kind != Kind::Command && group.items.back().kind != Kind::AppHeader) { y -= 6; }
            afterNote = !group.note.isEmpty();
            if (afterNote)
            {
                y += 8;
                Label* note = text(group.id + QStringLiteral(".note"), Text::Small, &Colours::quiet, false, group.note);
                const int height = note->heightForWidth(textWidth + 8);
                put(note, { textLeft, y, textWidth + 8, height });
                y += height;
            }
        }
    }
    for (auto label = m_labels.begin(); label != m_labels.end();)
    {
        if (used.contains(label.key())) { ++label; continue; }
        delete label.value();
        label = m_labels.erase(label);
    }
    y += 28;
    if (m_body->minimumHeight() != y) { m_body->setMinimumHeight(y); }

    m_slide->jump(slides ? 0 : 1);
    if (slides) { m_slide->go(1, theme.motion().slide, theme.motion().out); }
    place();
    if (slides || wasSliding || m_grounds != before) { m_body->update(); }
}

void ListPanel::place()
{
    const double share = m_slide->value();
    for (auto entry = m_to.cbegin(); entry != m_to.cend(); ++entry)
    {
        QRect at = entry.value();
        if (const auto from = m_from.constFind(entry.key()); from != m_from.cend() && share < 1)
        {
            at.moveTop(qRound(from->top() + (at.top() - from->top()) * share));
        }
        entry.key()->setGeometry(at);
    }
    watchName();
}

void ListPanel::resizeEvent(QResizeEvent*)
{
    m_scroll->setGeometry(rect());
}

void ListPanel::setScrollPosition(int position)
{
    // The scroll area learns of a new height from an event; here it has to know at once.
    m_body->resize(m_scroll->viewport()->width(), std::max(m_scroll->viewport()->height(), m_body->minimumHeight()));
    m_scroll->verticalScrollBar()->setValue(position);
}

void ListPanel::watchName()
{
    const PanelRow* header = m_rows.value(QStringLiteral("app.header"));
    const bool inSight = header && m_to.value(const_cast<PanelRow*>(header)).top() + theme::current().line(Text::Title) > scrollPosition();
    if (m_nameInSight == inSight) { return; }
    m_nameInSight = inSight;
    emit nameInSightChanged(inSight);
}

QString ListPanel::focusedItem() const
{
    const PanelRow* row = rowOf(window()->focusWidget());
    return row ? row->item().id : QString();
}

void ListPanel::focusItem(const QString& id)
{
    PanelRow* wanted = m_rows.value(id);
    const auto focusIn = [](PanelRow* row)
    {
        for (QWidget* stop : stopsOf(row)) { if (stop->isEnabled() && stop->isVisibleTo(row)) { stop->setFocus(Qt::TabFocusReason); return true; } }
        return false;
    };
    if (wanted && focusIn(wanted)) { return; }
    for (const panel::Section& section : std::as_const(m_content.sections))
    {
        for (const panel::Group& group : section.groups)
        {
            for (const Item& item : group.items) { if (focusIn(m_rows.value(item.id))) { return; } }
        }
    }
}

} // namespace hub
