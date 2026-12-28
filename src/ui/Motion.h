/**
 * @file Motion.h
 * @brief Two small helpers for everything that moves, and whether anything should.
 *
 * A Tween runs a timer only between start() and its end. With reduced motion, or while its widget can't be seen, it takes
 * the last step at once, so no caller needs a second way. A Beat is for what goes on until something is done.
 */
#pragma once

#include <QDeadlineTimer>
#include <QEasingCurve>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>

#include <functional>

namespace hub
{

namespace motion
{

bool reduced();
/** What the desktop says, where Qt does not know. Set by the application layer. */
void setReduced(bool reduced);
/** What the system says no longer counts, only setReduced() does. For tests: the computer they run on may be set either way. */
void ignoreSystem();

} // namespace motion

/** Moves one number and says each step. Belongs to the widget it animates and is made with it. */
class Tween : public QVariantAnimation
{
    Q_OBJECT

public:
    Tween(QWidget* widget, std::function<void(double)> step);

    /** From the present value to `target`. `done` runs once when it arrives, not when another start() replaces it. */
    void go(double target, int milliseconds, const QEasingCurve& curve, std::function<void()> done = {});
    void jump(double value);                ///< Stops and takes this value.
    double value() const { return m_value; }
    double target() const { return m_target; }
    bool isMoving() const { return state() == Running; }

protected:
    void updateCurrentValue(const QVariant& value) override;

private:
    void arrive();

    QWidget* m_widget;                      ///< The parent.
    std::function<void(double)> m_step;
    std::function<void()> m_done;
    double m_value = 0.0;
    double m_target = 0.0;
};

/**
 * A sign that something is under way, for as long as it takes. Every step of it draws a window, so it moves in few steps and
 * only while Comms Hub is in use, and stands still after a while: whoever has looked at it for that long knows. Belongs to
 * the widget it animates.
 */
class Beat : public QObject
{
    Q_OBJECT

public:
    /** `tick` draws the widget anew. It comes with each step, and once more when all stands still. */
    Beat(QWidget* widget, int turnMs, int stepMs, std::function<void()> tick);

    /** So many things are under way that can be seen. One more than before starts the time anew. */
    void run(int things);
    double phase() const;                   ///< 0 .. 1, again and again. -1: it stands still.

    static inline int longestMs = 20000;    ///< Tests cannot wait that long.

private:
    void review();

    std::function<void()> m_tick;
    QTimer m_timer { this };
    QElapsedTimer m_clock;
    QDeadlineTimer m_end;
    int m_turnMs;
    int m_things = 0;
    bool m_inUse = false;
};

} // namespace hub
