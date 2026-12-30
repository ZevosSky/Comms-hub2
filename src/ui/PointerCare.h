/**
 * @file PointerCare.h
 * @brief What Qt does not tell a button: that it has moved away from the pointer or under it, and that its press is over.
 *
 * Qt looks where the pointer is when the pointer moves. A row that slides away from it keeps looking as if it were there, and
 * the one that came does not know. And a button whose window goes away or is stopped by a question never hears of the
 * release, and still looks pressed when the window is back. Nor does one in another window, which the question leaves alone:
 * Qt forgets every press then. Nor does every system say that the pointer has left such a window.
 * And what the pointer leaves for an open menu is not painted anew.
 */
#pragma once

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QWidget>

namespace hub
{

/** Made once, by the ThemeHost. */
class PointerCare : public QObject
{
    Q_OBJECT

public:
    explicit PointerCare(QObject* parent);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    static void forget(QWidget& window);
    void endPress(const QObject& stopped);
    void lookLater(QWidget* window);
    void look();

    QPointer<QWidget> m_window;                             ///< In which something has moved in this turn, with the pointer in it.
    QPoint m_place;                                         ///< Of the pointer, as the last event of it said.
    QPointer<QWidget> m_pressed;                            ///< The window in which a button of the mouse is held.
};

} // namespace hub
