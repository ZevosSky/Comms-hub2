/**
 * @file ServiceList.cpp
 * @brief See ServiceList.h. Reordering moves nothing until the drop: a marker shows where the app would land.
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
#include <utility>

namespace hub
{

namespace
{

constexpr int DragLeaveSlack = 60; // Letting go this far beside the list cancels the drag.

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
    return { pitch(), count() * pitch() };
}

int ServiceList::unreadBetween(int top, int bottom) const
{
    int unread = 0;
    for (qsizetype index = 0; index < m_tiles.size(); ++index)
    {
        const int y = int(index) * pitch() + pitch() / 2;
        const ServiceRow* row = y >= top && y < bottom ? m_snapshot.find(m_tiles.at(index)->id()) : nullptr;
        if (row) { unread += std::max(0, row->badge); }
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
    const QVector<rail::Tile> tiles = rail::tiles(snapshot);
    for (const rail::Tile& tile : tiles)
    {
        const auto begin = m_tiles.begin() + position;
        const auto found = std::find_if(begin, m_tiles.end(), [&tile](const AppTile* made) { return made->id() == tile.service.id; });
        if (found == m_tiles.end())
        {
            auto* made = new AppTile(*this, tile);
            connect(made, &QPushButton::clicked, this, [this, made]
            {
                if (made->tile().isProgram) { emit triggered({ panel::Verb::OpenProgram, made->id() }); }
                else { emit activated(made->id()); }
            });
            made->slideFrom(-1);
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
        counted = counted || m_tiles.at(position)->tile().badge != tile.badge;
        m_tiles.at(position)->render(tile);
        ++position;
    }
    if (position < m_tiles.size())
    {
        for (qsizetype index = position; index < m_tiles.size(); ++index)
        {
            AppTile* tile = m_tiles.at(index);
            if (tile == m_dragged) { cancelDrag(); }
            tile->hide();
            tile->deleteLater(); // It may be handling the very click that removed it.
        }
        m_tiles.resize(position);
        changed = true;
    }
    if (changed)
    {
        updateGeometry();
        slideTiles();
        update();
    }
    movePlate();
    setTabStop();
    runPulse();
    if (changed || counted) { emit contentChanged(); }
    // Another app was opened, perhaps with a key or from the panel. Else the list stays where the user has scrolled it.
    const QString open = m_open < 0 ? QString() : m_tiles.at(m_open)->id();
    if (std::exchange(m_openId, open) != open && m_open >= 0 && !m_dragged) { reveal(m_open); }
    if (!changed) { return; }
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
    }
    m_slide->jump(moves ? 0 : 1);
    if (moves) { m_slide->go(1, theme::current().motion().slide, theme::current().motion().out); }
    placeTiles();
}

void ServiceList::placeTiles()
{
    const double way = m_slide->value();
    for (qsizetype index = 0; index < m_tiles.size(); ++index)
    {
        AppTile* tile = m_tiles.at(index);
        const int to = int(index) * pitch();
        tile->setGeometry(0, qRound(tile->slidesFrom() + (to - tile->slidesFrom()) * way), width(), pitch());
    }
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
    QPainter painter(this);
    if (m_plateOf && !(m_drop && (m_drop->isMoving() || m_open >= 0)))
    {
        painter.setOpacity(m_plateShown->value());
        theme::current().paintPlate(painter, QRectF(0, m_plate->value() * pitch(), width(), pitch()), { .chosen = true }, &*m_plateOf);
        painter.setOpacity(1.0);
    }
    if (!m_dragged || m_dropIndex < 0) { return; }
    // The marker sits in the gap where the app would land, counted without the dragged tile.
    int gap = m_dropIndex;
    if (gap >= m_tiles.indexOf(m_dragged)) { ++gap; }
    const int y = std::clamp(gap * pitch() - 2, 0, height() - 3);
    theme::fillRounded(painter, QRectF(12, y, width() - 24, 3), 2, theme::colours().ink);
}

void ServiceList::beginDrag(AppTile* tile)
{
    if (m_tiles.size() < 2) { return; }
    m_dragged = tile;
    m_dropIndex = -1;
    tile->setDragged(true);
}

void ServiceList::moveDrag(QPoint position)
{
    if (!m_dragged) { return; }
    const bool beside = position.x() < -DragLeaveSlack || position.x() > width() + DragLeaveSlack;
    int index = 0;
    for (qsizetype place = 0; place < m_tiles.size(); ++place)
    {
        if (m_tiles.at(place) != m_dragged && position.y() > place * pitch() + pitch() / 2) { ++index; }
    }
    const int next = beside || index == m_tiles.indexOf(m_dragged) ? -1 : index;
    if (next != m_dropIndex)
    {
        m_dropIndex = next;
        update();
    }
    emit revealRequested(QRect(0, position.y() - 40, width(), 80));
}

void ServiceList::endDrag()
{
    if (!m_dragged) { return; }
    const QString id = m_dragged->id();
    const int index = m_dropIndex;
    cancelDrag();
    if (index < 0) { return; }
    if (const auto order = format::dropAmongVisible(m_snapshot, id, index)) { m_actions.reorderServices(*order); }
}

void ServiceList::cancelDrag()
{
    if (!m_dragged) { return; }
    m_dragged->setDragged(false);
    m_dragged = nullptr;
    m_dropIndex = -1;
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
    menu->setAccessibleName(format::singleLine(tile->tile().service.name));
    for (const rail::MenuEntry& entry : entries)
    {
        if (entry.text.isEmpty()) { menu->addSeparator(); continue; }
        QAction* action = menu->addAction(entry.text, this, [this, what = entry.action] { emit triggered(what); });
        action->setEnabled(entry.enabled);
        if (entry.checked)
        {
            action->setCheckable(true);
            action->setChecked(*entry.checked);
        }
    }
    menu->popup(globalPosition);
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
    describe();
}

void AppTile::describe()
{
    setTexts(m_tile.description, m_tile.description);
    // Else only the plate says so.
    if (const QString place = m_tile.open ? QStringLiteral("open") : QString(); accessibleDescription() != place) { setAccessibleDescription(place); }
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
    theme.paintTilePicture(painter, rect(), m_tile, tileState(), tileMotion());
    if (m_tile.open && state.focus) { theme.paintPlate(painter, rect(), { .focus = true, .warmth = 0.0 }, &m_tile.service); }
    theme.paintTileMarks(painter, rect(), m_tile, tileState(), tileMotion());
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
