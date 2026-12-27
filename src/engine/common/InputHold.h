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
 * somebody typing. Input counts only after the box has been in front for half a second without any: who is in the middle
 * of a row of clicks has not read it. Belongs to the box.
 */
class InputHold final : public QObject
{
public:
    explicit InputHold(QWidget& box) : QObject(&box)
    {
        m_since.start();
        box.installEventFilter(this);
        for (QWidget* child : box.findChildren<QWidget*>()) { child->installEventFilter(this); }
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        switch (event->type())
        {
        case QEvent::Show:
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
    static constexpr int HoldMs = 500;
    QElapsedTimer m_since;
};

} // namespace hub
