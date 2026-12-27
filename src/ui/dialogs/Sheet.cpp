/**
 * @file Sheet.cpp
 * @brief See Sheet.h.
 */
#include "ui/dialogs/Sheet.h"

#include "ui/ThemeHost.h"

#include <QGuiApplication>
#include <QPainter>
#include <QShowEvent>

#include <algorithm>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif

namespace hub
{

namespace
{

constexpr int FromTop = 88;                                 // Below the title bar and the first lines of the page.
constexpr double Radius = 14;

/** A see-through window has round corners only where something draws the windows together. X11 can't promise that. */
bool canBeRound()
{
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

} // namespace

Sheet::Sheet(QWidget* parent) : QDialog(parent)
{
    const bool framed = parent && !(parent->window()->windowFlags() & Qt::FramelessWindowHint);
    setWindowFlag(Qt::FramelessWindowHint, !framed);
    if (!framed && canBeRound()) { setAttribute(Qt::WA_TranslucentBackground); }
    connect(&ThemeHost::instance(), &ThemeHost::changed, this, [this] { update(); });
}

void Sheet::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    if (event->spontaneous()) { return; }
#ifdef Q_OS_WIN
    if (windowFlags() & Qt::FramelessWindowHint)
    {
        const DWORD round = 2;                              // DWMWCP_ROUND. Older versions of Windows don't know it.
        DwmSetWindowAttribute(reinterpret_cast<HWND>(winId()), 33, &round, sizeof(round)); // DWMWA_WINDOW_CORNER_PREFERENCE
    }
#endif
    const QWidget* over = parentWidget() ? parentWidget()->window() : nullptr;
    if (!over || !over->isVisible() || !(windowFlags() & Qt::FramelessWindowHint)) { return; }
    const QRect area = over->geometry();
    const int top = std::clamp(area.height() - height(), 0, FromTop);
    move(area.left() + (area.width() - width()) / 2, area.top() + top);
}

void Sheet::paintEvent(QPaintEvent*)
{
    const Colours& c = theme::colours();
    QPainter painter(this);
    if (testAttribute(Qt::WA_TranslucentBackground))
    {
        theme::fillRounded(painter, rect(), Radius, c.group);
        return;
    }
    painter.fillRect(rect(), c.group);
    if (!(windowFlags() & Qt::FramelessWindowHint)) { return; }
    painter.setPen(theme::mix(c.group, c.ink, 0.2));        // Square, so an outline separates it from the page.
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

} // namespace hub
