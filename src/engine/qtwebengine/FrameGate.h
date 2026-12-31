/**
 * @file FrameGate.h
 * @brief Stands between the engine and Qt Quick, where a finished picture is handed over, and decides when it is taken.
 *
 * The engine draws no new picture before Qt has taken the last one. It asks for that with a queued call to update() of the
 * Qt Quick item that shows the page. So:
 *  - A slow page: the call waits for its turn. Whatever hangs on pictures slows down with it, which is animations, animation
 *    frame callbacks and drawing. Timers, sockets and scripts do not notice.
 *  - A hidden page: Qt never draws a widget that is hidden or can't be seen. So the last picture of a page that is hidden
 *    while something moves in it would never be taken, and the engine's compositor would look for that 60 times a second for
 *    as long as the page lives. It is taken here instead.
 *  - The memory of a hidden page: without a graphics card three pictures of it lie in this process, the engine's, a copy that
 *    Qt WebEngine makes, and the one in Qt's widget, which is drawn from the copy. The last one goes until the page is shown
 *    again. The other two only change with the size of the page, and a page must not be told another size: chats lose their place.
 * If a new engine draws some other way, the gate does nothing, and pages run at full speed. Tests count the pictures and how
 * often the compositor wakes up.
 */
#pragma once

#include "core/Pace.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QTimer>

class QQuickItem;
class QQuickWidget;
class QWidget;

namespace hub
{

class FrameGate final : public QObject
{
    Q_OBJECT

public:
    explicit FrameGate(QWidget& view);

    void setPace(Pace pace);
    Pace pace() const { return m_pace; }
    /** The page is visible again, and in a moment its window is. The picture it had is there by then, unless this says no. */
    bool repaint();

signals:
    void held();                 ///< A picture has to wait.

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void follow();
    bool isDrawn() const;
    void take();

    QWidget& m_view;
    QPointer<QQuickWidget> m_canvas;
    QPointer<QQuickItem> m_item; ///< The engine replaces it when the page moves to another process.
    QTimer m_turn;               ///< Runs while a picture waits.
    QElapsedTimer m_last;        ///< Since the last one was let through.
    Pace m_pace = Pace::Full;
    QSize m_kept;                ///< Of the page when it went out of sight with its window. Qt keeps the picture of one that is hidden by itself.
    QPointer<QQuickWidget> m_bare; ///< The canvas whose picture has been let go.
};

} // namespace hub
