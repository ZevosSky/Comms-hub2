/**
 * @file Motion.cpp
 * @brief See Motion.h.
 */
#include "ui/Motion.h"

#include <QGuiApplication>
#include <QStyleHints>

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

} // namespace hub
