/**
 * @file WindowHome.h
 * @brief Keeps one window where the user has put it, whatever the screens do: the main window, a page's own window, a dialog.
 *
 * Home decides, this moves the window. It never shows, raises or activates one.
 */
#pragma once

#include "core/Geometry.h"
#include "core/Home.h"

#include <QObject>
#include <QPointer>
#include <QTimer>

#include <optional>

class QWidget;

namespace hub
{

class ScreenWatch;

class WindowHome : public QObject
{
    Q_OBJECT

public:
    /**
     * Belongs to `window`. With a place, the window is not shown yet and gets it now, because one that is moved later jumps.
     * Without, it belongs where it first comes to rest. `titleBar` is for a window that does not have its frame yet.
     */
    WindowHome(QWidget& window, ScreenWatch& screens, const std::optional<WindowPlacement>& place = {}, int titleBar = geometry::TitleBar);

    const std::optional<WindowPlacement>& place() const { return m_home.place(); }
    /** What the user has just done counts now and not in a moment: the window is about to go. */
    void takeNow();

signals:
    /** The user has given the window another place: store it. */
    void moved(const hub::WindowPlacement& place);

private:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void rest();
    void check();
    bool isSeen() const;
    bool isFilling() const;                                 ///< Maximised or full screen: the system places it.
    int titleBar() const;
    WindowPlacement now();

    QWidget& m_window;                                      ///< The parent.
    QPointer<ScreenWatch> m_screens;
    Home m_home;
    QRect m_normal;                                         ///< Its bounds when it was last at rest, maximised or not.
    QTimer m_rest;                                          ///< Runs only after the window has changed or should have.
    bool m_wasShown = false;
    bool m_due = true;                                      ///< The screens changed, and the window could not be moved since.
};

} // namespace hub
