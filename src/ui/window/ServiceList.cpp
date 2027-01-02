/**
 * @file ServiceList.cpp
 * @brief See ServiceList.h. Reordering moves nothing until the drop: a marker shows where the app would land, and a ring the folder that it
 *        would be in.
 */
#include "ui/window/ServiceList.h"

#include "ui/Format.h"
#include "ui/controls/Drop.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <utility>

namespace hub
{

namespace
{

constexpr int DragLeaveSlack = 60; // Letting go this far beside the list cancels the drag.
constexpr int RestSlack = 5;       // A hand that rests is not quite still.

} // namespace

ServiceList::ServiceList(HubActions& actions, QWidget* parent)
    : QWidget(parent), m_actions(actions), m_slide(new Tween(this, [this](double) { placeTiles(); })), m_plate(new Tween(this, [this](double) { update(); })),
      m_plateShown(new Tween(this, [this](double) { update(); })),
      m_run(new Beat(this, theme::current().motion().wait, theme::current().motion().waitStep, [this]
      {
          for (AppTile* tile : std::as_const(m_tiles)) { if (tile->tile().loading) { tile->update(); } }
      }))
{
    setAccessibleName(QStringLiteral("Apps"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_rest.setSingleShot(true);
    m_rest.setInterval(RestMs);
    connect(&m_rest, &QTimer::timeout, this, [this]
    {
        m_isJoining = true;
        m_gap = -1;
        update();
        m_target->update();
    });
    if (!theme::current().hasDrops()) { return; }
    m_drop = new Drop(this, theme::measures().plateRadius, [this](QPainter& painter) { paintTiles(painter, m_drop->geometry(), false); },
                      [this](QPainter& painter) { paintTiles(painter, m_drop->geometry(), true); });
}

int ServiceList::pitch()
{
    return theme::current().measure(theme::measures().tile);
}

QSize ServiceList::sizeHint() const
{
    return { pitch(), std::max(count() * pitch(), m_lowest) };
}

int ServiceList::unreadBetween(int top, int bottom) const
{
    int unread = 0;
    for (qsizetype index = 0; index < m_tiles.size(); ++index)
    {
        const int y = int(index) * pitch() + pitch() / 2;
        if (y >= top && y < bottom) { unread += m_tiles.at(index)->tile().unread; }
    }
    return unread;
}

void ServiceList::render(const HubSnapshot& snapshot)
{
    m_snapshot = snapshot;
    bool changed = false;
    bool counted = false;
    qsizetype position = 0;
    const bool isFirst = m_tiles.isEmpty();
    int newProgram = -1;
    int unfolded = -1;
    const QVector<rail::Tile> tiles = rail::tiles(snapshot);
    for (const rail::Tile& tile : tiles)
    {
        const auto begin = m_tiles.begin() + position;
        const auto found = std::find_if(begin, m_tiles.end(), [&tile](const AppTile* made) { return made->id() == tile.service.id; });
        if (tile.isUnfolded && found != m_tiles.end() && !(*found)->tile().isUnfolded) { unfolded = int(position); }
        if (found == m_tiles.end())
        {
            auto* made = new AppTile(*this, tile);
            connect(made, &QPushButton::clicked, this, [this, made]
            {
                if (made->tile().isFolder()) { emit triggered({ panel::Verb::Unfold, made->id(), !made->tile().isUnfolded }); }
                else if (made->tile().isProgram) { emit triggered({ panel::Verb::OpenProgram, made->id() }); }
                else { emit activated(made->id()); }
            });
            const bool comesOut = unfolded >= 0 && tile.folder == m_tiles.at(unfolded)->id();
            if (comesOut)
            {
                made->move(0, m_tiles.at(unfolded)->y());
                made->stackUnder(m_tiles.at(unfolded));     // Which can be pressed again at once.
            }
            made->slideFrom(comesOut ? made->y() : -1);
            m_tiles.insert(position, made);
            made->show();
            changed = true;
            if (tile.isProgram && !isFirst) { newProgram = int(position); }
        }
        else if (found != begin)
        {
            std::rotate(begin, found, found + 1);
            changed = true;
        }
        changed = changed || m_tiles.at(position)->tile().folder != tile.folder;
        counted = counted || m_tiles.at(position)->tile().badge != tile.badge;
        m_tiles.at(position)->render(tile);
        ++position;
    }
    QString heir;                                           // What had the keyboard is in a folder now, or came out of one.
    if (position < m_tiles.size())
    {
        for (qsizetype index = position; index < m_tiles.size(); ++index)
        {
            AppTile* tile = m_tiles.at(index);
            if (tile == m_dragged || tile == m_target) { cancelDrag(); }
            if (window()->focusWidget() == tile) { heir = tile->tile().isFolder() ? tile->tile().apps.first().id : tile->id(); }
            tile->hide();
            tile->deleteLater(); // It may be handling the very click that removed it.
        }
        m_tiles.resize(position);
        changed = true;
    }
    if (changed)
    {
        m_gap = -1;                                         // It counts the tiles.
        updateGeometry();
        slideTiles();
        update();
    }
    movePlate();
    for (AppTile* tile : std::as_const(m_tiles))
    {
        const bool holds = std::ranges::any_of(tile->tile().apps, [&](const Service& app) { return app.id == heir; });
        if (!heir.isEmpty() && (holds || tile->id() == heir)) { tile->setFocus(Qt::OtherFocusReason); break; }
    }
    setTabStop();
    runPulse();
    if (changed || counted) { emit contentChanged(); }
    // Another app was opened, perhaps with a key or from the panel. Else the list stays where the user has scrolled it.
    const QString open = m_open < 0 ? QString() : snapshot.activeId;
    if (std::exchange(m_openId, open) != open && m_open >= 0 && !m_dragged) { reveal(m_open); }
    if (!changed) { return; }
    if (unfolded >= 0)
    {
        reveal(unfolded + tilesIn(m_tiles.at(unfolded)->id()) - 1);
        reveal(unfolded);                                   // Where there is no room for all of it.
        return;
    }
    // It never becomes the open one, so nothing else would show the user what he has just added.
    if (newProgram >= 0) { reveal(newProgram); return; }
    const auto focused = std::ranges::find_if(m_tiles, [](const AppTile* tile) { return tile->hasFocus(); });
    if (focused != m_tiles.end()) { reveal(int(focused - m_tiles.begin())); }
}

void ServiceList::reveal(int index)
{
    emit revealRequested({ 0, index * pitch(), width(), pitch() });
}

void ServiceList::slideTiles()
{
    // What is new stands at its place at once; the others give it room.
    bool moves = false;
    for (qsizetype index = 0; index < m_tiles.size(); ++index)
    {
        AppTile* tile = m_tiles.at(index);
        const int to = int(index) * pitch();
        tile->slideFrom(tile->slidesFrom() < 0 ? to : tile->y());
        moves = moves || tile->slidesFrom() != to;
        if (!tile->tile().isFolder()) { continue; }
        const int reach = tilesIn(tile->id()) * pitch();
        const int before = tile->reachAt(m_slide->value());
        tile->reachDown(before > 0 ? before : reach, reach);
        moves = moves || (before > 0 && before != reach);
    }
    m_slide->jump(moves ? 0 : 1);
    if (moves) { m_slide->go(1, theme::current().motion().slide, theme::current().motion().out); }
    placeTiles();
}

void ServiceList::placeTiles()
{
    const double way = m_slide->value();
    int lowest = 0;
    for (qsizetype index = 0; index < m_tiles.size(); ++index)
    {
        AppTile* tile = m_tiles.at(index);
        const int to = int(index) * pitch();
        tile->setGeometry(0, qRound(tile->slidesFrom() + (to - tile->slidesFrom()) * way), width(), pitch());
        lowest = std::max(lowest, tile->y() + std::max(pitch(), tile->reachAt(way)));
    }
    if (!m_snapshot.folders.isEmpty()) { update(); }        // Their grounds.
    if (std::exchange(m_lowest, lowest) == lowest) { return; }
    updateGeometry();
    emit contentChanged();
}

int ServiceList::tilesIn(const QString& folder) const
{
    return int(std::ranges::count_if(m_tiles, [&](const AppTile* tile) { return tile->tile().folder == folder; }));
}

void ServiceList::movePlate()
{
    const auto open = std::ranges::find_if(m_tiles, [](const AppTile* tile) { return tile->tile().open; });
    const int at = open == m_tiles.end() ? -1 : int(open - m_tiles.begin());
    const std::optional<Service> before = m_plateOf;
    if (at >= 0) { m_plateOf = m_tiles.at(at)->tile().service; }
    if (at == m_open) { return; }
    const Motion& motion = theme::current().motion();
    if (m_drop && at < 0) { m_drop->stop(); }
    if (at < 0) { m_plateShown->go(0, motion.quick, QEasingCurve::Linear, [this] { m_plateOf.reset(); }); }
    else if (m_open < 0)
    {
        m_plate->jump(at);
        m_plateShown->go(1, motion.quick, QEasingCurve::Linear);
    }
    else if (m_drop)
    {
        m_plate->jump(at);
        const Theme& theme = theme::current();
        m_drop->go(plateAt(m_open), plateAt(at), before ? theme.appColour(*before) : QColor(), theme.appColour(*m_plateOf));
    }
    else { m_plate->go(at, motion.slide, motion.out); }
    m_open = at;
    update();
}

QRectF ServiceList::plateAt(double index) const
{
    return theme::current().plateOf(QRectF(0, index * pitch(), width(), pitch()));
}

void ServiceList::paintTiles(QPainter& painter, const QRect& area, bool marks) const
{
    const Theme& theme = theme::current();
    for (const AppTile* tile : m_tiles)
    {
        if (!tile->geometry().intersects(area)) { continue; }
        const auto paint = marks ? &Theme::paintTileMarks : &Theme::paintTilePicture;
        (theme.*paint)(painter, tile->geometry(), tile->tile(), tile->tileState(), tile->tileMotion());
    }
}

void ServiceList::runPulse()
{
    const bool seen = isVisible() && !window()->isMinimized();
    m_run->run(seen ? static_cast<int>(std::ranges::count_if(m_tiles, [](const AppTile* tile) { return tile->tile().loading; })) : 0);
}

void ServiceList::setTabStop()
{
    // One Tab stop for the whole list; the arrow keys move inside it.
    AppTile* stop = m_tiles.isEmpty() ? nullptr : m_tiles.front();
    for (AppTile* tile : std::as_const(m_tiles))
    {
        if (tile->hasFocus()) { stop = tile; break; }
        if (tile->tile().open) { stop = tile; }
    }
    for (AppTile* tile : std::as_const(m_tiles))
    {
        const Qt::FocusPolicy policy = tile == stop ? Qt::TabFocus : Qt::NoFocus;
        if (tile->focusPolicy() != policy) { tile->setFocusPolicy(policy); }
    }
}

void ServiceList::focusOpenApp()
{
    const auto stop = std::ranges::find_if(m_tiles, [](const AppTile* tile) { return tile->focusPolicy() == Qt::TabFocus; });
    if (stop != m_tiles.end()) { (*stop)->setFocus(Qt::TabFocusReason); }
}

void ServiceList::resizeEvent(QResizeEvent*)
{
    placeTiles();
}

void ServiceList::showEvent(QShowEvent*)
{
    if (m_window != window())
    {
        if (m_window) { m_window->removeEventFilter(this); }
        m_window = window();
        m_window->installEventFilter(this);
    }
    runPulse();
}

bool ServiceList::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::WindowStateChange) { runPulse(); }
    if (event->type() == QEvent::WindowBlocked) { cancelDrag(); } // By a question. The release will not come any more.
    return QWidget::eventFilter(watched, event);
}

void ServiceList::hideEvent(QHideEvent*)
{
    cancelDrag();
    runPulse();
}

void ServiceList::paintEvent(QPaintEvent*)
{
    const Theme& theme = theme::current();
    QPainter painter(this);
    for (const AppTile* tile : m_tiles)
    {
        if (!tile->tile().isFolder() && !isJoining(tile)) { continue; }
        const int down = tile->tile().isFolder() ? tile->reachAt(m_slide->value()) : pitch();
        theme.paintFolderGround(painter, QRectF(0, tile->y(), width(), down), isJoining(tile) || (m_gap >= 0 && tile->id() == m_into));
    }
    if (m_plateOf && !(m_drop && (m_drop->isMoving() || m_open >= 0)))
    {
        painter.setOpacity(m_plateShown->value());
        theme.paintPlate(painter, QRectF(0, m_plate->value() * pitch(), width(), pitch()), { .chosen = true }, &*m_plateOf);
        painter.setOpacity(1.0);
    }
    if (m_gap < 0) { return; }
    // Behind the last one of a folder the marker is still on its ground, between the round corners.
    const bool isLast = !m_into.isEmpty() && (m_gap == m_tiles.size() || m_tiles.at(m_gap)->tile().folder != m_into);
    const int y = std::clamp(m_gap * pitch() - (isLast ? 7 : 2), 0, height() - 3);
    const int side = isLast ? 17 : 12;
    theme::fillRounded(painter, QRectF(side, y, width() - 2 * side, 3), 2, theme::colours().ink);
}

void ServiceList::beginDrag(AppTile* tile)
{
    if (m_tiles.size() < 2) { return; }
    m_dragged = tile;
    for (AppTile* one : std::as_const(m_tiles)) { if (one == tile || one->tile().folder == tile->id()) { one->setDragged(true); } } // A folder with its apps.
}

bool ServiceList::canJoin(const AppTile* target) const
{
    const rail::Tile& tile = m_dragged->tile();
    return target != m_dragged && !tile.isFolder() && (target->tile().isFolder() ? target->id() != tile.folder : target->tile().folder.isEmpty());
}

void ServiceList::moveDrag(QPoint position)
{
    if (!m_dragged) { return; }
    const bool beside = position.x() < -DragLeaveSlack || position.x() > width() + DragLeaveSlack;
    const int at = int(std::floor(double(position.y()) / pitch()));
    const int within = position.y() - at * pitch();
    AppTile* const over = beside ? nullptr : m_tiles.value(at);
    AppTile* const middle = over && canJoin(over) && std::abs(2 * within - pitch()) < pitch() / 2 ? over : nullptr;
    if (middle != m_target || (!m_isJoining && (position - m_restsAt).manhattanLength() > RestSlack))
    {
        if (std::exchange(m_isJoining, false))
        {
            m_target->update();
            update();
        }
        m_target = middle;
        m_restsAt = position;
        if (middle) { m_rest.start(); }
        else { m_rest.stop(); }
    }

    int gap = beside || m_isJoining ? -1 : std::clamp(at + (2 * within > pitch() ? 1 : 0), 0, count());
    const rail::Tile none;
    const rail::Tile& tile = over ? over->tile() : none;
    // The lower half of an open folder's own tile is its first place, and the lower half of its last app is its last.
    QString into = !tile.isFolder() || (tile.isUnfolded && gap > at) ? tile.folder : QString();
    if (m_dragged->tile().isFolder() && !into.isEmpty())
    {
        // No folder gets into another: it goes before or behind it, whichever is nearer.
        const int first = int(std::ranges::find_if(m_tiles, [&](const AppTile* one) { return one->id() == into; }) - m_tiles.begin());
        gap = 2 * (gap - first) <= tilesIn(into) ? first : first + tilesIn(into);
        into.clear();
    }
    std::swap(gap, m_gap);
    std::swap(into, m_into);
    if (!landing()) { m_gap = -1; }
    if (gap != m_gap || into != m_into) { update(); }
    emit revealRequested(QRect(0, position.y() - 40, width(), 80));
}

std::optional<format::Arrangement> ServiceList::landing() const
{
    if (m_isJoining) { return format::join(m_snapshot, m_dragged->id(), m_target->id()); }
    if (m_gap < 0) { return std::nullopt; }
    const rail::Tile next = m_gap < count() ? m_tiles.at(m_gap)->tile() : rail::Tile();
    return format::drop(m_snapshot, m_dragged->id(), next.isFolder() ? next.apps.first().id : next.service.id, m_into);
}

void ServiceList::endDrag()
{
    if (!m_dragged) { return; }
    const std::optional<format::Arrangement> next = landing();
    cancelDrag();
    if (!next) { return; }
    if (next->folders == m_snapshot.folders) { m_actions.reorderServices(next->ids); }
    else { m_actions.setFolders(next->folders, next->ids); }
}

void ServiceList::cancelDrag()
{
    if (!m_dragged) { return; }
    for (AppTile* tile : std::as_const(m_tiles)) { tile->setDragged(false); }
    m_dragged = nullptr;
    m_target = nullptr;
    m_isJoining = false;
    m_rest.stop();
    m_gap = -1;
    update();
}

bool ServiceList::handleKey(AppTile* tile, QKeyEvent* event)
{
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const bool up = event->key() == Qt::Key_Up;
    const bool down = event->key() == Qt::Key_Down;
    if (modifiers == Qt::AltModifier && (up || down))
    {
        // The tile moves with its app, so it keeps the focus after the new order is drawn.
        if (const auto order = format::moveAmongVisible(m_snapshot, tile->id(), up ? -1 : 1)) { m_actions.reorderServices(*order); }
        return true;
    }
    if (modifiers != Qt::NoModifier) { return false; }
    const qsizetype last = m_tiles.size() - 1;
    qsizetype target = m_tiles.indexOf(tile);
    if (up) { --target; }
    else if (down) { ++target; }
    else if (event->key() == Qt::Key_Home) { target = 0; }
    else if (event->key() == Qt::Key_End) { target = last; }
    else { return false; }
    AppTile* next = m_tiles.at(std::clamp<qsizetype>(target, 0, last));
    next->setFocus(Qt::TabFocusReason);
    setTabStop();
    reveal(int(m_tiles.indexOf(next)));
    return true;
}

void ServiceList::showMenu(AppTile* tile, const QPoint& globalPosition)
{
    const QVector<rail::MenuEntry> entries = rail::menu(m_snapshot, tile->id());
    if (entries.isEmpty()) { return; }
    // popup() returns at once. The menu is a child, and every handler has the list as context: if the window goes while
    // the menu is open, both go with it.
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setAccessibleName(tile->tile().isFolder() ? tile->tile().tip : format::singleLine(tile->tile().service.name));
    fillMenu(*menu, entries);
    menu->popup(globalPosition);
}

void ServiceList::fillMenu(QMenu& menu, std::span<const rail::MenuEntry> entries)
{
    for (const rail::MenuEntry& entry : entries)
    {
        if (entry.text.isEmpty()) { menu.addSeparator(); continue; }
        if (!entry.entries.empty()) { fillMenu(*menu.addMenu(entry.text), entry.entries); continue; }
        QAction* action = menu.addAction(entry.text, this, [this, what = entry.action] { emit triggered(what); });
        action->setEnabled(entry.enabled);
        if (entry.checked)
        {
            action->setCheckable(true);
            action->setChecked(*entry.checked);
        }
    }
}

// --------------------------------------------------------------------------------------------------------------- tile

AppTile::AppTile(ServiceList& list, const rail::Tile& tile)
    : ShellButton(&list), m_list(list), m_tile(tile), m_rest(new Tween(this, [this](double) { update(); })), m_mark(new Tween(this, [this](double) { update(); }))
{
    m_rest->jump(tile.resting ? 1 : 0);
    m_mark->jump(1);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setObjectName(tile.service.id);                         // For ClickRow: what it says changes with every message.
    setOnce(tile.isFolder());                               // A double click on a folder opens it, and does not close it again.
    describe();
}

void AppTile::describe()
{
    setTexts(m_tile.description, m_tile.isFolder() ? m_tile.tip : m_tile.description);
    // Else only the plate says so.
    const QString open = m_tile.isFolder() ? format::singleLine(m_tile.service.name) + QStringLiteral(" is open") : QStringLiteral("open");
    if (const QString place = m_tile.open ? open : QString(); accessibleDescription() != place) { setAccessibleDescription(place); }
}

void AppTile::render(const rail::Tile& tile)
{
    if (m_tile == tile) { return; }
    const Motion& motion = theme::current().motion();
    const bool marked = !m_tile.badge.isEmpty() || m_tile.trouble;
    const bool rested = m_tile.resting;
    m_tile = tile;
    describe();
    if (rested != tile.resting) { m_rest->go(tile.resting ? 1 : 0, motion.slide, motion.out); }
    if (!marked && (!tile.badge.isEmpty() || tile.trouble))
    {
        m_mark->jump(0);
        m_mark->go(1, motion.move, QEasingCurve::Linear);
    }
    update();
}

void AppTile::setDragged(bool dragged)
{
    if (m_dragged == dragged) { return; }
    m_dragged = dragged;
    setDown(false);
    setCursor(dragged ? Qt::ClosedHandCursor : Qt::PointingHandCursor);
    update();
}

ControlState AppTile::tileState() const
{
    ControlState state = controlState();
    state.chosen = m_tile.open;
    return state;
}

TileMotion AppTile::tileMotion() const
{
    return { .run = m_list.m_run->phase(), .rest = m_rest->value(), .mark = m_mark->value() };
}

void AppTile::paintEvent(QPaintEvent*)
{
    const Theme& theme = theme::current();
    const ControlState state = controlState();
    QPainter painter(this);
    const double opacity = m_dragged ? .4 : 1.0;
    painter.setOpacity(opacity);
    // The plate of the open app is the list's, because it slides; this is the one of a pointed or focused tile. A drop at rest
    // goes with its app, also while another one is dragged past it.
    if (!m_tile.open) { theme.paintPlate(painter, rect(), state, &m_tile.service); }
    else if (m_list.m_drop && !m_list.m_drop->isMoving())
    {
        painter.setOpacity(opacity * m_list.m_plateShown->value());
        theme.paintPlate(painter, rect(), { .chosen = true }, &m_tile.service);
        painter.setOpacity(opacity);
    }
    const bool joins = m_list.isJoining(this);
    const rail::Tile shown = joins && !m_tile.isUnfolded ? rail::joined(m_tile, m_list.m_dragged->tile()) : m_tile;
    TileMotion motion = tileMotion();
    if (joins) { motion.rest = 0; }
    theme.paintTilePicture(painter, rect(), shown, tileState(), motion);
    if (m_tile.open && state.focus) { theme.paintPlate(painter, rect(), { .focus = true, .warmth = 0.0 }, &m_tile.service); }
    theme.paintTileMarks(painter, rect(), shown, tileState(), motion);
}

void AppTile::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) { m_pressedAt = event->position().toPoint(); }
    ShellButton::mousePressEvent(event);
}

void AppTile::mouseMoveEvent(QMouseEvent* event)
{
    if (event->buttons() == Qt::LeftButton)
    {
        const QPoint position = event->position().toPoint();
        if (!m_dragged && (position - m_pressedAt).manhattanLength() >= QApplication::startDragDistance()) { m_list.beginDrag(this); }
        if (m_dragged)
        {
            m_list.moveDrag(mapToParent(position));
            return;
        }
    }
    ShellButton::mouseMoveEvent(event);
}

void AppTile::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_dragged)
    {
        m_list.endDrag(); // Not a click: the base class must not see it.
        return;
    }
    ShellButton::mouseReleaseEvent(event);
}

void AppTile::keyPressEvent(QKeyEvent* event)
{
    if (!m_list.handleKey(this, event)) { ShellButton::keyPressEvent(event); }
}

void AppTile::contextMenuEvent(QContextMenuEvent* event)
{
    const bool keyboard = event->reason() == QContextMenuEvent::Keyboard;
    m_list.showMenu(this, keyboard ? mapToGlobal(QPoint(width(), height() / 2)) : event->globalPos());
}

} // namespace hub
