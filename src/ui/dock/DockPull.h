/**
 * @file DockPull.h
 * @brief Pulling the dock to another corner: what tells a pull from a click, and the outline of where the dock would land.
 */
#pragma once

#include <QObject>
#include <QPoint>
#include <QWidget>

#include <optional>

namespace hub
{

/**
 * Lets the user pull at a widget with the left button. A press that goes nowhere stays the click it was. Belongs to the
 * widget, which can be a button.
 */
class DockPull : public QObject
{
    Q_OBJECT

public:
    explicit DockPull(QWidget& grip);

signals:
    void moved(const QPoint& globalMouse);
    void ended(bool dropped);                               ///< Only after moved(). False: the widget went away meanwhile.

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool m_isPulling = false;
    std::optional<QPoint> m_from;                           ///< Where the button went down.
};

/** A see-through piece where the dock would land, or as large as the page would become. Clicks go through it. */
class DockOutline : public QWidget
{
    Q_OBJECT

public:
    DockOutline();

protected:
    void closeEvent(QCloseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
};

} // namespace hub
