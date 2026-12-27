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
    return { theme::current().measure(280) + 2 * Ring, theme::current().measure(theme::measures().field) + 2 * Ring };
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
        const QRectF field = QRectF(rect()).adjusted(Ring, Ring, -Ring, -Ring);
        theme::fillRounded(painter, field, radius, theme.colours().field);
        if (m_problem || hasFocus())
        {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(m_problem ? theme.colours().bad : theme.colours().ink, Ring));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(field.adjusted(-Ring / 2.0, -Ring / 2.0, Ring / 2.0, Ring / 2.0), radius + Ring / 2.0, radius + Ring / 2.0);
        }
    }
    QLineEdit::paintEvent(event);
}

} // namespace hub
