/**
 * @file WindowFrame.h
 * @brief Lets a window draw its own title bar while the system keeps doing the rest: moving, resizing, snapping, shadow.
 *
 * It owns no widget but the thin grips along the edges. The window tells it, through Hit, what its title bar has at a
 * point. Windows keeps its thick frame and is only told that all of it is ours; everywhere else the window has no frame
 * and asks the window manager to move or resize it. Where that is refused, unavailable() is said once and the window goes
 * back to the system's title bar.
 */
#pragma once

#include <QObject>
#include <QPoint>
#include <QVector>

#include <functional>

class QMouseEvent;
class QWidget;

namespace hub
{

class WindowFrame : public QObject
{
    Q_OBJECT

public:
    enum class Hit { Content, Handle, MaximizeButton };
    struct Buttons
    {
        std::function<Hit(QPoint)> hit;                     ///< In the window's coordinates.
        std::function<void(bool over, bool down)> paintMaximize; ///< Windows watches that button itself.
        std::function<void()> toggleMaximized;
    };

    WindowFrame(QWidget* window, Buttons buttons);

    /** False on a platform that is not known to let a window do this. */
    static bool isPossible();
    /** Works on a window that is shown, too, and keeps it: nothing inside it is made again. */
    void setOwn(bool own);
    bool isOwn() const { return m_own; }

    // The window passes these on.
    bool pressed(QMouseEvent* event);                       ///< On the title bar. True when it was taken for moving.
    bool moved(QMouseEvent* event);
    bool doubleClicked(QMouseEvent* event);
    bool nativeEvent(void* message, qintptr* result);
    void place();                                           ///< After a change of size or state.
    /** Asks the system to do what its own button would. False where the window has to do it itself. */
    bool toggleMaximized();

signals:
    void unavailable();

private:
    class Grip;
    void prepare();                                         ///< Once the window has its handle.

    QWidget* m_window;                                      ///< The parent.
    Buttons m_buttons;
    QVector<Grip*> m_grips;                                 ///< Children of the window, only while they are needed.
    QPoint m_pressedAt;
    quint64 m_pressedWhen = 0;                              ///< The last time on the title bar itself, in the system's milliseconds.
    bool m_pressed = false;
    bool m_own = false;
    bool m_maximizeDown = false;
    bool m_tracking = false;
};

} // namespace hub
