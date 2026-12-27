/**
 * @file FullScreenWindow.h
 * @brief Shows a page's view on the whole screen, and says so, with the way out.
 */
#pragma once

#include <QLabel>
#include <QWidget>

namespace hub
{

class FullScreenWindow final : public QWidget
{
    Q_OBJECT

public:
    /** Takes `view` out of its layout. The owner puts it back before this window goes. `origin` is the site that asked. */
    FullScreenWindow(QWidget& view, const QWidget& shownIn, const QString& origin);

signals:
    void leaveRequested(); ///< The window was closed, left full screen by the desktop, or lost the keyboard to a box or to the window behind it.

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    QLabel m_notice;
    bool m_hadKeyboard = false;                             ///< The desktop is done with showing the window.
};

} // namespace hub
