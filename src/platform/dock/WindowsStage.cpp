/**
 * @file WindowsStage.cpp
 * @brief The dock on Windows. Tool windows of a program are on every virtual desktop and in no task list by themselves, and Qt
 *        asks once that they stay on top.
 */
#include "platform/dock/Stages.h"
#include "platform/dock/WindowsDesktop.h"

#include <QWindow>

#include <algorithm>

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
            const bool isWanted = std::ranges::any_of(wanted, [window](const Piece& piece) { return piece.window == window; });
            window->setProperty(MakesWay, away && isWanted); // First: whoever hears that it is hidden looks at this.
            if ((away || !isWanted) && window->isVisible()) { window->hide(); }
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
            WindowsDesktop::keepOnTop(handleOf(*piece.window));
        }
        showDialogs(true);
        // One that was open before is below what has just been shown and still holds it: nobody would see why nothing works.
        if (isLater) { for (QWidget* const dialog : openDialogs()) { dialog->raise(); } }
        putInOrder();
    }

    void giveKeys(QWidget& window, quint32) override { window.activateWindow(); }

    void openSheet(QWidget& dialog) override
    {
        // Qt 6.12 makes it without its owner, so it is not among the windows that stay on top, although the page below it is.
        WindowsDesktop::keepOnTop(handleOf(dialog));
        // Showing and raising it can move its owner as well. Looked at once that is done.
        QMetaObject::invokeMethod(this, &WindowsStage::putInOrder, Qt::QueuedConnection);
    }

    void forget(const QWidget* window) override { m_ours.removeIf([window](const QWidget* one) { return one == window; }); }

private:
    static HWND handleOf(const QWidget& window) { return reinterpret_cast<HWND>(window.winId()); }

    /** The edge paints its whole area, so above the page it hides that and a question on it, and still lets every click through.
     *  Where the strip stands does not matter: it has a place of its own, and a click into the page puts that in front. */
    void putInOrder()
    {
        if (isBack()) { return; }                           // The file chooser is not in the list and would get below the page.
        const QList<Piece> all = pieces();
        const auto page = std::ranges::find_if(all, &Piece::takesKeys);
        if (page == all.end()) { return; }                  // Folded.
        QList<HWND> windows;
        for (const Piece& piece : all) { windows.append(handleOf(*piece.window)); }
        QList<HWND> dialogs;
        for (const QWidget* const dialog : openDialogs()) { dialogs.append(handleOf(*dialog)); }
        const auto isAbovePage = [&page](HWND one) { return WindowsDesktop::isInOrder({ handleOf(*page->window), one }); };
        if (WindowsDesktop::isInOrder(windows.first(page - all.begin() + 1)) && std::ranges::all_of(dialogs, isAbovePage)) { return; }
        for (const HWND one : windows + dialogs) { WindowsDesktop::putOnTop(one); }
    }

    /** A question of the page goes and comes with it. Windows does it behind Qt's back, for a dialog that is hidden would give its
     *  answer. */
    void showDialogs(bool on)
    {
        for (const QWidget* const one : openDialogs())
        {
            const HWND window = handleOf(*one);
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
};

} // namespace

std::unique_ptr<DockStage> createWindowsStage(ScreenWatch& screens, QString&)
{
    return std::make_unique<WindowsStage>(screens);
}

} // namespace hub
