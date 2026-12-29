/**
 * @file ClickRow.h
 * @brief Clicks that follow each other like those of a double click belong to the button on which the first one was made.
 *
 * Many buttons change what is on the screen: a menu closes, the dock unfolds, a question comes. Whoever double-clicks them
 * hits whatever is in that place then, and does something he has not even seen. Qt knows no such rule: to it the second
 * press is one like any other as soon as it hits another window.
 */
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QWidget>

namespace hub
{

/** Made once, by the ThemeHost. Drops the presses that do not belong where they arrive, and what follows until the release. */
class ClickRow : public QObject
{
    Q_OBJECT

public:
    explicit ClickRow(QObject* parent);
    ~ClickRow() override;

    /** For a button whose meaning changes with each click: which one of its row the click is that is being handled, from 1. */
    static int current();
    /** `control` stands for something else from now on. The row that began on it goes no further. */
    static void renewed(const QWidget& control);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool pressed(QWidget& receiver, const QMouseEvent& event);
    void begin(QWidget& receiver, const QMouseEvent& event);
    bool isOwn(const QWidget* control) const;

    QPointer<QWidget> m_owner;                              ///< The button or the menu on which the row began.
    QString m_ownerName;                                    ///< To know it again: another text size makes all buttons anew.
    bool m_hasOwner = false;
    QPointer<QWidget> m_receiver;                           ///< Of the last press.
    QPoint m_place;                                         ///< Of the last press.
    quint64 m_time = 0;                                     ///< Of the last press, by the clock of the desktop.
    QElapsedTimer m_since;                                  ///< The last press or release, by ours. Invalid: there is no row.
    bool m_isDown = false;                                  ///< Its release has not come yet.
    int m_count = 0;
    bool m_isDropping = false;
};

} // namespace hub
