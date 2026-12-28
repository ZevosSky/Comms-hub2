/**
 * @file ClickRow.cpp
 * @brief See ClickRow.h.
 */
#include "ui/ClickRow.h"

#include <QAbstractButton>
#include <QApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QStyleHints>

#include <cstdlib>
#include <utility>

namespace hub
{

namespace
{

ClickRow* theRow = nullptr;

/** What acts on a click there. Null: a page, a text, the ground. A row of clicks that begins there belongs to nobody. */
QWidget* controlAt(QWidget& receiver)
{
    for (QWidget* one = &receiver; one; one = one->isWindow() ? nullptr : one->parentWidget())
    {
        if (qobject_cast<QAbstractButton*>(one) || qobject_cast<QMenu*>(one)) { return one; }
    }
    return nullptr;
}

/** One that says something else from time to time, like the tile of an app, has an object name that stays. */
QString nameOf(const QWidget& control)
{
    if (!control.objectName().isEmpty()) { return QLatin1StringView(control.metaObject()->className()) + u'#' + control.objectName(); }
    const auto* const button = qobject_cast<const QAbstractButton*>(&control);
    return QLatin1StringView(control.metaObject()->className()) + u'/' + control.accessibleName() + u'/' + (button ? button->text() : QString());
}

} // namespace

ClickRow::ClickRow(QObject* parent) : QObject(parent)
{
    theRow = this;
    qApp->installEventFilter(this);
}

ClickRow::~ClickRow()
{
    theRow = nullptr;
}

int ClickRow::current()
{
    const bool isGoingOn = theRow && theRow->m_since.isValid() && theRow->m_since.elapsed() < QGuiApplication::styleHints()->mouseDoubleClickInterval();
    return isGoingOn ? theRow->m_count : 1;
}

void ClickRow::renewed(const QWidget& control)
{
    if (!theRow || !theRow->isOwn(&control)) { return; }
    theRow->m_owner = nullptr;
    theRow->m_ownerName.clear();
}

bool ClickRow::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type())
    {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
        if (auto* const receiver = qobject_cast<QWidget*>(watched)) { return pressed(*receiver, static_cast<QMouseEvent&>(*event)); }
        break;
    case QEvent::MouseMove:
        // The release may have been lost, with a window that went away.
        if (!static_cast<QMouseEvent*>(event)->buttons().testFlag(Qt::LeftButton)) { m_isDropping = false; }
        return m_isDropping && watched->isWidgetType();
    case QEvent::MouseButtonRelease:
        if (!watched->isWidgetType() || static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) { break; }
        if (m_since.isValid()) { m_since.start(); }
        m_isDown = false;
        return std::exchange(m_isDropping, false);
    case QEvent::KeyPress:
        m_count = 1;                                        // What it presses is not part of any row.
        break;
    default: break;
    }
    return false;
}

bool ClickRow::pressed(QWidget& receiver, const QMouseEvent& event)
{
    if (event.button() != Qt::LeftButton)
    {
        m_since.invalidate();
        m_isDropping = false;
        return false;
    }
    if (m_since.isValid() && m_isDown && event.timestamp() == m_time)
    {
        // The same press once more, and not the next one of a worn button that bounces: some clocks take steps of 16 ms. Either the first receiver had no use for it and its parent gets it, or it has closed a menu
        // by hitting something else, and that gets it now.
        if (!m_receiver || (&receiver != m_receiver && !receiver.isAncestorOf(m_receiver))) { begin(receiver, event); }
        return false;
    }
    m_isDown = true;
    const QStyleHints& hints = *QGuiApplication::styleHints();
    const QPoint place = event.globalPosition().toPoint();
    const QPoint way = place - m_place;
    const int near = hints.mouseDoubleClickDistance();
    const bool follows = m_since.isValid() && event.timestamp() - m_time < quint64(hints.mouseDoubleClickInterval()) && std::abs(way.x()) <= near && std::abs(way.y()) <= near;
    if (!follows)
    {
        m_count = 1;
        begin(receiver, event);
        return false;
    }
    ++m_count;
    m_receiver = &receiver;
    m_place = place;
    m_time = event.timestamp();
    m_since.start();
    QWidget* const control = controlAt(receiver);
    m_isDropping = m_hasOwner && !isOwn(control);
    if (m_hasOwner && !m_isDropping) { m_owner = control; } // Perhaps made anew.
    return m_isDropping;
}

void ClickRow::begin(QWidget& receiver, const QMouseEvent& event)
{
    QWidget* const control = controlAt(receiver);
    m_owner = control;
    m_hasOwner = control;
    m_ownerName = control ? nameOf(*control) : QString();
    m_receiver = &receiver;
    m_place = event.globalPosition().toPoint();
    m_time = event.timestamp();
    m_since.start();
    m_isDropping = false;
}

bool ClickRow::isOwn(const QWidget* control) const
{
    return control && (control == m_owner || (!m_owner && !m_ownerName.isEmpty() && nameOf(*control) == m_ownerName));
}

} // namespace hub
