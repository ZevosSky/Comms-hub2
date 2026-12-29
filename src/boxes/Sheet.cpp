/**
 * @file Sheet.cpp
 * @brief See Sheet.h.
 */
#include "boxes/Sheet.h"

#include "boxes/Corners.h"
#include "boxes/InputHold.h"
#include "boxes/QuietArrival.h"
#include "core/Geometry.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QWindow>

namespace hub
{

Sheet::Sheet(QWidget* parent) : QDialog(parent)
{
    const bool framed = parent && !(parent->window()->windowFlags() & Qt::FramelessWindowHint);
    setWindowFlag(Qt::FramelessWindowHint, !framed);
    setAttribute(Qt::WA_TranslucentBackground, !framed);    // For the corners.
}

void Sheet::setCornerRadius(int pixels)
{
    if (m_cornerRadius == pixels) { return; }
    m_cornerRadius = pixels;
    cutCorners();
    update();
}

void Sheet::setAskedByPage()
{
    if (m_askedByPage) { return; }
    m_askedByPage = true;
    new InputHold(*this);                                   // Its child.
}

void Sheet::cutCorners()
{
    if (!isFramed()) { hub::cutCorners(*this, m_cornerRadius); }
}

/** Its windows are tools, and it sees to the keyboard itself. */
bool Sheet::isAboveDock() const
{
    for (const QWidget* below = parentWidget(); below; below = below->parentWidget())
    {
        below = below->window();
        if (below->windowType() == Qt::Tool) { return true; }
    }
    return false;
}

void Sheet::setVisible(bool visible)
{
    disconnect(m_whenBack);
    if (visible && !isVisible() && m_askedByPage && !isAboveDock() && mustWaitForUser())
    {
        const auto look = [this](const QWindow* now) { if (now) { setVisible(true); } };
        m_whenBack = connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, look, Qt::QueuedConnection);
        return;
    }
    QDialog::setVisible(visible);
}

void Sheet::done(int result)
{
    // Not on the screen yet: exec() ends with the window going away, and there is none to go.
    if (disconnect(m_whenBack)) { QDialog::setVisible(false); }
    QDialog::done(result);
}

void Sheet::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    if (event->spontaneous()) { return; }
    const QWidget* over = parentWidget() ? parentWidget()->window() : nullptr;
    if (over && over->isVisible() && !isFramed()) { move(geometry::sheetPosition(size(), over->geometry(), over->screen()->availableGeometry())); }
    if (m_askedByPage && !isAboveDock()) { arriveQuietly(*this); }
    emit arriving();
}

void Sheet::resizeEvent(QResizeEvent* event)
{
    QDialog::resizeEvent(event);
    cutCorners();
    // A message can make it longer while it is open.
    const int below = geometry().bottom() - screen()->availableGeometry().bottom();
    if (isVisible() && !isFramed() && below > 0) { move(x(), std::max(screen()->availableGeometry().top(), y() - below)); }
    if (isVisible() && event->size().height() > event->oldSize().height()) { emit grown(); }
}

void Sheet::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && !isFramed()) { m_pressedAt = event->position().toPoint(); }
    else { QDialog::mousePressEvent(event); }
}

void Sheet::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_pressedAt || !(event->buttons() & Qt::LeftButton)) { return QDialog::mouseMoveEvent(event); }
    // Not at the press: a desktop that is asked to move a window whose button is up again already may keep the pointer. GNOME
    // did, after a few quick clicks, and nothing on the whole screen could be clicked any more.
    if ((event->position().toPoint() - *m_pressedAt).manhattanLength() < QApplication::startDragDistance()) { return; }
    m_pressedAt.reset();
    moveWithPointer();
}

void Sheet::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) { m_pressedAt.reset(); }
    QDialog::mouseReleaseEvent(event);
}

void Sheet::moveWithPointer()
{
    if (windowHandle()) { windowHandle()->startSystemMove(); }
}

void Sheet::paintEvent(QPaintEvent*)
{
    const QColor ground = palette().color(QPalette::Window);
    QPainter painter(this);
    if (isFramed())
    {
        painter.fillRect(rect(), ground);
        return;
    }
    // A thin line, because the page behind it can have the same colour and can't be shaded.
    const QColor ink = palette().color(QPalette::WindowText);
    const auto towards = [&](int share)
    {
        const auto part = [share](int from, int to) { return from + (to - from) / share; };
        return QColor(part(ground.red(), ink.red()), part(ground.green(), ink.green()), part(ground.blue(), ink.blue()));
    };
    QLinearGradient line(0, 0, 0, height());
    if (m_isLit)
    {
        const bool dark = ground.lightness() < 128;         // On a light ground the line is a shade, and that lies below.
        const double corner = std::min(.4, 60.0 / std::max(1, height()));
        line.setColorAt(0, towards(dark ? 3 : 8));
        line.setColorAt(corner, towards(7));
        line.setColorAt(1 - corner, towards(7));
        line.setColorAt(1, towards(dark ? 5 : 4));
    }
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(m_isLit ? QPen(QBrush(line), 1) : QPen(towards(6)));
    painter.setBrush(ground);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), m_cornerRadius - 0.5, m_cornerRadius - 0.5);
}

} // namespace hub
