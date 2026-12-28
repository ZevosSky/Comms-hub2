/**
 * @file X11Stage.cpp
 * @brief The dock on an X server: a real one, or XWayland on a Wayland desktop without a layer shell.
 */
#include "platform/dock/Stages.h"
#include "platform/dock/X11Desktop.h"

#include <QGuiApplication>
#include <QHash>
#include <QWindow>

#include <algorithm>
#include <utility>

namespace hub
{

namespace
{

constexpr int MaxCorrections = 3;

class X11Stage final : public DockStage
{
public:
    X11Stage(ScreenWatch& screens, std::unique_ptr<X11Desktop> desktop) : DockStage(screens), m_desktop(std::move(desktop))
    {
        connect(m_desktop.get(), &X11Desktop::changed, this, [this]
        {
            refresh();                                      // A film: at once, without measuring anything.
            emit changed();
        });
        connect(m_desktop.get(), &X11Desktop::windowDealtWith, this, &X11Stage::refresh);
        connect(m_desktop.get(), &X11Desktop::outOfOrder, this, &X11Stage::putInOrder);
        connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &X11Stage::followFocus);
    }

    QRect freeArea(const QScreen& screen) const override { return m_desktop->freeArea(screen); }

protected:
    void apply() override
    {
        const QList<Piece> wanted = pieces();
        for (const Piece& piece : wanted)
        {
            if (m_adopted.contains(piece.window)) { continue; }
            m_adopted.append(piece.window);
            m_desktop->adopt(*piece.window);
            m_desktop->acceptKeys(*piece.window, false);
        }
        m_desktop->liftAboveFilms(isCalled());
        const bool away = !screen() || (m_desktop->isCovered(*screen()) && !isCalled());
        // First out, then in: so the keyboard goes back to the program that had it before.
        for (QWidget* const window : QList<QWidget*>(m_adopted))
        {
            const bool stays = !away && std::ranges::any_of(wanted, [window](const Piece& piece) { return piece.window == window; });
            if (!stays && window->isVisible()) { window->hide(); }
        }
        if (away) { return; }
        QList<QWidget*> lowestFirst;
        for (const Piece& piece : wanted) { lowestFirst.append(piece.window); }
        m_desktop->setOrder(lowestFirst);
        for (const Piece& piece : wanted) { place(piece); } // In this order: with i3, one that gets to another screen is on top there.
        const bool newIsLowest = m_desktop->putsNewWindowsLowest();
        QList<Piece> order = wanted;
        if (newIsLowest) { std::ranges::reverse(order); }
        bool isLater = false;
        bool isNew = false;
        for (const Piece& piece : std::as_const(order))
        {
            // "Show the desktop" and the like. Who calls the dock wants to see it.
            if (isCalled() && piece.window->isMinimized()) { piece.window->setWindowState(piece.window->windowState() & ~Qt::WindowMinimized); }
            if (!piece.window->isVisible())
            {
                m_corrections.insert(piece.window, MaxCorrections);
                piece.window->show();
                isNew = true;
                isLater = !newIsLowest;
            }
            else if (isLater) { piece.window->raise(); }    // Among our own only: a lower one has just been shown on top.
        }
        // One that was open before is below what has just been shown and still holds it: nobody would see why nothing works.
        if (isNew) { raiseDialogs(); }
    }

    void giveKeys(QWidget& window, quint32 time) override { m_desktop->takeKeys(window, time); }

    void openSheet(QWidget& sheet) override
    {
        // The window managers of MATE and Cinnamon take a window under a dialog from "all desktops" to one.
        QWidget* const over = keysWindow();
        if (!over || !sheet.parentWidget() || sheet.parentWidget()->window() != over) { return; }
        m_sheet = &sheet;
        m_desktop->proveAgain(*over);
    }

    void screensChanged() override
    {
        if (m_desktop) { m_desktop->screensChanged(); }     // Not yet while the base is being made.
    }

    void forget(const QWidget* window) override
    {
        m_adopted.removeIf([window](const QWidget* one) { return one == window; });
        m_scales.remove(window);
        m_corrections.remove(window);
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Hide && watched == m_sheet && !event->spontaneous()) { sheetCloses(); }
        if (event->type() == QEvent::Move || event->type() == QEvent::Resize) { correct(watched); }
        return DockStage::eventFilter(watched, event);
    }

private:
    void raiseDialogs() { for (QWidget* const dialog : openDialogs()) { m_desktop->raise(*dialog); } }

    void putInOrder()
    {
        if (m_desktop->putsNewWindowsLowest()) { return; }  // i3 takes the wish to be in front for one to be used.
        const QList<Piece> all = pieces();
        for (const Piece& piece : all.sliced(std::min<qsizetype>(1, all.size()))) { if (piece.window->isVisible()) { m_desktop->raise(*piece.window); } }
        raiseDialogs();
    }

    void place(const Piece& piece)
    {
        QWidget& window = *piece.window;
        QScreen* const target = piece.spot.screen ? piece.spot.screen.get() : screen();
        // First the screen, then the place: a window that is moved to a screen with another scale ends up in its old place
        // otherwise (seen with Qt 6.10.2).
        if (window.screen() != target) { window.setScreen(target); }
        const QRect wanted = placeOf(piece);
        // When the screen gets another scale, the size is the same in Qt's eyes and half of it on the screen, and Qt does not pass
        // on what is the same (seen with Qt 6.10.2 in GNOME 50).
        const double scale = target->devicePixelRatio();
        if (std::exchange(m_scales[&window], scale) != scale) { window.setGeometry(wanted.adjusted(0, 0, 0, 1)); }
        if (window.geometry() != wanted) { window.setGeometry(wanted); }
    }

    /** i3 gives a new window a place and a size of its own first, now and then after it has listed the window. Asked again only
     *  a few times: a window manager that insists has its way. */
    void correct(const QObject* moved)
    {
        for (const Piece& piece : pieces())
        {
            if (piece.window != moved || !piece.window->isVisible() || piece.window->geometry() == placeOf(piece)) { continue; }
            if (int& left = m_corrections[piece.window]; left > 0) { --left; QMetaObject::invokeMethod(this, &X11Stage::refresh, Qt::QueuedConnection); }
        }
    }

    void followFocus(const QWindow* now)
    {
        if (m_sheet && m_sheet->isVisible()) { m_sheetHadKeys = now == m_sheet->windowHandle(); }
        // While nobody of ours has the keyboard, no window manager may hand it to the page by itself.
        if (QWidget* const window = keysWindow(); window && window->isVisible()) { m_desktop->acceptKeys(*window, now != nullptr); }
    }

    void sheetCloses()
    {
        m_sheet = nullptr;
        QWidget* const over = keysWindow();
        if (!over || !over->isVisible()) { return; }
        m_desktop->proveAgain(*over);
        // i3 would give the keyboard to the strip, which does not want it, and then nobody has it.
        if (m_sheetHadKeys) { giveKeys(*over, 0); }
    }

    std::unique_ptr<X11Desktop> m_desktop;
    QList<QWidget*> m_adopted;
    QHash<const QWidget*, double> m_scales;                 ///< The one each window was last placed with.
    QHash<const QWidget*, int> m_corrections;               ///< How often each may still be put back since it was shown.
    QPointer<QWidget> m_sheet;
    bool m_sheetHadKeys = false;                            ///< When the keyboard last moved.
};

} // namespace

std::unique_ptr<DockStage> createX11Stage(ScreenWatch& screens, QString& problem)
{
    std::unique_ptr<X11Desktop> desktop = X11Desktop::create();
    if (!desktop)
    {
        problem = desktopHasNoWay();
        return nullptr;
    }
    return std::make_unique<X11Stage>(screens, std::move(desktop));
}

} // namespace hub
