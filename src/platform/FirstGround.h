/**
 * @file FirstGround.h
 * @brief Gives a window its colour from the moment it appears, and a place for a page before the page has drawn.
 *
 * Windows shows a window before the program has drawn anything, and asks for its ground a little later. Qt leaves that question
 * unanswered (6.12.1, QWindowsWindow::handleWmPaint), so the window is black or white until the event loop comes to the first
 * picture. At a start, with everything there is to do then, one can see it.
 */
#pragma once

#include <QColor>
#include <QObject>

#include <functional>

class QWidget;

namespace hub
{

class FirstGround : public QObject
{
public:
    FirstGround(QWidget* window, std::function<QColor()> colour); ///< The window is the parent. The colour is asked for when it is needed.
    bool nativeEvent(void* message, qintptr* result);       ///< The window passes these on. Does nothing on other systems.

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QWidget* m_window;
    std::function<QColor()> m_colour;
    bool m_isLaid = false;
    bool m_isDrawn = false;                                 ///< Until it is hidden a ground of ours would only flicker below what is drawn.
};

/**
 * Fills the place of a widget in its window at once, also where a page with a window of its own lies over it. Qt paints nothing there,
 * and what was there before is seen until the page has drawn. Does nothing on other systems, nor in a window that is not on the screen.
 */
void layGround(const QWidget& place, const QColor& colour);

} // namespace hub
