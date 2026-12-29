/**
 * @file InputTime.cpp
 * @brief See InputTime.h.
 */
#include "boxes/InputTime.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QInputEvent>
#include <QPointer>

#include <algorithm>

namespace hub
{

namespace
{
constexpr qint64 TurnMs = 10000;                            // Clocks drift, and one may stand still while the computer sleeps.
constexpr qint64 MostLateMs = 60000;                        // More is not a queue but another clock.

QPointer<InputTime> theTime;
}

void InputTime::watch()
{
    if (theTime || !QCoreApplication::instance()) { return; }
    theTime = new InputTime(QCoreApplication::instance());
    QCoreApplication::instance()->installEventFilter(theTime);
}

qint64 InputTime::now()
{
    return QDeadlineTimer::current().deadline();
}

qint64 InputTime::madeAt(const QEvent& event)
{
    if (!theTime || theTime->m_stamp == 0) { return now(); }
    // A shortcut has no time. It comes from the key that the window was asked about just before.
    const bool isTheLast = event.isInputEvent() ? static_cast<const QInputEvent&>(event).timestamp() == theTime->m_stamp : event.type() == QEvent::Shortcut && theTime->m_wasKey;
    return isTheLast ? theTime->m_madeAt : now();
}

bool InputTime::eventFilter(QObject* watched, QEvent* event)
{
    if (!watched->isWindowType() || !event->isInputEvent() || !event->spontaneous()) { return false; }
    const quint64 stamp = static_cast<QInputEvent*>(event)->timestamp();
    if (stamp == 0) { return false; }
    const qint64 ours = now();
    m_wasKey = event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease || event->type() == QEvent::ShortcutOverride;
    m_stamp = stamp;
    m_madeAt = ours - (m_wasKey ? m_keys : m_pointer).lateness(ours - qint64(stamp), ours);
    return false;
}

qint64 InputTime::Distance::lateness(qint64 distance, qint64 now)
{
    if (now - begun >= TurnMs)
    {
        before = lately;
        lately = distance;
        begun = now;
    }
    lately = std::min(lately, distance);
    const qint64 late = distance - std::min(before, lately);
    if (late <= MostLateMs) { return late; }
    before = lately = distance;
    begun = now;
    return 0;
}

} // namespace hub
