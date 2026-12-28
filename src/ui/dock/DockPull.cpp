/**
 * @file DockPull.cpp
 * @brief See DockPull.h.
 */
#include "ui/dock/DockPull.h"

#include "core/Geometry.h"
#include "platform/dock/DockStage.h"
#include "ui/ThemeHost.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCloseEvent>
#include <QMouseEvent>
#include <QPainter>

#include <utility>

namespace hub
{

namespace
{

constexpr int Radius = 12;
constexpr int Line = 3;

} // namespace

DockPull::DockPull(QWidget& grip) : QObject(&grip)
{
    grip.installEventFilter(this);
}

bool DockPull::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type())
    {
    case QEvent::MouseButtonPress:
        if (const auto* const mouse = static_cast<QMouseEvent*>(event); mouse->button() == Qt::LeftButton) { m_from = mouse->globalPosition().toPoint(); }
        break;
    case QEvent::MouseMove:
    {
        const auto* const mouse = static_cast<QMouseEvent*>(event);
        const QPoint now = mouse->globalPosition().toPoint();
        if (!m_from || !(mouse->buttons() & Qt::LeftButton)) { break; }
        if (!m_isPulling && (now - *m_from).manhattanLength() < QApplication::startDragDistance()) { break; }
        if (auto* const button = qobject_cast<QAbstractButton*>(watched); button && !m_isPulling) { button->setDown(false); }
        m_isPulling = true;
        emit moved(now);
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) { break; }
        m_from.reset();
        if (!std::exchange(m_isPulling, false)) { break; }
        emit ended(true);
        return true;                                        // Not a click: the button must not see it.
    case QEvent::Hide:
    case QEvent::WindowBlocked:                             // By a question. The release will not come any more.
        m_from.reset();
        if (std::exchange(m_isPulling, false)) { emit ended(false); }
        break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

DockOutline::DockOutline()
{
    setObjectName(QStringLiteral("dockOutline"));
    DockStage::dress(*this, false);
    setWindowFlag(Qt::WindowTransparentForInput);
    setAttribute(Qt::WA_TranslucentBackground);
}

void DockOutline::closeEvent(QCloseEvent* event)
{
    event->ignore();
}

void DockOutline::paintEvent(QPaintEvent*)
{
    const Colours& c = theme::colours();
    QColor inside = c.frame;
    inside.setAlpha(120);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(c.quiet, Line));
    painter.setBrush(inside);
    constexpr double half = Line / 2.0;
    painter.drawRoundedRect(QRectF(rect()).adjusted(half, half, -half, -half), Radius - half, Radius - half);
}

void DockOutline::resizeEvent(QResizeEvent*)
{
    // X11 can't promise a see-through window. There only the line is left.
    if (QGuiApplication::platformName() != QLatin1String("xcb") || size().boundedTo({ 2 * Line, 2 * Line }) == size()) { return; }
    const QRegion inner = geometry::roundRegion(size() - QSize(2 * Line, 2 * Line), Radius - Line).translated(Line, Line);
    setMask(geometry::roundRegion(size(), Radius) - inner);
}

} // namespace hub
