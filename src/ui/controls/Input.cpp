/**
 * @file Input.cpp
 * @brief See Input.h.
 */
#include "ui/controls/Input.h"

#include "ui/Theme.h"

#include <QPainter>

namespace hub
{

Input::Input(QWidget* parent, int height, bool ringInside)
    : QLineEdit(parent), m_height(height > 0 ? height : theme::measures().field), m_ringInside(ringInside)
{
    const Theme& theme = theme::current();
    setFrame(false);
    setFont(theme.font(Text::Body));
    // Only this widget's own sheet beats the application's. The ground is painted here.
    setStyleSheet(QStringLiteral("hub--Input { background: transparent; border: 0; padding: 0 %1px; }").arg(theme.measures().fieldPadding));
}

void Input::setProblem(bool problem)
{
    if (m_problem == problem) { return; }
    m_problem = problem;
    update();
}

QSize Input::sizeHint() const
{
    return { theme::current().measure(280) + 2 * room(), theme::current().measure(m_height) + 2 * room() };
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
        const QRectF field = QRectF(rect()).adjusted(room(), room(), -room(), -room());
        theme::fillRounded(painter, field, radius, theme.colours().field);
        if (m_problem || hasFocus())
        {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(m_problem ? theme.colours().bad : theme.colours().ink, Ring));
            painter.setBrush(Qt::NoBrush);
            const double out = m_ringInside ? -Ring / 2.0 : Ring / 2.0;
            painter.drawRoundedRect(field.adjusted(-out, -out, out, out), radius + out, radius + out);
        }
    }
    QLineEdit::paintEvent(event);
}

} // namespace hub
