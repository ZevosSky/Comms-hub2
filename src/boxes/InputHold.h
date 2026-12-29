/**
 * @file InputHold.h
 * @brief Drops clicks and keys that were meant for a page and hit a box instead.
 */
#pragma once

#include "boxes/InputTime.h"

#include <QEvent>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <utility>

namespace hub
{

/**
 * A page decides when a box comes up, so it could put it under the second click of a double-click, or in the way of
 * somebody typing. Input counts only after the box has been in front for half a second without any, and the moment in
 * which it fades in does not count as such: who is in the middle of a row of clicks has not read it. What counts is when
 * a press was made. One that had to wait because the program was busy is not older for that. Belongs to the box.
 */
class InputHold final : public QObject
{
public:
    explicit InputHold(QWidget& box) : QObject(&box)
    {
        InputTime::watch();
        box.installEventFilter(this);
        watchAll();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        switch (event->type())
        {
        case QEvent::Show:
            if (watched == parent())
            {
                watchAll();                                 // By now it holds all that belongs to it.
                m_isSeen = false;
            }
            [[fallthrough]];
        case QEvent::WindowActivate:
            if (watched == parent()) { m_since = InputTime::now(); }
            return false;
        case QEvent::Paint:
            if (watched == parent() && !std::exchange(m_isSeen, true)) { m_since = InputTime::now(); }
            return false;
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
        case QEvent::Shortcut:
        {
            const qint64 made = InputTime::madeAt(*event);
            if (made - m_since >= HoldMs) { return false; }
            m_since = std::max(m_since, made);
            return watched->isWidgetType();                 // The window only tells of it.
        }
        default:
            return false;
        }
    }

private:
    void watchAll()
    {
        QWidget& box = *static_cast<QWidget*>(parent());
        for (QWidget* child : box.findChildren<QWidget*>()) { child->installEventFilter(this); } // Never twice.
        // ClickRow keeps the rest of a row of clicks from the widgets, and so from here. The window has seen each of them.
        if (QWindow* window = box.windowHandle()) { window->installEventFilter(this); }
    }

    static constexpr int HoldMs = 500 + 180;                // The second is about what a theme takes to fade a box in.
    qint64 m_since = InputTime::now();                      ///< It has been in front, or the last input was made.
    bool m_isSeen = false;                                  ///< It has been painted since it was shown.
};

} // namespace hub
