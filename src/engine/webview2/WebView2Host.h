/**
 * @file WebView2Host.h
 * @brief The native child window a page lives in. Reports what the controller must be told: window handle, size, scale,
 *        position, visibility and keyboard focus. Knows nothing about WebView2 itself.
 */
#pragma once

#include "platform/NativePage.h"

#include <QPointer>
#include <QTimer>

#include <optional>

#include <windows.h>

class QWindow;

namespace hub::webview2
{

class Host final : public NativePage
{
    Q_OBJECT

public:
    enum class Kind { Embedded, FullScreen };

    explicit Host(Kind kind);
    ~Host() override;

    /** The window's handle, or null while Qt has none. Never creates one. */
    HWND nativeWindow() const;
    QRect physicalBounds() const;       ///< Client area in real pixels, exactly as Windows sees it.
    bool isShown() const { return m_shown; } ///< Visible and not minimised.
    bool holdsKeyboard() const;         ///< Windows sends key presses to this window or to the page inside it.
    void leaveBy(bool forward);         ///< Tab left the page: moves on to the next or previous widget.

signals:
    void nativeWindowChanged();
    void nativeWindowClosing();         ///< Last chance to move the page out before Windows destroys it with the parent.
    void boundsChanged();
    void positionChanged();
    void shownChanged(bool shown);
    void keyboardEntered(Qt::FocusReason reason);
    void closeRequested();              ///< Alt+F4 on a full-screen page.
    void enabledChanged();              ///< A page that only waits for the next one to draw is not enabled.

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void watchWindows();
    void followParents();
    std::optional<QRect> missedPlace() const;               ///< Where our window belongs, if it is seen and somewhere else.
    void keepPlace();
    void lookAgain();
    void setShown(bool shown);
    void onFocusChanged(const QWidget* now);
    void giveKeyboardBack();                                ///< To the window around the page.

    const Kind m_kind;
    QPointer<QWindow> m_watchedWindow;
    QPointer<QWidget> m_watchedTopLevel;
    QTimer m_rest;                                          ///< Runs for a while after somebody else has moved our window.
    bool m_hasLooked = false;                               ///< Again, once it was left alone. There is no third time.
    bool m_shown = false;
};

} // namespace hub::webview2
