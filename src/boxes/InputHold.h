/**
 * @file InputHold.h
 * @brief Drops clicks and keys that were meant for a page and hit a box instead.
 */
#pragma once

#include <QElapsedTimer>
#include <QEvent>
#include <QWidget>

namespace hub
{

/**
 * A page decides when a box comes up, so it could put it under the second click of a double-click, or in the way of
 * somebody typing. Input counts only after the box has been in front for half a second without any, and the moment in
 * which it fades in does not count as such: who is in the middle of a row of clicks has not read it. Belongs to the box.
 */
class InputHold final : public QObject
{
public:
    explicit InputHold(QWidget& box) : QObject(&box)
    {
        m_since.start();
        box.installEventFilter(this);
        watchAll();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        switch (event->type())
        {
        case QEvent::Show:
            if (watched == parent()) { watchAll(); }        // By now it holds all that belongs to it.
            [[fallthrough]];
        case QEvent::WindowActivate:
            if (watched == parent()) { m_since.restart(); }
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
            if (m_since.elapsed() >= HoldMs) { return false; }
            m_since.restart();
            return true;
        default:
            return false;
        }
    }

private:
    void watchAll()
    {
        for (QWidget* child : static_cast<QWidget*>(parent())->findChildren<QWidget*>()) { child->installEventFilter(this); } // Never twice.
    }

    static constexpr int HoldMs = 500 + 180;                // The second is about what a theme takes to fade a box in.
    QElapsedTimer m_since;
};

} // namespace hub
