/**
 * @file Motion.cpp
 * @brief See Motion.h.
 */
#include "ui/Motion.h"

#include <QGuiApplication>
#include <QStyleHints>

#if __has_include(<QAccessibilityHints>)
#include <QAccessibilityHints>                              // Without it qtSaysReduced() below would not see that Qt has them.
#endif

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace hub
{

namespace
{

bool desktopSaysReduced = false;
bool systemCounts = true;

/** Newer versions of Qt know it themselves. Asked for by feature, not by version number. */
template <typename Hints>
bool qtSaysReduced(const Hints* hints)
{
    if constexpr (requires { hints->accessibility()->motionPreference(); })
    {
        using Preference = decltype(hints->accessibility()->motionPreference());
        return hints->accessibility()->motionPreference() == Preference::ReducedMotion;
    }
    else { return false; }
}

} // namespace

bool motion::reduced()
{
    if (!systemCounts) { return desktopSaysReduced; }
#ifdef Q_OS_WIN
    BOOL animated = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animated, 0) && !animated) { return true; }
#endif
    return desktopSaysReduced || qtSaysReduced(QGuiApplication::styleHints());
}

void motion::setReduced(bool reduced)
{
    desktopSaysReduced = reduced;
}

void motion::ignoreSystem()
{
    systemCounts = false;
}

Tween::Tween(QWidget* widget, std::function<void(double)> step) : QVariantAnimation(widget), m_widget(widget), m_step(std::move(step))
{
    connect(this, &QAbstractAnimation::finished, this, &Tween::arrive);
}

void Tween::go(double target, int milliseconds, const QEasingCurve& curve, std::function<void()> done)
{
    if (isMoving() && target == m_target)
    {
        if (done) { m_done = std::move(done); }
        return;
    }
    stop();
    m_done = std::move(done);
    m_target = target;
    if (m_value == target || milliseconds <= 0 || motion::reduced() || !m_widget->isVisible())
    {
        m_value = target;
        m_step(m_value);
        arrive();
        return;
    }
    setStartValue(m_value);
    setEndValue(target);
    setDuration(milliseconds);
    setEasingCurve(curve);
    start();
}

void Tween::jump(double value)
{
    stop();
    m_done = nullptr;
    m_target = value;
    if (m_value == value) { return; }
    m_value = value;
    m_step(m_value);
}

void Tween::updateCurrentValue(const QVariant& value)
{
    if (!isMoving()) { return; }            // Setting the end values reports one as well.
    m_value = value.toDouble();
    m_step(m_value);
}

void Tween::arrive()
{
    if (const auto done = std::exchange(m_done, nullptr)) { done(); }
}

Beat::Beat(QWidget* widget, int turnMs, int stepMs, std::function<void()> tick) : QObject(widget), m_tick(std::move(tick)), m_turnMs(turnMs)
{
    m_timer.setInterval(stepMs);
    connect(&m_timer, &QTimer::timeout, this, [this]
    {
        if (m_end.hasExpired()) { m_timer.stop(); }
        m_tick();
    });
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &Beat::review);
}

void Beat::run(int things)
{
    if (things > std::exchange(m_things, things)) { m_end.setRemainingTime(longestMs); }
    review();
}

double Beat::phase() const
{
    return m_timer.isActive() ? static_cast<double>(m_clock.elapsed() % m_turnMs) / m_turnMs : -1.0;
}

void Beat::review()
{
    // Any window of ours: beside the dock's strip it is the bubble that has the keyboard, and over a window its dialog.
    const bool inUse = QGuiApplication::focusWindow();
    if (inUse && !std::exchange(m_inUse, inUse)) { m_end.setRemainingTime(longestMs); }
    m_inUse = inUse;
    const bool moves = m_things > 0 && inUse && !m_end.hasExpired() && !motion::reduced();
    if (moves == m_timer.isActive()) { return; }
    if (moves)
    {
        m_clock.start();
        m_timer.start();
    }
    else { m_timer.stop(); }
    m_tick();
}

} // namespace hub
