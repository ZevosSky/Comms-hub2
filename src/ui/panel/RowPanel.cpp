/**
 * @file RowPanel.cpp
 * @brief See RowPanel.h.
 */
#include "ui/panel/RowPanel.h"

#include "ui/controls/Button.h"
#include "ui/controls/TabStops.h"
#include "ui/panel/PanelRows.h"

#include <QApplication>
#include <QPainter>
#include <QResizeEvent>

#include <algorithm>
#include <limits>
#include <utility>

namespace hub
{

using panel::Item;
using panel::Kind;
using panel::Verb;

namespace
{

constexpr int RestMs = 500;
constexpr int NewMs = 160;                                  // What was not there before fades in.
constexpr int FocusMargin = 16;                             // Of the list that stays in sight around a row with the focus.
constexpr int Travel = 60;                                  // An app that goes farther lies above the others meanwhile.

bool offers(const PanelRow* row, Verb verb) { return row && row->command() && row->item().command.action.verb == verb; }

} // namespace

/** Holds the rows and paints the shapes below them. */
class RowPanel::Body : public QWidget
{
public:
    explicit Body(RowPanel& panel) : m_panel(panel) {}

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const double rest = 1 - m_panel.m_slide->value();
        for (const Shape& shape : std::as_const(m_panel.m_shapes))
        {
            const QRectF now(shape.to.left(), shape.to.top() + shape.off * rest, shape.to.width(), shape.to.height() + shape.grow * rest);
            m_panel.paintShape(painter, shape, now, shape.isNew ? m_panel.m_grow->value() : 1.0);
        }
    }
    void resizeEvent(QResizeEvent* event) override
    {
        if (event->size().width() != event->oldSize().width()) { m_panel.arrange(false); }
    }

private:
    RowPanel& m_panel;                                     ///< Its parent's parent.
};

RowPanel::RowPanel(int slip, QWidget* parent)
    : PanelView(parent), m_slip(slip), m_body(new Body(*this)), m_scroll(new QuietScroll(m_body, true, this)),
      m_slide(new Tween(this, [this](double) { place(); m_body->update(); })), m_grow(new Tween(this, [this](double) { m_body->update(); })),
      m_in(new Tween(this, [this](double value) { m_scroll->move(-qRound(m_slip * (1 - value)), 0); })), m_fade(new Fade(m_scroll))
{
    for (Tween* tween : { m_slide, m_grow, m_in }) { tween->jump(1); }
    setAccessibleName(QStringLiteral("Settings"));
    m_scroll->verticalScrollBar()->setSingleStep(theme::current().measure(theme::measures().row));
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, &RowPanel::watchName);
    // Into the panel with Tab from outside: the scroll area only follows the focus inside it.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now)
    {
        if (PanelRow* row = rowOf(now)) { m_scroll->reveal(m_places.contains(row) ? m_places.value(row).to : row->geometry(), FocusMargin); }
    });
}

RowPanel::~RowPanel()
{
    // A row that has the focus tells the whole application when it goes. By then this must not listen any more.
    disconnect(qApp, nullptr, this, nullptr);
    delete m_scroll;                                        // While what the rows and the body refer to still exists.
}

PanelRow* RowPanel::rowOf(const QWidget* widget) const
{
    if (!widget || !m_body->isAncestorOf(widget)) { return nullptr; }
    while (widget->parentWidget() != m_body) { widget = widget->parentWidget(); }
    return qobject_cast<PanelRow*>(const_cast<QWidget*>(widget));
}

Label* RowPanel::label(const QString& key, Text size, QColor Colours::* colour, bool strong, const QString& text)
{
    Label*& label = m_labels[key];
    if (!label)
    {
        label = new Label(size, colour, m_body, strong);
        label->show();
        m_new.append(label);
    }
    m_used.insert(key);
    label->setPlain(text);
    return label;
}

void RowPanel::render(const panel::Content& content)
{
    const bool first = m_rows.isEmpty();
    const auto app = [](const Item* header) { return header && header->service ? header->service->id : QString(); };
    const bool otherApp = app(m_content.find(QStringLiteral("app.header"))) != app(content.find(QStringLiteral("app.header")));
    m_content = content;
    m_rendering = true;

    const QWidget* focus = window()->focusWidget();
    PanelRow* focused = rowOf(focus);
    // "Sleep" or "Show" of an app, and the rows that had the same, from top to bottom.
    const Verb verb = focused && focused->command() == focus ? focused->item().command.action.verb : Verb::None;
    QStringList commands;
    if (verb != Verb::None)
    {
        QVector<PanelRow*> all(m_rows.cbegin(), m_rows.cend());
        std::ranges::sort(all, {}, [this](PanelRow* row) { return m_places.value(row).to.top(); });
        for (const PanelRow* row : std::as_const(all)) { if (offers(row, verb)) { commands.append(row->item().id); } }
    }

    QHash<QString, PanelRow*> kept;
    QString order;
    for (const panel::Section& section : content.sections)
    {
        for (const panel::Group& group : section.groups)
        {
            order += group.id + u':';
            for (const Item& item : group.items)
            {
                PanelRow* row = m_rows.value(item.id);
                if (row && canShow(*row, item)) { row->render(item); }
                else
                {
                    row = makeRow(item, m_body);
                    connect(row, &PanelRow::triggered, this, [this, row](const panel::Action& action) { act(row, action); });
                    connect(row, &PanelRow::heightChanged, this, [this, row] { showList(row); });
                    connect(row, &PanelRow::listToggled, this, [this, row](bool open)
                    {
                        if (!open) { if (m_open == row) { m_open = nullptr; } return; }
                        m_open = row;
                        for (PanelRow* other : std::as_const(m_rows)) { if (other != row) { other->closeList(); } }
                    });
                    row->QWidget::show();
                    m_new.append(row);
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
        m_places.remove(row);
        row->hide();
        row->deleteLater();                                 // Its own command may have asked for this.
    }

    const bool moved = !first && order != m_order;
    m_order = order;
    // A new panel in a window that is open already: the user has just chosen another theme, with the pointer in the old one.
    if (moved || (first && window()->isVisible())) { m_rest.setRemainingTime(RestMs); }
    m_rendering = false;
    arrange(!first);
    if (PanelRow* header = m_rows.value(QStringLiteral("app.header")); header && otherApp && !first) { renew(header, theme::current().motion().move); }
    if (focused) { keepFocus(gone ? nullptr : focused, verb, commands); }
    watchName();
}

void RowPanel::keepFocus(PanelRow* row, Verb verb, const QStringList& commands)
{
    QWidget* now = window()->focusWidget();
    if (row && now && row->isAncestorOf(now) && now->isEnabled() && now->isVisibleTo(row)) { return; }
    if (verb != Verb::None)
    {
        // The next row that still offers the same, else the one before.
        const QString id = row ? row->item().id : QString();
        qsizetype at = -1;
        for (qsizetype i = 0; i < commands.size(); ++i)
        {
            if (commands.at(i) == id || !offers(m_rows.value(commands.at(i)), verb)) { at = i; break; }
        }
        QStringList next = commands.mid(at + 1);
        for (qsizetype i = at - 1; i >= 0; --i) { next.append(commands.at(i)); }
        for (const QString& candidate : std::as_const(next))
        {
            if (PanelRow* other = m_rows.value(candidate); offers(other, verb)) { other->command()->setFocus(Qt::TabFocusReason); return; }
        }
    }
    if (focusIn(row)) { return; }
    // To where another press of the same key opens something at most, but switches nothing.
    for (const std::initializer_list<Kind>& kinds : { std::initializer_list<Kind> { Kind::App, Kind::RestingApp }, { Kind::Choice } })
    {
        for (const Item* item : m_content.items()) { if (std::ranges::find(kinds, item->kind) != kinds.end() && focusIn(m_rows.value(item->id))) { return; } }
    }
}

bool RowPanel::focusIn(PanelRow* row)
{
    for (QWidget* stop : stopsOf(row)) { if (stop->isEnabled() && stop->isVisibleTo(row)) { stop->setFocus(Qt::TabFocusReason); return true; } }
    return false;
}

QList<QWidget*> RowPanel::tabStops() const
{
    QList<QWidget*> stops;
    for (const Item* item : m_content.items()) { stops += stopsOf(m_rows.value(item->id)); }
    return stops;
}

void RowPanel::act(PanelRow* row, const panel::Action& action)
{
    // After a row went away another one is below the pointer. The keyboard always means the row it is on.
    const QWidget* focus = window()->focusWidget();
    const bool byKeyboard = focus && row->isAncestorOf(focus);
    if (!byKeyboard && !m_rest.hasExpired()) { return; }
    if (action.verb == Verb::Sleep || action.verb == Verb::Show || action.verb == Verb::Hide) { m_rest.setRemainingTime(RestMs); }
    if (m_holds && !byKeyboard && action.verb == Verb::Open) { m_held = { row->item().id, QCursor::pos(), m_places.value(row).to.top() - scrollPosition(), scrollPosition() }; }
    emit triggered(action);
}

// -------------------------------------------------------------------------------------------------------------- places

int RowPanel::bodyWidth() const
{
    return m_body->width();
}

int RowPanel::widestCommand(int atLeast) const
{
    int column = atLeast;
    for (const PanelRow* row : m_rows) { column = std::max(column, row->neededColumn()); }
    for (PanelRow* row : m_rows) { row->setColumn(column); }
    return column;
}

void RowPanel::put(QWidget* widget, const QRect& to, const QString& group, QColor Colours::* ground)
{
    m_places.insert(widget, { .to = to, .group = group, .ground = ground });
}

int RowPanel::putCommands(const panel::Group& group, qsizetype& index, QPoint at, int right, QSize gaps)
{
    // Such a row is larger than its button by the room for a ring.
    constexpr int Room = ShellButton::RingRoom;
    int x = at.x();
    int y = at.y();
    int high = 0;
    for (; index < group.items.size() && group.items.at(index).kind == Kind::Command; ++index)
    {
        PanelRow* row = m_rows.value(group.items.at(index).id);
        const QSize size = row->sizeHint() - QSize(2 * Room, 2 * Room);
        if (x > at.x() && x + size.width() > right) { x = at.x(); y += high + gaps.height(); }
        put(row, QRect({ x, y }, size).adjusted(-Room, -Room, Room, Room), group.id);
        x += size.width() + gaps.width();
        high = size.height();
    }
    --index;
    return y + high - at.y();
}

QVector<QPair<QWidget*, QRect>> RowPanel::inSight() const
{
    const QRect seen(0, scrollPosition(), m_body->width(), m_scroll->viewport()->height());
    QVector<QPair<QWidget*, QRect>> found;
    for (auto place = m_places.cbegin(); place != m_places.cend(); ++place) { if (place->to.intersects(seen)) { found.append({ place.key(), place->to }); } }
    std::ranges::sort(found, {}, [](const auto& entry) { return entry.second.top(); });
    return found;
}

int RowPanel::anchor(const QHash<QWidget*, Place>& before) const
{
    const int top = scrollPosition();
    if (top == 0) { return 0; }
    int nearest = std::numeric_limits<int>::max();
    int by = 0;
    for (auto old = before.cbegin(); old != before.cend(); ++old)
    {
        const auto now = m_places.constFind(old.key());
        if (old->to.top() < top || old->to.top() >= nearest || now == m_places.cend() || now->group != old->group) { continue; }
        nearest = old->to.top();
        by = now->to.top() - old->to.top();
    }
    return by;
}

void RowPanel::arrange(bool slides)
{
    const double rest = 1 - m_slide->value();               // Of the movement that may be under way.
    const QHash<QWidget*, Place> before = std::exchange(m_places, {});
    const QVector<Shape> shapesBefore = std::exchange(m_shapes, {});
    m_used.clear();
    const int height = layOut();
    for (auto label = m_labels.begin(); label != m_labels.end();)
    {
        if (m_used.contains(label.key())) { ++label; continue; }
        delete label.value();
        label = m_labels.erase(label);
    }

    bool moves = false;
    bool shapes = m_shapes.size() != shapesBefore.size();
    if (slides)
    {
        for (auto place = m_places.cbegin(); place != m_places.cend(); ++place)
        {
            const auto old = before.constFind(place.key());
            moves = moves || (old != before.cend() && old->to.topLeft() != place->to.topLeft());
        }
        for (const Shape& shape : std::as_const(m_shapes))
        {
            const auto old = std::ranges::find(shapesBefore, shape.key, &Shape::key);
            moves = moves || (shape.alone && old != shapesBefore.end() && old->to != shape.to);
        }
    }
    const int scrolled = scrollPosition();
    if (m_body->minimumHeight() != height) { m_body->setMinimumHeight(height); }
    // Like in a browser, what is in sight stays when something above it comes or goes.
    if (PanelRow* held = isHeld() ? m_rows.value(m_held.id) : nullptr; held && moves)
    {
        const int top = m_places.value(held).to.top();
        scrollTo(top - m_held.top);
        m_held.top = top - scrollPosition();                // Not the same at the ends of the way.
        m_held.scrolled = scrollPosition();
    }
    else if (moves) { scrollTo(scrolled + anchor(before)); }
    const int shift = scrollPosition() - scrolled;
    const Colours& colours = theme::colours();

    for (auto place = m_places.begin(); place != m_places.end(); ++place)
    {
        const auto old = before.constFind(place.key());
        if (old == before.cend()) { continue; }
        place->off = old->off;
        place->groundBefore = old->groundBefore;
        if (!moves) { continue; }
        // From where it is now, which may be in the middle of a movement.
        place->off = old->to.topLeft() + (QPointF(old->off) * rest).toPoint() + QPoint(0, shift) - place->to.topLeft();
        const bool travels = place->ground && old->ground && place->group != old->group && std::abs(place->off.y()) > Travel;
        // One that is on its way already goes on from the colour it has by now, or it would keep that.
        if (old->groundBefore.isValid()) { place->groundBefore = theme::mix(old->groundBefore, colours.*(old->ground), 1 - rest); }
        else { place->groundBefore = travels ? colours.*(old->ground) : QColor(); }
        if (travels) { place.key()->raise(); }
    }
    for (Shape& shape : m_shapes)
    {
        const auto old = std::ranges::find(shapesBefore, shape.key, &Shape::key);
        if (old == shapesBefore.end())
        {
            shape.isNew = slides && !shapesBefore.isEmpty();
            if (shape.isNew) { m_grow->jump(0); }
            shapes = true;
            continue;
        }
        shapes = shapes || old->to != shape.to;
        shape.isNew = old->isNew;
        shape.off = moves ? old->to.top() + qRound(old->off * rest) + shift - shape.to.top() : old->off;
        shape.grow = moves ? old->to.height() + qRound(old->grow * rest) - shape.to.height() : old->grow;
    }
    if (moves)
    {
        m_slide->jump(0);
        m_slide->go(1, theme::current().motion().slide, theme::current().motion().out);
    }
    m_grow->go(1, NewMs, QEasingCurve::Linear);
    place();
    if (shapes || moves) { m_body->update(); }
    for (const QPointer<QWidget>& widget : std::exchange(m_new, {})) { if (slides && widget) { appear(widget, NewMs); } }
}

void RowPanel::place()
{
    const double share = m_slide->value();
    const Colours& colours = theme::colours();
    for (auto entry = m_places.begin(); entry != m_places.end(); ++entry)
    {
        entry.key()->setGeometry(entry->to.translated((QPointF(entry->off) * (1 - share)).toPoint() + onTheWay(entry.key())));
        if (!entry->groundBefore.isValid()) { continue; }
        static_cast<PanelRow*>(entry.key())->setGround(share < 1 ? theme::mix(entry->groundBefore, colours.*(entry->ground), share) : QColor());
        if (share >= 1) { entry->groundBefore = QColor(); }
    }
    watchName();
}

void RowPanel::appear(QWidget* widget, int milliseconds, QPoint from)
{
    if (!m_fade->isMoving()) { Fade::appear(widget, milliseconds, from); }
}

void RowPanel::renew(QWidget* widget, int milliseconds)
{
    appear(widget, milliseconds, theme::current().motion().come);
}

void RowPanel::showList(PanelRow* row)
{
    if (m_rendering) { return; }                            // Not all rows exist yet, and all of them get their place at the end.
    // While one list opens and another closes above it, the row that was pressed stays under the pointer.
    PanelRow* const still = m_open ? m_open.data() : row;
    const int before = m_places.value(still).to.top() - scrollPosition();
    arrange(false);
    const QRect now = m_places.value(still).to;
    scrollTo(now.top() - before);
    if (m_open) { m_scroll->reveal(now.adjusted(0, 0, 0, 4), 16); }
}

void RowPanel::arrive()
{
    const Motion& motion = theme::current().motion();
    if (!m_in->isMoving())                                  // Else it was just leaving.
    {
        m_in->jump(0);
        m_fade->jump(0);
        enter();
    }
    m_in->go(1, motion.slide, motion.out);
    m_fade->go(1, motion.move, QEasingCurve::Linear);
}

void RowPanel::leave()
{
    const Motion& motion = theme::current().motion();
    for (Fade* inner : m_body->findChildren<Fade*>()) { inner->jump(1); }
    m_in->go(0, motion.move, motion.in);
    m_fade->go(0, motion.move, QEasingCurve::Linear);
}

void RowPanel::resizeEvent(QResizeEvent*)
{
    m_scroll->resize(size());
}

void RowPanel::setScrollPosition(int position)
{
    scrollTo(position);
}

void RowPanel::scrollTo(int position)
{
    // The scroll area learns of a new height from an event; here it has to know at once.
    m_body->resize(m_scroll->viewport()->width(), std::max(m_scroll->viewport()->height(), m_body->minimumHeight()));
    m_scroll->verticalScrollBar()->setValue(position);
}

void RowPanel::watchName()
{
    const PanelRow* header = m_rows.value(QStringLiteral("app.header"));
    const bool inSight = header && m_places.value(const_cast<PanelRow*>(header)).to.top() + theme::current().line(Text::Title) > scrollPosition();
    if (m_nameInSight == inSight) { return; }
    m_nameInSight = inSight;
    emit nameInSightChanged(inSight);
}

QString RowPanel::focusedItem() const
{
    const PanelRow* row = rowOf(window()->focusWidget());
    return row ? row->item().id : QString();
}

void RowPanel::focusItem(const QString& id)
{
    if (focusIn(m_rows.value(id))) { return; }
    // What is farther up than this would scroll the panel away from where the user has left it.
    const int from = scrollPosition() == 0 ? 0 : scrollPosition() + FocusMargin;
    for (const int top : { from, 0 })
    {
        for (const Item* item : m_content.items())
        {
            PanelRow* row = m_rows.value(item->id);
            if (m_places.value(row).to.top() >= top && focusIn(row)) { return; }
        }
    }
}

} // namespace hub
