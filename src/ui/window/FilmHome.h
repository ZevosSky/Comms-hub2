/**
 * @file FilmHome.h
 * @brief Keeps the window of a page in full screen as large as its screen, whatever the screens do, and on the screen where it
 *        was opened as long as that is there.
 *
 * Window managers on Linux do this themselves. Windows moves and shrinks such a window like any other one, and Qt then takes it
 * for an ordinary one.
 */
#pragma once

#include "core/Types.h"

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QPointer>
#include <QTimer>

class QWidget;

namespace hub
{

class ScreenWatch;

class FilmHome : public QObject, private QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    /** Belongs to `film`, which has its native window already. */
    FilmHome(QWidget& film, ScreenWatch& screens);
    ~FilmHome() override;

private:
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override;
    void rest();
    void fill();

    QWidget& m_film;                                        ///< The parent.
    QPointer<ScreenWatch> m_screens;
    ScreenId m_screen;                                      ///< The user's choice.
    QTimer m_rest;                                          ///< Runs only after the window has changed.
    bool m_due = false;                                     ///< It was minimised when it should have changed.
};

} // namespace hub
