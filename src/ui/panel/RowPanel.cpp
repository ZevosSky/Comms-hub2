/**
 * @file RowPanel.cpp
 * @brief See RowPanel.h.
 */
#include "ui/panel/RowPanel.h"

#include "ui/Accessible.h"
#include "ui/controls/Button.h"
#include "ui/controls/TabStops.h"
#include "ui/controls/TextBlock.h"
#include "ui/panel/PanelRows.h"

#include <QApplication>
#include <QPainter>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QWheelEvent>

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
constexpr int SectionTop = 6;                               // Above a section that begins at the panel's upper edge.
constexpr int GearFoot = 6;                                 // The rail's gear stands so far above the lower edge.
constexpr double ShelfLeft = 5;                             // From the panel's edge. That of the title bar's signs above it begins there too.
constexpr int UnderBar = 10;                                // So far below the title bar the rows begin to fade.

bool offers(const PanelRow* row, Verb verb) { return row && row->command() && row->item().command.action.verb == verb; }

/** Gives the keyboard to the first control of a row that takes it. */
bool focusIn(const QWidget* row)
{
    for (QWidget* stop : stopsOf(row)) { if (stop->isEnabled() && stop->isVisibleTo(row)) { stop->setFocus(Qt::TabFocusReason); return true; } }
    return false;
}

/** The other items of its group, the nearest first: those below it, then those above. Nobody is led to one that deletes. */
QStringList besides(const panel::Content& content, const QString& id)
{
    for (const panel::Section& section : content.sections)
    {
        for (const panel::Group& group : section.groups)
        {
            const auto at = std::ranges::find(group.items, id, &Item::id);
            if (at == group.items.end()) { continue; }
            QStringList found;
            for (auto below = std::next(at); below != group.items.end(); ++below) { found.append(below->id); }
            for (auto above = at; above != group.items.begin();) { found.append((--above)->id); }
            found.removeIf([&](const QString& other) { return content.find(other)->command.action.verb == Verb::ClearData; });
            return found;
        }
    }
    return {};
}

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

/** Over the rows that go on below the foot. Nobody sees them there, so nobody can press them. */
class RowPanel::Cover : public QWidget
{
public:
    explicit Cover(QuietScroll* scroll) : QWidget(scroll), m_scroll(scroll) { setObjectName(QStringLiteral("rowsBelowFoot")); }

protected:
    /** A scroll area takes the wheel from its viewport only, and this lies beside that. */
    void wheelEvent(QWheelEvent* event) override { QApplication::sendEvent(m_scroll->viewport(), event); }

private:
    QuietScroll* m_scroll;
};

/**
 * The way to the settings while they are not in sight, beside the gear. In a theme with shelves it is a button on glass, with the
 * letters of one, and goes when the heading has come to its place. Else it is the heading itself, which stands here until its own place is above.
 */
class RowPanel::Foot : public ShellButton
{
public:
    Foot(QuietScroll* scroll, QWidget* rows) : ShellButton(scroll->parentWidget()), m_scroll(scroll), m_rows(rows)
    {
        setTexts(QStringLiteral("Go to the settings"), {});
        setCursor(Qt::PointingHandCursor);
    }

    void setHeading(const Label& heading)
    {
        const Theme& theme = theme::current();
        m_word = heading.text();
        setFont(theme.hasShelves() ? theme.font(Text::Body, true) : heading.font());
    }
    /** Over the real one it adds only what makes a button of it. */
    void setOverHeading(bool over)
    {
        if (m_isOverHeading == over) { return; }
        m_isOverHeading = over;
        update();
    }
    /** How much there is of it while it comes or goes, in a theme with shelves. The rest shows what lies below. */
    void setShare(double share)
    {
        if (m_share == share) { return; }
        m_share = share;
        update();
    }
    QRect wordRect() const
    {
        const Theme& theme = theme::current();
        const int line = theme.line(theme.hasShelves() ? Text::Body : Text::Title);
        return { theme.measures().margin, (theme.measure(theme.measures().tile) - line) / 2, QFontMetrics(font()).horizontalAdvance(m_word), line };
    }

    // Where the rows go under it they fade, from a little above it on. At its edge nothing is left: a figure beside it, whose name is
    // under it, would seem to be one of the settings, and what sticks out above it would be a speck.
    int veil() const { return 16 - lift() + qRound(height() * m_share); }
    int solid() const { return qRound((height() - qFloor(shelf().top()) + 2) * m_share); }

    int neededWidth() const { return qCeil(shelf().right()) + Theme::ShelfSees; }
    int neededHeight() const { return theme::current().measure(theme::measures().tile) + GearFoot + lift(); }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        const Theme& theme = theme::current();
        const ControlState state = controlState();
        const QRect word = wordRect();
        const QRectF sign = this->sign();
        const QRectF shelf = this->shelf();
        const double high = shelf.height();
        QPainter painter(this);
        painter.setOpacity(m_share);
        if (theme.hasShelves())
        {
            theme.paintShelf(painter, shelf, {}, [&](QPainter& on)
            {
                const QPoint at = m_rows->mapTo(m_scroll, QPoint(0, 0)) - pos();
                const QRect seen = shelf.toAlignedRect().adjusted(-Theme::ShelfSees, -Theme::ShelfSees, Theme::ShelfSees, Theme::ShelfSees).translated(-at) & m_rows->rect();
                if (!seen.isEmpty()) { m_rows->render(&on, seen.topLeft() + at, QRegion(seen), QWidget::DrawChildren); }
                Veil::paint(on, QRectF(0, height() - veil(), width(), veil()), theme.colours().frame, false, solid());
            });
            ControlState touched = state;
            touched.focus = false;                          // Its ring is that of the shelf.
            theme.paintButton(painter, shelf.adjusted(3, 3, -3, -3), ButtonLook::Command, touched);
            theme::paintWhole(*this, *event, shelf.toAlignedRect());
        }
        painter.setPen(theme.colours().ink);
        if (!m_isOverHeading) { textblock::paint(painter, word.adjusted(0, 0, 8, 0), m_word, font(), word.height()); }
        drawGlyph(painter, Glyph::Down, sign, state.over ? theme.colours().ink : theme.colours().quiet);
        if (!state.focus) { return; }
        if (theme.hasShelves()) { theme.paintFocus(painter, shelf, high / 2); }
        else { theme.paintFocus(painter, QRectF(word).united(sign).adjusted(-8, -4, 8, 4), theme.measures().rowRadius); }
    }

    void wheelEvent(QWheelEvent* event) override { QApplication::sendEvent(m_scroll->viewport(), event); } // As in the cover.

private:
    /** So much higher than the gear it begins, for it is the capitals that have to be level with that, and they do not stand in the middle of their line. */
    int lift() const
    {
        if (!theme::current().hasShelves()) { return 0; }
        const int line = wordRect().height();
        return qRound(textblock::baseline(font(), line) - QFontMetricsF(font()).capHeight() / 2 - line / 2.0);
    }
    QRectF sign() const
    {
        const double side = theme::current().measure(14);
        const QRect word = wordRect();
        return { word.right() + 1.0 + theme::current().measure(7), word.center().y() + std::max(lift(), 1) + 1 - side / 2, side, side };
    }
    QRectF shelf() const
    {
        const Theme& theme = theme::current();
        const QRect word = wordRect();
        const double high = theme.measure(theme.measures().plate); // That of the gear beside it.
        const double before = word.left() - ShelfLeft;
        return { ShelfLeft, word.center().y() + 1 + lift() - high / 2, sign().right() - word.left() + 2 * before, high };
    }

    QuietScroll* m_scroll;
    QWidget* m_rows;                                        ///< What scrolls in it.
    QString m_word;
    double m_share = 1;
    bool m_isOverHeading = false;
};

RowPanel::RowPanel(int slip, QWidget* parent)
    : PanelView(parent), m_slip(slip), m_stage(new accessible::Layers(this)), m_body(new Body(*this)), m_scroll(new QuietScroll(m_body, true, m_stage)), m_above(new Veil(&Colours::frame, true, m_scroll)),
      m_veil(new Veil(&Colours::frame, false, m_scroll)), m_cover(new Cover(m_scroll)), m_foot(new Foot(m_scroll, m_body)),
      m_slide(new Tween(this, [this](double) { place(); m_body->update(); })), m_grow(new Tween(this, [this](double) { m_body->update(); })),
      m_in(new Tween(this, [this](double value) { m_stage->move(-qRound(m_slip * (1 - value)), 0); })), m_shelf(new Tween(this, [this](double) { placeFoot(); })),
      m_way(new Tween(this, [this](double position) { scrollTo(qRound(position)); })), m_fade(new Fade(m_stage))
{
    for (Tween* tween : { m_slide, m_grow, m_in }) { tween->jump(1); }
    m_veil->hide();
    m_cover->hide();
    m_foot->hide();
    setAccessibleName(QStringLiteral("Settings"));
    m_scroll->verticalScrollBar()->setSingleStep(theme::current().measure(theme::measures().row));
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, &RowPanel::watchName);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this] { if (theme::current().hasShelves()) { placeFoot(); } }); // Is there more below?
    connect(m_foot, &QPushButton::clicked, this, &RowPanel::goToSettings);
    // Into the panel with Tab from outside: the scroll area only follows the focus inside it.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now)
    {
        if (m_handsOn) { return; }
        m_unseen = nullptr;
        if (PanelRow* row = rowOf(now)) { m_scroll->reveal(m_places.contains(row) ? m_places.value(row).to : row->geometry(), FocusMargin); }
    });
}

RowPanel::~RowPanel()
{
    // A row that has the focus tells the whole application when it goes. By then this must not listen any more.
    disconnect(qApp, nullptr, this, nullptr);
    delete m_stage;                                         // While what the rows and the body refer to still exists.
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
    // An app that goes to sleep has its row elsewhere. Of what is gone altogether only the neighbours are left.
    const bool isGone = focused && !content.find(focused->item().id);
    const QStringList beside = isGone ? besides(m_content, focused->item().id) : QStringList();
    m_content = content;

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
                        if (isResting(row)) { row->closeList(); return; }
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
    if (moved || (first && window()->isVisible())) { rest(); }
    m_rendering = false;
    arrange(!first);
    if (PanelRow* header = m_rows.value(QStringLiteral("app.header")); header && otherApp && !first) { renew(header, theme::current().motion().move); }
    if (focused) { keepFocus(gone ? nullptr : focused, verb, commands, beside); }
    watchName();
}

void RowPanel::keepFocus(PanelRow* row, Verb verb, const QStringList& commands, const QStringList& beside)
{
    QWidget* now = window()->focusWidget();
    if (row && now && row->isAncestorOf(now) && now->isEnabled() && now->isVisibleTo(row)) { return; }
    for (const QString& id : beside)
    {
        if (!focusIn(m_rows.value(id))) { continue; }
        m_keyRest.setRemainingTime(RestMs);
        return;
    }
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

void RowPanel::focusSettings()
{
    const QScopedValueRollback handsOn(m_handsOn, true);    // Whoever turns the wheel, or is led there already, decides how far.
    m_keyRest.setRemainingTime(RestMs);
    focusItem(QStringLiteral("settings.popups"));
    m_unseen = rowOf(window()->focusWidget());
}

QList<QWidget*> RowPanel::tabStops() const
{
    QList<QWidget*> stops { m_foot };                       // First, or the way to it would be as long as the one to the settings.
    for (const Item* item : m_content.items()) { stops += stopsOf(m_rows.value(item->id)); }
    return stops;
}

void RowPanel::rest()
{
    m_rest.setRemainingTime(RestMs);
    m_there.clear();
}

QRect RowPanel::placeInWindow(const PanelRow* row) const
{
    return m_places.value(const_cast<PanelRow*>(row)).to.translated(m_scroll->viewport()->mapTo(window(), QPoint(0, -scrollPosition())));
}

QHash<QString, QRect> RowPanel::places() const
{
    QHash<QString, QRect> found;
    for (auto row = m_rows.cbegin(); row != m_rows.cend(); ++row) { found.insert(row.key(), placeInWindow(row.value())); }
    return found;
}

bool RowPanel::hasKeyboard(const PanelRow* row) const
{
    const QWidget* focus = window()->focusWidget();
    return focus && row->isAncestorOf(focus);
}

bool RowPanel::isResting(const PanelRow* row) const
{
    // After a row went away another one is below the pointer. The keyboard means the row it is on, unless it was led there.
    if (hasKeyboard(row)) { return !m_keyRest.hasExpired(); }
    const bool isWhereItWas = m_there.contains(row->item().id) && m_there.value(row->item().id) == placeInWindow(row);
    return !m_rest.hasExpired() && !isWhereItWas;
}

void RowPanel::act(PanelRow* row, const panel::Action& action)
{
    if (isResting(row)) { return; }
    const bool byKeyboard = hasKeyboard(row);
    // The foot may have given it to a row that is still below the edge. Then a first key shows which one it is.
    if (byKeyboard && row == m_unseen && row->visibleRegion().isEmpty()) { m_scroll->reveal(m_places.value(row).to, FocusMargin); return; }
    const bool goes = action.verb == Verb::Hide || action.verb == Verb::RemoveProgram;
    if (goes || action.verb == Verb::Sleep || action.verb == Verb::Show || action.verb == Verb::ResetPermissions) { rest(); }
    if (goes) { m_keyRest.setRemainingTime(RestMs); } // The next press would be for another app.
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
    if (scrollPosition() == 0) { return 0; }
    const int top = scrollPosition() + rise();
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
    m_stage->resize(size());
    m_scroll->resize(size());
    placeFoot();
}

void RowPanel::setScrollPosition(int position)
{
    scrollTo(position);
    m_shelf->jump(m_shelf->target());                       // Nobody has seen it go there.
}

void RowPanel::scrollTo(int position)
{
    // The scroll area learns of a new height from an event; here it has to know at once.
    m_body->resize(m_scroll->viewport()->width(), std::max(m_scroll->viewport()->height(), m_body->minimumHeight()));
    m_scroll->verticalScrollBar()->setValue(position);
}

int RowPanel::settingsTop() const
{
    const Label* title = m_labels.value(QStringLiteral("settings.title"));
    return title ? m_places.value(const_cast<Label*>(title)).to.top() : 0;
}

void RowPanel::placeFoot()
{
    const Label* title = m_labels.value(QStringLiteral("settings.title"));
    const PanelRow* firstRow = m_rows.value(QStringLiteral("settings.popups"));
    if (!title || !firstRow) { return; }
    m_foot->setHeading(*title);
    const int height = m_foot->neededHeight();
    const int lowest = this->height() - height;
    if (theme::current().hasShelves())
    {
        const QRect word = m_foot->wordRect();
        const bool isBelow = title->geometry().center().y() - scrollPosition() > lowest + word.center().y();
        if (!isBelow && window()->focusWidget() == m_foot) { focusSettings(); }
        if (isBelow != (m_shelf->target() > 0)) { m_shelf->go(isBelow ? 1 : 0, theme::current().motion().quick, QEasingCurve::Linear); }
        const double share = m_shelf->value();
        const QRect whole(title->x() - theme::measures().margin, lowest, m_body->width(), height);
        m_cover->setGeometry(whole);
        m_cover->setVisible(isBelow);
        m_foot->setGeometry(QRect(whole.topLeft(), QSize(std::min(m_foot->neededWidth(), whole.width()), height)));
        m_foot->setShare(share);
        m_foot->setVisible(isBelow || share > 0);           // It can be pressed at once.
        m_veil->setSolid(m_foot->solid());
        m_veil->setGeometry(0, this->height() - m_foot->veil(), m_body->width(), m_foot->veil());
        m_veil->setVisible(share > 0 || scrollPosition() < m_scroll->verticalScrollBar()->maximum());
        m_veil->update();
        m_above->setGeometry(0, 0, m_body->width(), rise() + UnderBar);
        m_above->setSolid(rise() * 3 / 4);                  // Seen in the rim of the shelf there, and beside it no longer.
        m_above->setVisible(scrollPosition() > 0);
        m_scroll->setCovered(rise(), isBelow ? height : 0);
        return;
    }
    const int own = title->y() - scrollPosition() - m_foot->wordRect().top(); // There it lies exactly over the real one.
    const bool isBelow = own > lowest;
    const bool isAhead = isBelow || firstRow->geometry().bottom() - scrollPosition() >= this->height();
    if (!isAhead && window()->focusWidget() == m_foot) { focusSettings(); } // Qt would hand the keyboard on to the panel's first row.
    m_foot->setGeometry(title->x() - theme::measures().margin, std::min(own, lowest), m_body->width(), height);
    m_foot->setOverHeading(!isBelow);
    m_foot->setVisible(isAhead);
    m_veil->setGeometry(0, lowest - Veil::Height, m_body->width(), Veil::Height);
    m_veil->setVisible(isBelow);
    m_scroll->keepFree(isBelow ? height : 0);
}

void RowPanel::goToSettings()
{
    rest();                                                 // Switches come to where the heading was.
    m_way->jump(scrollPosition());
    m_way->go(settingsTop() - SectionTop - rise(), theme::current().motion().slide, theme::current().motion().out);
}

void RowPanel::watchName()
{
    placeFoot();
    const PanelRow* header = m_rows.value(QStringLiteral("app.header"));
    const bool inSight = header && m_places.value(const_cast<PanelRow*>(header)).to.top() + theme::current().line(Text::Title) > scrollPosition() + rise();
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
    const int from = scrollPosition() == 0 ? 0 : scrollPosition() + rise() + FocusMargin;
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
