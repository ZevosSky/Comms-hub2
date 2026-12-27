/**
 * @file Input.cpp
 * @brief See Input.h.
 */
#include "ui/controls/Input.h"

#include "ui/Theme.h"

#include <QPainter>

namespace hub
{

Input::Input(QWidget* parent) : QLineEdit(parent)
{
    const Theme& theme = theme::current();
    setFrame(false);
    setFont(theme.font(Text::Body));
    // Only this widget's own sheet beats the application's. The ground is painted here.
    setStyleSheet(QStringLiteral("hub--Input { background: transparent; border: 0; padding: 0 10px; }"));
}

void Input::setProblem(bool problem)
{
    if (m_problem == problem) { return; }
    m_problem = problem;
    update();
}

QSize Input::sizeHint() const
{
    return { 280, theme::current().measure(theme::measures().field) };
}

QSize Input::minimumSizeHint() const
{
    return { 80, sizeHint().height() };
}

void Input::paintEvent(QPaintEvent* event)
{
    const Theme& theme = theme::current();
    const double radius = theme.measures().commandRadius;
    {
        QPainter painter(this);
        theme::fillRounded(painter, rect(), radius, theme.colours().field);
        if (m_problem || hasFocus())
        {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(m_problem ? theme.colours().bad : theme.colours().ink, 2.0));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), radius - 1, radius - 1);
        }
    }
    QLineEdit::paintEvent(event);
}

} // namespace hub
