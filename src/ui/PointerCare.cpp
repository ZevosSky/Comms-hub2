/**
 * @file PointerCare.cpp
 * @brief See PointerCare.h.
 */
#include "ui/PointerCare.h"

#include <QAbstractButton>
#include <QApplication>
#include <QMouseEvent>
#include <QWindow>

#include <utility>

namespace hub
{

PointerCare::PointerCare(QObject* parent) : QObject(parent)
{
    qApp->installEventFilter(this);
}

bool PointerCare::eventFilter(QObject* watched, QEvent* event)
{
    if (watched->isWindowType())
    {
        if (event->isSinglePointEvent()) { m_place = static_cast<QSinglePointEvent*>(event)->globalPosition().toPoint(); }
        if (event->type() == QEvent::WindowBlocked) { endPress(*watched); }
        return false;
    }
    if ((event->type() == QEvent::Show && !event->spontaneous()) || event->type() == QEvent::Leave)
    {
        if (auto* const widget = qobject_cast<QWidget*>(watched); widget && widget->isWindow())
        {
            forget(*widget);
            if (event->type() == QEvent::Show && widget->underMouse())
            {
                QEvent leave(QEvent::Leave);
                QCoreApplication::sendEvent(widget, &leave);
            }
        }
    }
    switch (event->type())
    {
    case QEvent::Enter:
    case QEvent::Leave:
        // Qt has it painted anew with an event of its own for this, which does not come while a menu is open.
        if (auto* const widget = qobject_cast<QWidget*>(watched); widget && widget->testAttribute(Qt::WA_Hover)) { widget->update(); }
        break;
    case QEvent::Hide:
    case QEvent::Show:                                      // What was pressed quickly after it had gone.
    case QEvent::WindowBlocked:
        if (auto* const button = qobject_cast<QAbstractButton*>(watched)) { button->setDown(false); }
        break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
        if (const auto* const widget = qobject_cast<QWidget*>(watched)) { m_pressed = widget->window(); }
        break;
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::ZOrderChange:
    case QEvent::MouseButtonRelease:                        // While a button is held nothing else is entered.
        if (event->type() == QEvent::MouseButtonRelease && !static_cast<QMouseEvent*>(event)->buttons()) { m_pressed = nullptr; }
        if (auto* const widget = qobject_cast<QWidget*>(watched)) { lookLater(widget->window()); }
        break;
    default: break;
    }
    return false;
}

/**
 * QWidgetWindow drops what was pressed when any window is stopped, and nothing that is held hears of the pointer any more until the
 * next press. The dock's strip is a window of its own beside the page: an app or the strip itself that was just being pulled would
 * stay like that, and the next click would drop it there.
 */
void PointerCare::endPress(const QObject& stopped)
{
    const QPointer<QWidget> window = std::exchange(m_pressed, nullptr);
    if (!window || window->windowHandle() == &stopped) { return; } // That one hears it from Qt.
    // As if the question had stopped it as well, for a moment: whoever waits for a release knows what to do then.
    for (const QEvent::Type type : { QEvent::WindowBlocked, QEvent::WindowUnblocked })
    {
        QEvent event(type);
        if (window) { QCoreApplication::sendEvent(window, &event); }
    }
}

/**
 * What is in a window that the pointer has left still looks as if it were there in two cases. Not every system says so when the
 * window went away. And what hides because the pointer leaves it makes Qt look for what is behind it, which gets the pointer then.
 */
void PointerCare::forget(QWidget& window)
{
    QList<QPointer<QWidget>> all;
    for (QWidget* const one : window.findChildren<QWidget*>()) { if (one->window() == &window && one->underMouse()) { all.append(one); } }
    for (const QPointer<QWidget>& one : std::as_const(all))
    {
        if (!one) { continue; }
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(one, &leave);
    }
}

void PointerCare::lookLater(QWidget* window)
{
    if (!window->underMouse() || window == m_window) { return; }
    // Once all have moved that move together.
    if (!m_window) { QMetaObject::invokeMethod(this, &PointerCare::look, Qt::QueuedConnection); }
    m_window = window;
}

void PointerCare::look()
{
    const QPointer<QWidget> window = std::exchange(m_window, nullptr);
    if (!window || !window->isVisible() || !window->underMouse() || !window->windowHandle()) { return; }
    if (QApplication::mouseButtons() != Qt::NoButton || QApplication::activePopupWidget()) { return; }
    if (const QWidget* const question = QApplication::activeModalWidget(); question && question != window) { return; }
    const QPoint place = window->mapFromGlobal(m_place);
    if (!window->rect().contains(place)) { return; }        // It is just leaving.
    const auto wrong = [&window, place]
    {
        const QWidget* const there = window->childAt(place);
        QList<QPointer<QWidget>> found;
        for (QWidget* const one : window->findChildren<QWidget*>())
        {
            if (one->window() == window && one->underMouse() != (there && (one == there || one->isAncestorOf(there)))) { found.append(one); }
        }
        return found;
    };
    if (wrong().isEmpty()) { return; }
    // As if it had moved by nothing. Qt then tells what it had last told that the pointer is there, and what is there now.
    QMouseEvent move(QEvent::MouseMove, place, place, m_place, Qt::NoButton, Qt::NoButton, QApplication::keyboardModifiers());
    QCoreApplication::sendEvent(window->windowHandle(), &move);
    if (!window) { return; }
    // A press takes the place of that without a word to it, so it is not among them, and what was pressed counts as told.
    for (const QPointer<QWidget>& one : wrong())
    {
        if (!one) { continue; }
        QEvent leave(QEvent::Leave);
        QEnterEvent enter(one->mapFrom(window, place), place, m_place);
        QCoreApplication::sendEvent(one, one->underMouse() ? &leave : &enter);
    }
}

} // namespace hub
