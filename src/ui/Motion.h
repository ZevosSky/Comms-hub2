/**
 * @file Motion.h
 * @brief One small helper for everything that moves, and whether anything should.
 *
 * A Tween runs a timer only between start() and its end. With reduced motion, or while its widget can't be seen, it takes
 * the last step at once, so no caller needs a second way.
 */
#pragma once

#include <QEasingCurve>
#include <QPointer>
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

} // namespace hub
