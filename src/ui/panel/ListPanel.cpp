/**
 * @file ListPanel.cpp
 * @brief See ListPanel.h.
 */
#include "ui/panel/ListPanel.h"

#include "ui/Motion.h"
#include "ui/controls/Button.h"
#include "ui/controls/TextBlock.h"
#include "ui/panel/PanelRows.h"

#include <QApplication>
#include <QPainter>
#include <QResizeEvent>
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

constexpr int GroundLeft = 8;                               // Where a group's ground begins, then its rows, then the text.
constexpr int RowLeft = 12;
constexpr int GroundPadding = 4;
constexpr int RestMs = 500;
constexpr int NewMs = 160;                                  // What was not there before fades in.
constexpr int Travel = 60;                                  // An app that goes farther lies above the others meanwhile.
constexpr int Slip = 16;                                    // The panel comes from so far left.
constexpr int SectionTop = 6;                               // Above a section that begins at the panel's upper edge.
constexpr int VeilHeight = 28;                              // The text of a row that comes into sight for the keyboard stands above it.
constexpr int GearFoot = 6;                                 // The rail's gear stands so far above the lower edge.

bool needsGround(const panel::Group& group)
{
    return std::ranges::any_of(group.items, [](const Item& item)
    {
        return item.kind == Kind::Switch || item.kind == Kind::Choice || item.kind == Kind::Stepper || item.kind == Kind::App;
    });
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
        const double rest = 1 - m_panel.m_slide->value();
        for (const Ground& ground : std::as_const(m_panel.m_grounds))
        {
            const QRectF now(ground.to.left(), ground.to.top() + ground.off * rest, ground.to.width(), ground.to.height() + ground.grow * rest);
            theme::fillRounded(painter, now, theme.measures().groundRadius, theme::withAlpha(theme.colours().group, ground.isNew ? m_panel.m_grow->value() : 1.0));
        }
    }
    void resizeEvent(QResizeEvent* event) override
    {
        if (event->size().width() != event->oldSize().width()) { m_panel.arrange(false); }
    }

private:
    ListPanel& m_panel;                                     ///< Its parent's parent.
};

/** Rows go out before the foot. Cut off right above it they would look as if they belonged to it. */
class ListPanel::Veil : public QWidget
{
public:
    explicit Veil(QWidget* parent) : QWidget(parent) { setAttribute(Qt::WA_TransparentForMouseEvents); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const QColor ground = theme::colours().frame;
        QLinearGradient out(0, 0, 0, height());
        for (const auto& [at, share] : { std::pair(0.0, 0.0), std::pair(.4, .3), std::pair(1.0, 1.0) }) { out.setColorAt(at, theme::withAlpha(ground, share)); }
        QPainter(this).fillRect(rect(), out);
    }
};

/** The heading of the settings while its own place is below the edge. As tall as the gear beside it, and level with it. */
class ListPanel::Foot : public ShellButton
{
public:
    explicit Foot(QuietScroll* scroll) : ShellButton(scroll), m_scroll(scroll)
    {
        setTexts(QStringLiteral("Go to the settings"), {});
        setCursor(Qt::PointingHandCursor);
    }

    void setWord(const QString& word) { m_word = word; }
    QRect wordRect() const
    {
        const Theme& theme = theme::current();
        const int line = theme.line(Text::Title);
        return { theme.measures().margin, (theme.measure(theme.measures().tile) - line) / 2, QFontMetrics(theme.font(Text::Title, true)).horizontalAdvance(m_word), line };
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme& theme = theme::current();
        const ControlState state = controlState();
        const QRect word = wordRect();
        const double side = theme.measure(14);
        const QRectF sign(word.right() + 1 + theme.measure(7), word.center().y() + 2 - side / 2, side, side);
        QPainter painter(this);
        painter.setPen(theme.colours().ink);
        textblock::paint(painter, word.adjusted(0, 0, 8, 0), m_word, theme.font(Text::Title, true), word.height());
        drawGlyph(painter, Glyph::Down, sign, state.over ? theme.colours().ink : theme.colours().quiet);
        if (state.focus) { theme.paintFocus(painter, QRectF(word).united(sign).adjusted(-8, -4, 8, 4), theme.measures().rowRadius); }
    }

    /** A scroll area takes the wheel from its viewport only, and this lies beside that. */
    void wheelEvent(QWheelEvent* event) override { QApplication::sendEvent(m_scroll->viewport(), event); }

private:
    QuietScroll* m_scroll;
    QString m_word;
};

ListPanel::ListPanel(QWidget* parent)
    : PanelView(parent), m_body(new Body(*this)), m_scroll(new QuietScroll(m_body, true, this)), m_veil(new Veil(m_scroll)), m_foot(new Foot(m_scroll)),
      m_slide(new Tween(this, [this](double) { place(); m_body->update(); })), m_grow(new Tween(this, [this](double) { m_body->update(); })),
      m_in(new Tween(this, [this](double value) { m_scroll->move(-qRound(Slip * (1 - value)), 0); })),
      m_way(new Tween(this, [this](double position) { scrollTo(qRound(position)); })), m_fade(new Fade(m_scroll))
{
    for (Tween* tween : { m_slide, m_grow, m_in }) { tween->jump(1); }
    m_veil->hide();
    m_foot->hide();
    setAccessibleName(QStringLiteral("Settings"));
    m_scroll->verticalScrollBar()->setSingleStep(theme::current().measure(theme::measures().row));
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, &ListPanel::watchName);
    connect(m_foot, &QPushButton::clicked, this, &ListPanel::goToSettings);
    // Into the panel with Tab from outside: the scroll area only follows the focus inside it.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now)
    {
        if (PanelRow* row = rowOf(now)) { m_scroll->reveal(m_places.contains(row) ? m_places.value(row).to : row->geometry(), 16); }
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
        m_new.append(label);
    }
    label->setPlain(text);
    return label;
}

void ListPanel::render(const panel::Content& content)
{
    const bool first = m_rows.isEmpty();
    const auto app = [](const Item* header) { return header && header->service ? header->service->id : QString(); };
    const bool otherApp = app(m_content.find(QStringLiteral("app.header"))) != app(content.find(QStringLiteral("app.header")));
    const QString total = m_labels.contains(QStringLiteral("apps.total")) ? m_labels.value(QStringLiteral("apps.total"))->text() : QString();
    m_content = content;

    const QWidget* focus = window()->focusWidget();
    PanelRow* focused = rowOf(focus);
    const bool wasCommand = focused && focused->command() == focus && focus;
    QStringList commands;                                   // Rows with a command, from top to bottom, as they were.
    if (wasCommand)
    {
        QVector<PanelRow*> all(m_rows.cbegin(), m_rows.cend());
        std::ranges::sort(all, {}, [this](PanelRow* row) { return m_places.value(row).to.top(); });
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
                if (row && canShow(*row, item)) { row->render(item); }
                else
                {
                    row = makePanelRow(item, m_body);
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
        m_places.remove(row);
        row->hide();
        row->deleteLater();                                 // Its own command may have asked for this.
    }

    const bool moved = !first && order != m_order;
    m_order = order;
    if (moved) { m_rest.setRemainingTime(RestMs); }
    arrange(!first);
    if (PanelRow* header = m_rows.value(QStringLiteral("app.header")); header && otherApp && !first) { appear(header, theme::current().motion().move); }
    if (Label* now = m_labels.value(QStringLiteral("apps.total")); now && !total.isEmpty() && now->text() != total) { appear(now, theme::current().motion().slide); }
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
        if (section.id == QLatin1String("settings") && previous)
        {
            QWidget::setTabOrder(previous, m_foot);
            previous = m_foot;
        }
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

int ListPanel::layOut()
{
    const Theme& theme = theme::current();
    const int width = m_body->width();
    const int textLeft = theme.measures().margin;
    const int textWidth = width - textLeft - RowLeft;       // Up to the text's right edge.
    const int rowWidth = width - RowLeft - 4;
    int column = theme.measure(56);
    for (const PanelRow* row : std::as_const(m_rows)) { column = std::max(column, row->neededColumn()); }
    for (PanelRow* row : std::as_const(m_rows)) { row->setColumn(column); }

    QSet<QString> used;
    QString inGroup;                                        // The one that is being laid out.
    const auto put = [&](QWidget* widget, const QRect& to, QColor Colours::* ground = nullptr) { m_places.insert(widget, { .to = to, .group = inGroup, .ground = ground }); };
    const auto text = [&](const QString& key, Text size, QColor Colours::* colour, bool strong, const QString& words)
    {
        used.insert(key);
        return label(key, size, colour, strong, words);
    };

    int y = SectionTop;
    bool firstSection = true;
    for (const panel::Section& section : std::as_const(m_content.sections))
    {
        inGroup = section.id;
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
                const int right = textLeft + textWidth - column - theme.measure(10);
                const int middle = (textLeft + right) / 2;  // Its left edge must not move with the number of digits.
                total->setAlignment(Qt::AlignRight);
                put(total, { middle, y, right - middle, theme.line(Text::Title) });
                put(unit, { right + theme.measure(4), y + total->baseline() - unit->baseline(), unit->sizeHint().width(), theme.line(Text::Small) });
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
                Label* title = text(group.id + QStringLiteral(".title"), Text::Body, &Colours::ink, true, group.title);
                const int wide = std::min(title->sizeHint().width(), textWidth);
                put(title, { textLeft, y, wide, title->heightForWidth(wide) });
                y += title->heightForWidth(wide);
                if (!group.aside.isEmpty())
                {
                    Label* aside = text(group.id + QStringLiteral(".aside"), Text::Small, &Colours::quiet, false, group.aside);
                    const int top = y - theme.line(Text::Body) + title->baseline() - aside->baseline();
                    put(aside, { textLeft + wide + theme.measure(7), top, aside->sizeHint().width(), theme.line(Text::Small) });
                    y += 1;                                 // The two baselines make such a line a little higher.
                }
                y += ground ? 6 : 4;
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
                    // Words beside each other, as many as fit. Such a row is larger than its button by the room for a ring.
                    constexpr int Room = ShellButton::RingRoom;
                    const auto sizeOf = [](const PanelRow* command) { return command->sizeHint() - QSize(2 * Room, 2 * Room); };
                    int x = textLeft;
                    const int right = textLeft + textWidth + 8;
                    const int high = sizeOf(row).height();
                    for (; i < group.items.size() && group.items.at(i).kind == Kind::Command; ++i)
                    {
                        PanelRow* next = m_rows.value(group.items.at(i).id);
                        const int wide = sizeOf(next).width();
                        if (x > textLeft && x + wide > right) { x = textLeft; y += high + 6; }
                        put(next, QRect(x, y, wide, high).adjusted(-Room, -Room, Room, Room));
                        x += wide + 4;
                    }
                    --i;
                    y += high;
                }
                else if (standsInColumns(item))
                {
                    const int half = (textWidth - 16) / 2 + 16;
                    PanelRow* next = i + 1 < group.items.size() && standsInColumns(group.items.at(i + 1)) ? m_rows.value(group.items.at(i + 1).id) : nullptr;
                    const int height = std::max(row->heightForWidth(half), next ? next->heightForWidth(half) : 0);
                    put(row, { RowLeft, y, half, height }, under);
                    if (next) { put(next, { RowLeft + half, y, half, height }, under); ++i; }
                    y += height;
                }
                else
                {
                    const int height = row->heightForWidth(rowWidth);
                    put(row, { RowLeft, y, rowWidth, height }, item.open ? &Colours::chosen : under);
                    y += height;
                }
            }
            if (ground)
            {
                y += GroundPadding;
                m_grounds.append({ .group = group.id, .to = { GroundLeft, top, width - GroundLeft, y - top } });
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
    return y + 28;
}

int ListPanel::anchor(const QHash<QWidget*, Place>& before) const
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

void ListPanel::arrange(bool slides)
{
    const double rest = 1 - m_slide->value();               // Of the movement that may be under way.
    const QHash<QWidget*, Place> before = std::exchange(m_places, {});
    const QVector<Ground> groundsBefore = std::exchange(m_grounds, {});
    const int height = layOut();

    bool moves = false;
    bool grounds = m_grounds.size() != groundsBefore.size();
    if (slides)
    {
        for (auto place = m_places.cbegin(); place != m_places.cend(); ++place)
        {
            const auto old = before.constFind(place.key());
            moves = moves || (old != before.cend() && old->to.topLeft() != place->to.topLeft());
        }
    }
    const int scrolled = scrollPosition();
    if (m_body->minimumHeight() != height) { m_body->setMinimumHeight(height); }
    // Like in a browser, what is in sight stays when something above it comes or goes.
    if (moves) { scrollTo(scrolled + anchor(before)); }
    const int shift = scrollPosition() - scrolled;

    for (auto place = m_places.begin(); place != m_places.end(); ++place)
    {
        const auto old = before.constFind(place.key());
        if (old == before.cend()) { continue; }
        place->off = old->off;
        place->groundBefore = old->groundBefore;
        if (!moves) { continue; }
        // From where it is now, which may be in the middle of a movement.
        place->off = old->to.topLeft() + (QPointF(old->off) * rest).toPoint() + QPoint(0, shift) - place->to.topLeft();
        const bool travels = place->ground && place->group != old->group && std::abs(place->off.y()) > Travel;
        place->groundBefore = travels ? old->ground : nullptr;
        if (travels) { place.key()->raise(); }
    }
    for (Ground& ground : m_grounds)
    {
        const auto old = std::ranges::find(groundsBefore, ground.group, &Ground::group);
        if (old == groundsBefore.end())
        {
            ground.isNew = slides && !groundsBefore.isEmpty();
            if (ground.isNew) { m_grow->jump(0); }
            grounds = true;
            continue;
        }
        grounds = grounds || old->to != ground.to;
        ground.isNew = old->isNew;
        ground.off = moves ? old->to.top() + qRound(old->off * rest) + shift - ground.to.top() : old->off;
        ground.grow = moves ? old->to.height() + qRound(old->grow * rest) - ground.to.height() : old->grow;
    }
    if (moves)
    {
        m_slide->jump(0);
        m_slide->go(1, theme::current().motion().slide, theme::current().motion().out);
    }
    m_grow->go(1, NewMs, QEasingCurve::Linear);
    place();
    if (grounds || moves) { m_body->update(); }
    for (const QPointer<QWidget>& widget : std::exchange(m_new, {})) { if (slides && widget) { appear(widget, NewMs); } }
}

void ListPanel::place()
{
    const double share = m_slide->value();
    const Colours& colours = theme::colours();
    for (auto entry = m_places.begin(); entry != m_places.end(); ++entry)
    {
        entry.key()->setGeometry(entry->to.translated((QPointF(entry->off) * (1 - share)).toPoint()));
        if (!entry->groundBefore) { continue; }
        static_cast<PanelRow*>(entry.key())->setGround(share < 1 ? theme::mix(colours.*(entry->groundBefore), colours.*(entry->ground), share) : QColor());
        if (share >= 1) { entry->groundBefore = nullptr; }
    }
    watchName();
}

void ListPanel::appear(QWidget* widget, int milliseconds)
{
    if (!m_fade->isMoving()) { Fade::appear(widget, milliseconds); }
}

void ListPanel::showList(PanelRow* row)
{
    // While one list opens and another closes above it, the row that was pressed stays under the pointer.
    PanelRow* const still = m_open ? m_open.data() : row;
    const int before = m_places.value(still).to.top() - scrollPosition();
    arrange(false);
    const QRect now = m_places.value(still).to;
    scrollTo(now.top() - before);
    if (m_open) { m_scroll->reveal(now.adjusted(0, 0, 0, 4), 16); }
}

void ListPanel::arrive()
{
    const Motion& motion = theme::current().motion();
    if (!m_in->isMoving()) { m_in->jump(0); m_fade->jump(0); } // Else it was just leaving.
    m_in->go(1, motion.slide, motion.out);
    m_fade->go(1, motion.move, QEasingCurve::Linear);
}

void ListPanel::leave()
{
    const Motion& motion = theme::current().motion();
    for (Fade* inner : m_body->findChildren<Fade*>()) { inner->jump(1); }
    m_in->go(0, motion.move, motion.in);
    m_fade->go(0, motion.move, QEasingCurve::Linear);
}

void ListPanel::resizeEvent(QResizeEvent*)
{
    m_scroll->resize(size());
    placeFoot();
}

void ListPanel::setScrollPosition(int position)
{
    scrollTo(position);
}

void ListPanel::scrollTo(int position)
{
    // The scroll area learns of a new height from an event; here it has to know at once.
    m_body->resize(m_scroll->viewport()->width(), std::max(m_scroll->viewport()->height(), m_body->minimumHeight()));
    m_scroll->verticalScrollBar()->setValue(position);
}

int ListPanel::settingsTop() const
{
    const Label* title = m_labels.value(QStringLiteral("settings.title"));
    return title ? m_places.value(const_cast<Label*>(title)).to.top() : 0;
}

void ListPanel::placeFoot()
{
    const Label* title = m_labels.value(QStringLiteral("settings.title"));
    if (!title) { return; }
    m_foot->setWord(title->text());
    const int height = theme::current().measure(theme::measures().tile) + GearFoot;
    const int top = this->height() - height;
    const bool isBelow = settingsTop() - scrollPosition() > top + m_foot->wordRect().top();
    m_foot->setGeometry(0, top, m_body->width(), height);
    m_foot->setVisible(isBelow);
    m_veil->setGeometry(0, top - VeilHeight, m_body->width(), VeilHeight);
    m_veil->setVisible(isBelow);
    m_scroll->keepFree(isBelow ? height : 0);
}

void ListPanel::goToSettings()
{
    const bool byKeyboard = m_foot->hasFocus();
    m_way->jump(scrollPosition());
    m_way->go(settingsTop() - SectionTop, theme::current().motion().slide, theme::current().motion().out, [this, byKeyboard]
    {
        if (byKeyboard) { focusItem(QStringLiteral("settings.popups")); }
    });
}

void ListPanel::watchName()
{
    placeFoot();
    const PanelRow* header = m_rows.value(QStringLiteral("app.header"));
    const bool inSight = header && m_places.value(const_cast<PanelRow*>(header)).to.top() + theme::current().line(Text::Title) > scrollPosition();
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
