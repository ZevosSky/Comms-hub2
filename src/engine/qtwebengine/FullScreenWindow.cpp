/**
 * @file FullScreenWindow.cpp
 * @brief Full-screen window with a notice, so a page cannot quietly draw a fake desktop.
 */
#include "engine/qtwebengine/FullScreenWindow.h"

#include <QCloseEvent>
#include <QGuiApplication>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int NoticeMs = 5000;
constexpr int NoticeMargin = 24;
constexpr int SettleMs = 500;

} // namespace

FullScreenWindow::FullScreenWindow(QWidget& view, const QWidget& shownIn, const QString& origin) : m_notice(this)
{
    setWindowTitle(origin);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(&view);

    m_notice.setTextFormat(Qt::PlainText);
    m_notice.setText(u"%1 is now full screen. Press Esc to leave."_s.arg(origin.isEmpty() ? u"This page"_s : origin));
    m_notice.setObjectName(u"fullScreenNotice"_s); // For the style sheet of the program.
    m_notice.setAttribute(Qt::WA_TransparentForMouseEvents);
    QTimer::singleShot(NoticeMs, &m_notice, &QWidget::hide);

    if (QScreen* screen = shownIn.screen())
    {
        setScreen(screen);
        setGeometry(screen->geometry());
    }
    showFullScreen();
    view.show();
    m_notice.raise();

    // A question belongs to the window behind this one, and that gets the keyboard back after the answer. Esc would then
    // do nothing in here, although the notice has promised it. Pop-outs may be on another screen, so they change nothing.
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this, behind = QPointer<QWindow>(shownIn.window()->windowHandle())](const QWindow* now)
    {
        if (now && now == windowHandle()) { m_hadKeyboard = true; }
        if (!now || (now->type() != Qt::Dialog && now != behind)) { return; }
        if (!windowHandle()->isAncestorOf(now, QWindow::IncludeTransients)) { emit leaveRequested(); }
    });
}

void FullScreenWindow::closeEvent(QCloseEvent* event)
{
    // The view is still in here. The owner takes it out and then destroys this window.
    event->ignore();
    emit leaveRequested();
}

void FullScreenWindow::changeEvent(QEvent* event)
{
    const auto isLeft = [this] { return isVisible() && !(windowState() & (Qt::WindowFullScreen | Qt::WindowMinimized)); };
    if (event->type() == QEvent::WindowStateChange && isLeft())
    {
        // MATE's window manager takes the state from every new window and gives it back at once.
        if (m_hadKeyboard) { emit leaveRequested(); }
        else { QTimer::singleShot(SettleMs, this, [this, isLeft] { if (isLeft()) { emit leaveRequested(); } }); }
    }
    QWidget::changeEvent(event);
}

void FullScreenWindow::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    m_notice.adjustSize();
    m_notice.move((width() - m_notice.width()) / 2, NoticeMargin);
}

} // namespace hub
