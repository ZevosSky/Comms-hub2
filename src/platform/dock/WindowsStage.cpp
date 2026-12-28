/**
 * @file WindowsStage.cpp
 * @brief The dock on Windows. Tool windows of a program are on every virtual desktop and in no task list by themselves, and Qt
 *        asks once that they stay on top.
 */
#include "platform/dock/Stages.h"
#include "platform/dock/WindowsDesktop.h"

#include <QWindow>

#include <algorithm>
#include <utility>

namespace hub
{

namespace
{

class WindowsStage final : public DockStage
{
public:
    explicit WindowsStage(ScreenWatch& screens) : DockStage(screens)
    {
        connect(&m_desktop, &WindowsDesktop::changed, this, &WindowsStage::refresh);
        connect(&m_desktop, &WindowsDesktop::taskbarCreated, this, &WindowsStage::changed);
        // While the keyboard is inside a page, it belongs to a window of Edge, and Qt does not hear that it goes on from there.
        connect(&m_desktop, &WindowsDesktop::left, this, &WindowsStage::endCall);
    }

    QRect freeArea(const QScreen& screen) const override { return screen.availableGeometry(); }

protected:
    void apply() override
    {
        const QList<Piece> wanted = pieces();
        for (const Piece& piece : wanted) { if (!m_ours.contains(piece.window)) { m_ours.append(piece.window); } }
        const bool away = !screen() || (m_desktop.isCovered(*screen()) && !isCalled());
        // First out, then in: so the keyboard goes back to the program that had it before.
        for (QWidget* const window : QList<QWidget*>(m_ours))
        {
            const bool stays = !away && std::ranges::any_of(wanted, [window](const Piece& piece) { return piece.window == window; });
            if (!stays && window->isVisible()) { window->hide(); }
        }
        if (away) { showDialogs(false); return; }
        bool isLater = false;
        for (const Piece& piece : wanted)
        {
            place(piece);
            if (!piece.window->isVisible()) { piece.window->show(); isLater = true; }
            else if (isLater) { piece.window->raise(); }    // Among our own only: a lower one has just been shown on top.
            // Windows or another program may have taken it out of the topmost ones. Looked at only when the dock is placed anyway,
            // never in answer to a rival: two programs doing that would never stop.
            WindowsDesktop::keepOnTop(reinterpret_cast<HWND>(piece.window->winId()));
        }
        showDialogs(true);
    }

    void giveKeys(QWidget& window, quint32) override { window.activateWindow(); }
    void forget(const QWidget* window) override { m_ours.removeIf([window](const QWidget* one) { return one == window; }); }
    void openSheet(QWidget& dialog) override
    {
        m_dialogs.removeAll(&dialog);
        m_dialogs.append(&dialog);
    }

private:
    /** A question of the page goes and comes with it. Windows does it behind Qt's back, for a dialog that is hidden would give its
     *  answer. */
    void showDialogs(bool on)
    {
        m_dialogs.removeIf([](const QPointer<QWidget>& one) { return !one || !one->isVisible(); });
        for (const QPointer<QWidget>& one : std::as_const(m_dialogs))
        {
            const HWND window = reinterpret_cast<HWND>(one->winId());
            if (bool(IsWindowVisible(window)) != on) { ShowWindow(window, on ? SW_SHOWNA : SW_HIDE); }
        }
    }

    void place(const Piece& piece)
    {
        QWidget& window = *piece.window;
        QScreen* const target = piece.spot.screen ? piece.spot.screen.get() : screen();
        if (window.screen() != target) { window.setScreen(target); }
        // Compared with where it really is: Windows moves windows without telling the widget, and the widget would do nothing.
        const QRect wanted = placeOf(piece);
        if (window.geometry() != wanted) { window.setGeometry(wanted); }
        if (window.windowHandle()->geometry() != wanted) { window.windowHandle()->setGeometry(wanted); }
    }

    WindowsDesktop m_desktop;
    QList<QWidget*> m_ours;
    QList<QPointer<QWidget>> m_dialogs;                     ///< Those above the dock, the topmost last.
};

} // namespace

std::unique_ptr<DockStage> createWindowsStage(ScreenWatch& screens, QString&)
{
    return std::make_unique<WindowsStage>(screens);
}

} // namespace hub
