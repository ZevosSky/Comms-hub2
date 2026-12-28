/**
 * @file FrameGate.h
 * @brief Stands between the engine and Qt Quick, where a finished picture is handed over, and sees to it that it is taken.
 *
 * The engine draws no new picture before Qt has taken the last one. It asks for that with a queued call to update() of the
 * Qt Quick item that shows the page. But Qt never draws a hidden widget. So the last picture of a page that is hidden while
 * something moves in it would never be taken, and the engine's compositor would look for that 60 times a second for as long
 * as the page lives. It is taken here instead.
 * If a new engine draws some other way, the gate does nothing. A test counts how often the compositor wakes up.
 */
#pragma once

#include <QObject>
#include <QPointer>

class QQuickItem;
class QQuickWidget;
class QWidget;

namespace hub
{

class FrameGate final : public QObject
{
public:
    explicit FrameGate(QWidget& view);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void follow();
    void take();

    QWidget& m_view;
    QPointer<QQuickWidget> m_canvas;
    QPointer<QQuickItem> m_item; ///< The engine replaces it when the page moves to another process.
};

} // namespace hub
