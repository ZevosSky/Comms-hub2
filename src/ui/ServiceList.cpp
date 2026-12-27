/**
 * @file ServiceList.cpp
 * @brief App buttons with reordering by drag, Alt+Up/Down or menu.
 *
 * Reordering tracks the mouse itself instead of using QDrag: no nested event loop, so the window can be destroyed at any
 * moment, and nothing about the apps is offered to pages or other programs as drag data.
 */
#include "ui/ServiceList.h"

#include "core/Badges.h"
#include "ui/Controls.h"
#include "ui/Format.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace hub
{

namespace
{

constexpr int Spacing = 8;
constexpr int MarkerRoom = 6;    // Space above the first and below the last button for the drop marker.
constexpr int DragLeaveSlack = 60; // Letting go this far beside the list cancels the drag.

} // namespace

ServiceList::ServiceList(Look look, HubActions& actions, QWidget* parent) : QWidget(parent), m_look(look), m_actions(actions)
{
    setAccessibleName(QStringLiteral("Apps"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

QSize ServiceList::sizeHint() const
{
    const int side = m_look == Look::Rail ? 56 : 48;
    const int count = static_cast<int>(m_buttons.size());
    return { side, count == 0 ? 0 : count * side + (count - 1) * Spacing + 2 * MarkerRoom };
}

void ServiceList::render(const HubSnapshot& snapshot)
{
    m_snapshot = snapshot;
    bool changed = false;
    qsizetype position = 0;
    for (const ServiceRow& row : std::as_const(m_snapshot.services))
    {
        if (!row.service.enabled) { continue; }
        const auto begin = m_buttons.begin() + position;
        const auto found = std::find_if(begin, m_buttons.end(),
                                        [&row](const RailButton* button) { return button->id() == row.service.id; });
        if (found == m_buttons.end())
        {
            auto* button = new RailButton(*this, row, sizeHint().width());
            connect(button, &QPushButton::clicked, this, [this, button] { emit activated(button->id()); });
            m_buttons.insert(position, button);
            button->show();
            changed = true;
        }
        else if (found != begin)
        {
            std::rotate(begin, found, found + 1);
            changed = true;
        }
        m_buttons.at(position)->render(row, row.service.id == m_snapshot.activeId);
        ++position;
    }
    if (position < m_buttons.size())
    {
        for (qsizetype index = position; index < m_buttons.size(); ++index)
        {
            RailButton* button = m_buttons.at(index);
            if (button == m_dragged) { cancelDrag(); }
            button->hide();
            button->deleteLater(); // It may be handling the very click that removed it.
        }
        m_buttons.resize(position);
        changed = true;
    }
    if (changed)
    {
        updateGeometry();
        placeButtons();
        update();
    }
    setTabStop();
}

void ServiceList::placeButtons()
{
    int y = MarkerRoom;
    for (RailButton* button : std::as_const(m_buttons))
    {
        const QSize size = button->sizeHint();
        button->setGeometry((width() - size.width()) / 2, y, size.width(), size.height());
        y += size.height() + Spacing;
    }
}

void ServiceList::setTabStop()
{
    // One Tab stop for the whole list; the arrow keys move inside it.
    RailButton* stop = m_buttons.isEmpty() ? nullptr : m_buttons.front();
    for (RailButton* button : std::as_const(m_buttons))
    {
        if (button->hasFocus()) { stop = button; break; }
        if (button->id() == m_snapshot.activeId) { stop = button; }
    }
    for (RailButton* button : std::as_const(m_buttons))
    {
        const Qt::FocusPolicy policy = button == stop ? Qt::TabFocus : Qt::NoFocus;
        if (button->focusPolicy() != policy) { button->setFocusPolicy(policy); }
    }
}

void ServiceList::resizeEvent(QResizeEvent*)
{
    placeButtons();
}

void ServiceList::hideEvent(QHideEvent*)
{
    cancelDrag();
}

void ServiceList::paintEvent(QPaintEvent*)
{
    if (!m_dragged || m_dropIndex < 0) { return; }
    // The marker sits in the gap where the app would land, counted without the dragged button.
    int gap = m_dropIndex;
    if (gap >= m_buttons.indexOf(m_dragged)) { ++gap; }
    const int step = sizeHint().width() + Spacing;
    const double y = MarkerRoom + gap * step - Spacing / 2.0 - 1.5;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(theme::Accent);
    painter.drawRoundedRect(QRectF((width() - 48) / 2.0, std::max(0.0, y), 48.0, 3.0), 1.5, 1.5);
}

void ServiceList::beginDrag(RailButton* button)
{
    if (m_buttons.size() < 2) { return; }
    m_dragged = button;
    m_dropIndex = -1;
    button->setDragged(true);
}

void ServiceList::moveDrag(QPoint position)
{
    if (!m_dragged) { return; }
    const bool beside = position.x() < -DragLeaveSlack || position.x() > width() + DragLeaveSlack;
    int index = 0;
    for (const RailButton* button : std::as_const(m_buttons))
    {
        if (button != m_dragged && position.y() > button->geometry().center().y()) { ++index; }
    }
    const int next = beside || index == m_buttons.indexOf(m_dragged) ? -1 : index;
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
    if (const auto order = format::dropAmongVisible(m_snapshot.services, id, index)) { m_actions.reorderServices(*order); }
}

void ServiceList::cancelDrag()
{
    if (!m_dragged) { return; }
    m_dragged->setDragged(false);
    m_dragged = nullptr;
    m_dropIndex = -1;
    update();
}

bool ServiceList::handleKey(RailButton* button, QKeyEvent* event)
{
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const bool up = event->key() == Qt::Key_Up;
    const bool down = event->key() == Qt::Key_Down;
    if (modifiers == Qt::AltModifier && (up || down))
    {
        // The button object moves with its app, so it keeps the focus after the new order is drawn.
        if (const auto order = format::moveAmongVisible(m_snapshot.services, button->id(), up ? -1 : 1))
        {
            m_actions.reorderServices(*order);
        }
        return true;
    }
    if (modifiers != Qt::NoModifier) { return false; }
    const qsizetype last = m_buttons.size() - 1;
    qsizetype target = m_buttons.indexOf(button);
    if (up) { --target; }
    else if (down) { ++target; }
    else if (event->key() == Qt::Key_Home) { target = 0; }
    else if (event->key() == Qt::Key_End) { target = last; }
    else { return false; }
    RailButton* next = m_buttons.at(std::clamp<qsizetype>(target, 0, last));
    next->setFocus(Qt::TabFocusReason);
    setTabStop();
    emit revealRequested(next->geometry().adjusted(0, -MarkerRoom, 0, MarkerRoom));
    return true;
}

void ServiceList::showMenu(RailButton* button, const QPoint& globalPosition)
{
    const ServiceRow* row = m_snapshot.find(button->id());
    if (!row) { return; }
    const Service service = row->service;
    const QString id = service.id;
    const bool active = id == m_snapshot.activeId;
    const bool loaded = row->state.hasView;

    // popup() returns at once. The menu is a child, and every handler has the list as context: if the window goes while
    // the menu is open, both go with it.
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setAccessibleName(format::singleLine(service.name));

    QAction* reload = menu->addAction(QStringLiteral("Reload"), this, [this, id] { m_actions.reloadService(id); });
    reload->setEnabled(loaded || active);
    QAction* sleep = menu->addAction(QStringLiteral("Sleep now"), this, [this, id] { m_actions.sleepService(id); });
    sleep->setEnabled(loaded && !active);
    menu->addSeparator();
    QAction* keepAlive = menu->addAction(QStringLiteral("Keep alive"));
    keepAlive->setCheckable(true);
    keepAlive->setChecked(service.keepAlive);
    connect(keepAlive, &QAction::triggered, this, [this, id](bool checked) { m_actions.setKeepAlive(id, checked); });
    QAction* alerts = menu->addAction(QStringLiteral("Desktop alerts"));
    alerts->setCheckable(true);
    alerts->setChecked(service.notifications.desktopEnabled);
    connect(alerts, &QAction::triggered, this, [this, service](bool checked)
    {
        NotificationSettings settings = service.notifications;
        settings.desktopEnabled = checked;
        m_actions.setServiceNotifications(service.id, settings);
    });
    menu->addSeparator();
    menu->addAction(QStringLiteral("Edit…"), this, [this, id] { emit editRequested(id); });
    menu->addAction(QStringLiteral("Open in browser"), this, [this, id] { m_actions.openInBrowser(id); });
    if (row->hasRememberedPermissions)
    {
        menu->addAction(QStringLiteral("Reset site permissions"), this, [this, id] { m_actions.resetPermissions(id); });
    }
    menu->addSeparator();
    if (service.builtIn)
    {
        menu->addAction(QStringLiteral("Hide on this device"), this, [this, service] { hideService(m_actions, service); });
    }
    else
    {
        menu->addAction(QStringLiteral("Remove…"), this, [this, service] { askToRemove(window(), m_actions, service); });
    }
    menu->popup(globalPosition);
}

RailButton::RailButton(ServiceList& list, const ServiceRow& row, int side) : QPushButton(&list), m_list(list), m_row(row), m_side(side)
{
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setAutoDefault(true); // Enter presses it, not only Space.
    setAttribute(Qt::WA_Hover);
}

void RailButton::render(const ServiceRow& row, bool active)
{
    const bool same = m_active == active && m_row.badge == row.badge && m_row.badgeIsAlerts == row.badgeIsAlerts
        && format::condition(m_row) == format::condition(row) && m_row.service.icon == row.service.icon
        && m_row.service.name == row.service.name;
    m_row = row;
    m_active = active;
    const QString description = format::describe(row, active);
    if (accessibleName() != description)
    {
        setAccessibleName(description);
        setToolTip(format::toolTip(description));
    }
    if (!same) { update(); }
}

void RailButton::setDragged(bool dragged)
{
    m_dragged = dragged;
    setDown(false);
    setCursor(dragged ? Qt::ClosedHandCursor : Qt::PointingHandCursor);
    update();
}

void RailButton::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    if (m_dragged) { painter.setOpacity(0.4); }
    const bool dock = m_side < 56;
    const QRectF area(rect());
    const double radius = dock ? 16.0 : 20.0;
    const bool hovered = underMouse();
    if (m_active)
    {
        QLinearGradient blue(area.topLeft(), area.bottomLeft());
        blue.setColorAt(0.0, QColor(0x10, 0x41, 0x62));
        blue.setColorAt(1.0, QColor(0x12, 0x2c, 0x5c));
        theme::paintPanel(painter, area, radius, blue, theme::withAlpha(theme::Accent, 130));
    }
    else
    {
        theme::paintPanel(painter, area, radius, hovered ? theme::RaisedHover : theme::Raised,
                          hovered ? theme::withAlpha(theme::Line, 62) : QColor());
    }

    const format::Condition condition = format::condition(m_row);
    const int iconSide = dock ? 36 : 40;
    const QPixmap icon = servicePixmap(m_row.service, iconsFolder(), iconSide, devicePixelRatioF(),
                                       condition == format::Condition::Asleep);
    painter.drawPixmap(QPointF((width() - iconSide) / 2.0, (height() - iconSide) / 2.0), icon);

    const bool offline = condition == format::Condition::Offline;
    if (condition == format::Condition::Loading || condition == format::Condition::Failed || offline)
    {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(theme::RailBase, 2.0));
        painter.setBrush(condition == format::Condition::Loading ? QColor(0x38, 0xbd, 0xf8) : offline ? theme::Warn : theme::Danger);
        painter.drawEllipse(QRectF(width() - 16.0, height() - 16.0, 13.0, 13.0));
    }
    if (m_row.badge > 0)
    {
        const QString text = badges::format(m_row.badge);
        const QSizeF size = badgeSize(text) + QSizeF(2.0, 2.0);
        paintBadge(painter, QRectF(QPointF(width() - size.width(), 0.0), size), text, m_row.badgeIsAlerts, theme::RailBase);
    }
    if (hasFocus()) { theme::paintFocusRing(painter, area, radius); }
}

void RailButton::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) { m_pressedAt = event->position().toPoint(); }
    QPushButton::mousePressEvent(event);
}

void RailButton::mouseMoveEvent(QMouseEvent* event)
{
    if (event->buttons() == Qt::LeftButton)
    {
        const QPoint position = event->position().toPoint();
        if (!m_dragged && (position - m_pressedAt).manhattanLength() >= QApplication::startDragDistance())
        {
            m_list.beginDrag(this);
        }
        if (m_dragged)
        {
            m_list.moveDrag(mapToParent(position));
            return;
        }
    }
    QPushButton::mouseMoveEvent(event);
}

void RailButton::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_dragged)
    {
        m_list.endDrag(); // Not a click: the base class must not see it.
        return;
    }
    QPushButton::mouseReleaseEvent(event);
}

void RailButton::keyPressEvent(QKeyEvent* event)
{
    if (!m_list.handleKey(this, event)) { QPushButton::keyPressEvent(event); }
}

void RailButton::contextMenuEvent(QContextMenuEvent* event)
{
    const bool keyboard = event->reason() == QContextMenuEvent::Keyboard;
    m_list.showMenu(this, keyboard ? mapToGlobal(QPoint(width(), height() / 2)) : event->globalPos());
}

void hideService(HubActions& actions, const Service& service)
{
    if (service.keepAlive) { actions.setKeepAlive(service.id, false); }
    actions.setServiceEnabled(service.id, false);
}

void askToRemove(QWidget* parent, HubActions& actions, const Service& service)
{
    auto* box = new QMessageBox(parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setOption(QMessageBox::Option::DontUseNativeDialog); // A native box may read the app's name as markup.
    box->setIcon(QMessageBox::Warning);
    box->setWindowTitle(QStringLiteral("Remove app"));
    box->setTextFormat(Qt::PlainText);
    box->setText(QStringLiteral("Remove ") + format::singleLine(service.name, 80) + u'?');
    // Only fixed wording here: Qt gives this label no way to turn rich text off.
    box->setInformativeText(QStringLiteral(
        "It is removed from Comms Hub on this device. Its sign-in data stays unless you delete it below."));
    auto* wipe = new CheckBox(QStringLiteral("Also delete its sign-in data and cache"), box);
    box->setCheckBox(wipe);
    QPushButton* remove = box->addButton(QStringLiteral("Remove"), QMessageBox::AcceptRole);
    setStyleProperty(remove, "variant", QStringLiteral("danger"));
    QPushButton* cancel = box->addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    setStyleProperty(cancel, "variant", QStringLiteral("ghost"));
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    QObject::connect(remove, &QPushButton::clicked, box, [&actions, wipe, id = service.id]
    {
        actions.removeService(id, wipe->isChecked());
    });
    box->open();
}

} // namespace hub
