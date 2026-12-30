/**
 * @file WindowsDesktop.h
 * @brief What the Windows desktop says by itself about programs in full screen and about a new taskbar. No timer, no polling.
 */
#pragma once

#include <QList>
#include <QObject>

#include <qt_windows.h>

class QScreen;

namespace hub
{

/**
 * Registers a hidden window as an app bar without a place on the screen: the taskbar then says when a program goes into
 * full screen and when the last one leaves it. Costs one window, and nothing while nothing changes.
 */
class WindowsDesktop final : public QObject
{
    Q_OBJECT

public:
    WindowsDesktop();
    ~WindowsDesktop() override;

    /** Whether a program of someone else's fills that screen. Asks about the window in front only: with several screens the
     *  taskbar does not say on which one the program is. The answer stays the same while the user works on another screen. */
    bool isCovered(const QScreen& screen);

    /** Puts a window among those that stay on top again, if it is not. Never moves, shows or activates it. True if it did. */
    static bool keepOnTop(HWND window);
    /** In front of all others that stay on top. Its owner and what it owns stay where they are. */
    static bool putOnTop(HWND window);
    /** Whether these windows are all among those that stay on top and stand in this order. Others may be in between. */
    static bool isInOrder(const QList<HWND>& lowestFirst);

    HWND window() const { return m_window; }                ///< For tests: what the taskbar says goes there.

signals:
    void changed();                                         ///< A program has gone into full screen, or the last one has left it.
    void taskbarCreated();                                  ///< Explorer has started again, or the main screen has another scale.
    void left();                                            ///< The user has gone to another program. Comes a little later.

private:
    static LRESULT CALLBACK handle(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    void enter();
    void report(bool fullScreen);

    HWND m_window = nullptr;
    HWND m_film = nullptr;                                  ///< Last seen to fill a screen. May be gone meanwhile.
    bool m_isFull = false;
};

} // namespace hub
